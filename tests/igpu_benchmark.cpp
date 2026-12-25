#include "demo/demo.h"
#include "rlgl.h"
#if defined(_WIN32)
#ifndef APIENTRY
#define APIENTRY __stdcall
#endif
#ifndef WINGDIAPI
#define WINGDIAPI __declspec(dllimport)
#endif
#endif
#include "external/glad.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <numeric>
#include <string>

namespace {
struct Stage {
    const char* label;
    ol::u32 dimension;
    Vector3 feet;
    float yaw, pitch;
    bool settle_streaming = false;
    int radius = 16;
};

constexpr int warmup = 16, idle = 20, moving = 32;

void summarize(const char* stage, const char* phase, double* samples, int n) {
    const double mean = std::accumulate(samples, samples + n, 0.) / n;
    std::sort(samples, samples + n);
    std::printf("%s %s n=%d mean_ms=%.3f median_ms=%.3f p95_ms=%.3f fps=%.1f\n",
        stage, phase, n, mean, .5 * (samples[n/2-1] + samples[n/2]),
        samples[(95*n+99)/100 - 1], 1000. / mean);
}

bool measure(ol::DemoApp* app, Stage stage, std::FILE* frames, const std::string& output) {
    using namespace ol;
    auto& r = app->renderer;
    auto* d = world_get_dimension(&app->world, stage.dimension);
    if (!d) return false;
    const bool hills = stage.dimension == app->hills_dimension;
    if (hills) d->render_radius_chunks = stage.radius;
    app->input = {};
    if (!demo_travel_to(app, stage.dimension, stage.feet, stage.yaw, stage.pitch)) return false;
    if (hills && (!demo_respawn_player(app) || d->render_radius_chunks != stage.radius)) return false;
    // Radius changes can stream for hundreds of ticks. Time this cost in
    // hills-load, then repeat the same walk with all terrain resident.
    if (stage.settle_streaming) {
        auto* player = arena_get(&d->players, app->local_player_id);
        if (!player) return false;
        for (int n=0; !app->pending_chunk_loads.empty() || !app->pending_chunk_unloads.empty(); ++n) {
            if (n == 4096) return false;
            demo_update_landscape_streaming(app,d,player);
        }
    }
    std::array<double, idle + moving> samples{};
    for (int i = -warmup; i < idle + moving; ++i) {
        auto* p = arena_get(&d->players, app->local_player_id);
        if (!p || app->dimension_id != stage.dimension) return false;
        const float t = std::max(i - idle + 1, 0) / float(moving);
        p->yaw = stage.yaw + .36f * std::sin(PI*t);
        p->pitch = stage.pitch + .07f * std::sin(2*PI*t);
        app->input.move = {0, i < idle ? 0.f : .4f};
        BeginDrawing();
        const double start = GetTime();
        demo_fixed_step(app, 1.f / 60);
        if (app->dimension_id != stage.dimension) { EndDrawing(); return false; }
        demo_update_landscape_streaming(app, d, p);
        auto view = demo_player_view(app, d, p);
        const double simulated = GetTime();
        renderer_render_dimension_to_target(&r, d, view, app->local_player_id, &app->world);
        rlDrawRenderBatchActive();
        const double submitted = GetTime();
        // Include all queued GPU work but exclude presentation, readback and PNG encoding.
        glFinish();
        const double end = GetTime();
        EndDrawing();
        const double elapsed = (end-start)*1000.;
        if (i >= 0) samples[i] = elapsed;
        const Vector3 feet = world_delta_meters(player_feet_pos(d,p), {}, d->chunk_size_m);
        std::fprintf(frames, "%s,%s,%d,%d,%d,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%u,%u,%u,%.4f,%.4f,%zu\n",
            stage.label, i < 0 ? "warm" : i < idle ? "idle" : "move", i + warmup,
            r.target.texture.width, r.target.texture.height, d->render_radius_chunks,
            feet.x, feet.y, feet.z, p->yaw, p->pitch, elapsed, (simulated-start)*1000.,
            (submitted-simulated)*1000., (end-submitted)*1000.,
            r.debug_visible_mesh_count, r.debug_portal_native_views, r.debug_portal_cached_views,
            r.debug_portal_prepare_ms, r.debug_lighting_update_ms, hills ? app->pending_chunk_loads.size() : 0);
        if (i == idle-1 || i == idle+moving/2-1) {
            Image image = LoadImageFromTexture(r.target.texture);
            if (!image.data) return false;
            ImageFlipVertical(&image);
            const bool ok = ExportImage(image,(output + stage.label + (i < idle ? ".png" : "-move.png")).c_str());
            UnloadImage(image);
            if (!ok) return false;
        }
    }
    summarize(stage.label,"idle",samples.data(),idle);
    summarize(stage.label,"move",samples.data()+idle,moving);
    std::fflush(stdout);
    return !std::fflush(frames);
}
}

int run_adapter_benchmark(bool fast, int scale, bool large) {
    using namespace ol;
    if (scale < 0 || scale > 1) return 1;
    const std::string output = std::string("test-output/adapter-benchmark/") +
        (fast ? "fast" : "cascades") + (scale ? "-half/" : "-native/");
    std::filesystem::create_directories(output);
    auto* frames = std::fopen((output + "frames.csv").c_str(),"w");
    if (!frames) return 1;
    std::fputs("stage,phase,frame,width,height,radius,x,y,z,yaw,pitch,wall_ms,simulation_ms,submit_ms,wait_ms,meshes,live_views,cached_views,portal_prepare_ms,lighting_update_ms,pending_loads\n",frames);
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(1280,720,"OL adapter benchmark");
    if (!IsWindowReady()) { std::fclose(frames); return 1; }
    std::printf("renderer=%s version=%s output=%s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION), output.c_str());
    std::fflush(stdout);
    auto app = std::make_unique<DemoApp>();
    std::snprintf(app->world_name,sizeof(app->world_name),"hub");
    app->in_game = true;
    auto& r = app->renderer;
    renderer_init(&r);
    demo_generate_world(app.get());
    r.scale_power = scale;
    r.lighting.enabled = true;
    r.fast_lighting = fast;
    renderer_ensure_target(&r);
    const Stage stages[] = {
        {"hub",app->hub_dimension,{0,.01f,2},0,-.1f},
        {"hills-load",app->hills_dimension,{0,.05f,8},0,-.05f},
        {"hills",app->hills_dimension,{0,.05f,8},0,-.05f,true},
        {"003",app->structure_dimensions[3],structure_x_spawn(3),PI,-.07f},
        {"school",app->school_dimensions[4],{-1,.04f,2},0,-.12f},
        {"001",app->structure_dimensions[1],structure_x_spawn(1),PI,-.07f},
        {"hills-32",app->hills_dimension,{0,.05f,8},0,-.05f,true,32},
        {"hills-64",app->hills_dimension,{0,.05f,8},0,-.05f,true,64},
    };
    bool ok = r.target.texture.width == (1280 >> scale) && r.target.texture.height == (720 >> scale);
    for (const auto& stage : stages) {
        if (stage.radius > 16 && !large) continue;
        if (!measure(app.get(),stage,frames,output)) {
            std::fprintf(stderr,"Benchmark failed in %s\n",stage.label);
            ok = false;
        }
    }
    if (std::fclose(frames)) ok = false;
    renderer_shutdown(&r);
    structure_x_shutdown_audio();
    CloseWindow();
    return ok ? 0 : 1;
}
