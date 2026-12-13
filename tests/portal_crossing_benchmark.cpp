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
#include <cmath>
#include <cstdio>

#include <memory>
#include <unordered_set>
#include <vector>

namespace {
using namespace ol;
struct Frame {
    double wall, cpu, gpu;
};
struct Route {
    DemoApp *app;
    unsigned int query;
    const char *name;
    bool present;
    std::vector<Frame> approach, crossing, arrival, turning, returning;
    bool reverse = false, after = false, changing_heading = false;
    std::unordered_set<unsigned> hub_textures;
    bool reused_hub_textures = false;
    bool cache_within_budget = true;
    u64 peak_parked_bytes = 0;
    int frame = 0;
    bool tick() {
        auto &a = *app;
        const auto old = a.dimension_id;
        const double start = GetTime();
        if (present)
            BeginDrawing();
        glBeginQuery(GL_TIME_ELAPSED, query);
        demo_fixed_step(&a, 1.f / 60);
        auto *d = world_get_dimension(&a.world, a.dimension_id);
        auto *p = arena_get(&d->players, a.local_player_id);
        CameraView view{};
        view.anchor = player_feet_pos(d, p);
        view.eye_height = demo_camera_eye_height(&a,p);
        view.yaw = p->yaw;
        view.pitch = p->pitch;
        renderer_render_dimension_to_target(&a.renderer, d, view, a.local_player_id, &a.world);
        if (present)
            renderer_draw_target_to_screen(&a.renderer);
        rlDrawRenderBatchActive();
        glEndQuery(GL_TIME_ELAPSED);
        const double submitted = GetTime();
        const double cpu = (submitted - start) * 1000.;
        if (present)
            EndDrawing();
        const double swap_ms = present ? (GetTime() - submitted) * 1000. : 0.;
        GLuint64 nanos = 0;
        glGetQueryObjectui64v(query, GL_QUERY_RESULT, &nanos);
        const auto wall = (GetTime() - start) * 1000.;
        const double gpu = nanos / 1e6;
        auto &r = a.renderer;
        if (old != a.dimension_id) {
            after = true;
        }
        bool boundary = old != a.dimension_id;
        if (a.dimension_id == a.hub_dimension) {
            for (const auto &face : r.lighting_surfaces) {
                if (!face.texture.id)
                    continue;
                if (reverse)
                    reused_hub_textures |= hub_textures.count(face.texture.texture.id) != 0;
                else
                    hub_textures.insert(face.texture.texture.id);
            }
        }
        u64 parked_bytes = r.retired_lightmap_bytes;
        for (const auto &entry : r.inactive_dimensions)
            parked_bytes += entry.gpu_bytes;
        peak_parked_bytes = std::max(peak_parked_bytes, parked_bytes);
        cache_within_budget &= r.inactive_dimensions.size() <= max_inactive_render_dimensions &&
                               r.retired_lightmaps.size() <= max_retired_lightmaps &&
                               parked_bytes <= inactive_render_gpu_budget;
        const char *phase = boundary           ? "cross"
                            : changing_heading ? "turn"
                            : reverse          ? "return"
                            : after            ? "arrival"
                                               : "approach";
        (boundary           ? crossing
         : changing_heading ? turning
         : reverse          ? returning
         : after            ? arrival
                            : approach)
            .push_back({wall, cpu, gpu});
        std::printf("FRAME %s %d %s %u %.3f %.3f %.3f portals=%.3f lighting=%.3f scene=%.3f topology=%.3f "
                    "texels=%llu updates=%u anchor=%d,%d,%d sk=%llu ek=%llu graph=%llu alloc=%u swap=%.3f\n",
                    name, frame, phase, a.dimension_id, wall, cpu, gpu, r.debug_portal_prepare_ms,
                    r.debug_lighting_update_ms, r.debug_radiance_scene_build_ms, r.debug_radiance_topology_ms,
                    static_cast<unsigned long long>(r.debug_radiance_surface_texels_submitted),
                    r.debug_radiance_surface_updates, r.radiance_anchor_chunk.x, r.radiance_anchor_chunk.y,
                    r.radiance_anchor_chunk.z, static_cast<unsigned long long>(r.radiance_scene_signature),
                    static_cast<unsigned long long>(r.radiance_emitter_signature),
                    static_cast<unsigned long long>(r.portal_transport_signature),
                    r.debug_radiance_surface_allocations, swap_ms);
        std::fflush(stdout);
        ++frame;
        return boundary;
    }
    void report(const char *phase, const std::vector<Frame> &values) {
        if (values.empty())
            return;
        std::printf("PORTAL_TIMING %s %s n=%zu", name, phase, values.size());
        for (int axis = 0; axis < 3; ++axis) {
            std::vector<double> data;
            for (auto f : values)
                data.push_back(axis == 0 ? f.wall : axis == 1 ? f.cpu : f.gpu);
            std::sort(data.begin(), data.end());
            auto q = [&](double p) {
                return data[std::max<size_t>(1, size_t(std::ceil(data.size() * p))) - 1];
            };
            std::printf(" %s_p50/p95/peak=%.3f/%.3f/%.3f",
                        axis == 0   ? "wall"
                        : axis == 1 ? "cpu"
                                    : "gpu",
                        q(.5), q(.95), data.back());
        }
        std::puts("");
    }
};
} // namespace
int run_portal_crossing_benchmark(bool smooth_turn, bool present, float lateral_offset) {
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(1280, 720, "OL portal crossing benchmark");
    bool ok = true;
    for (int route = 0; route < 2; ++route) {
        auto app = std::make_unique<DemoApp>();
        std::snprintf(app->world_name, sizeof(app->world_name), "hub");
        app->in_game = true;
        const double startup = GetTime();
        renderer_init(&app->renderer);
        const double generated = GetTime();
        demo_generate_world(app.get());
        renderer_ensure_target(&app->renderer);
        std::printf("PORTAL_STARTUP %s renderer_ms=%.3f world_and_programs_ms=%.3f\n",
                    route == 0 ? "School" : "Structure-X", (generated - startup) * 1000.,
                    (GetTime() - generated) * 1000.);
        auto *hub = world_get_dimension(&app->world, app->hub_dimension);
        const auto destination = route == 0 ? app->school_dimensions.front() : app->structure_dimensions[0];
        auto gate = std::find_if(hub->portals.begin(), hub->portals.end(),
                                 [&](const auto &p) { return p.destination.center.dimension == destination; });
        if (gate == hub->portals.end()) {
            ok = false;
            break;
        }
        Vector3 axis = world_delta_meters(gate->source.center, {}, 16);
        float yaw = std::atan2(axis.x, -axis.z);
        const Vector3 lateral={std::cos(yaw),0,std::sin(yaw)};
        demo_travel_to(app.get(), app->hub_dimension, Vector3{0,.01f,0}+lateral*lateral_offset, yaw, 0);
        unsigned int query = 0;
        glGenQueries(1, &query);
        Route run{app.get(), query, route == 0 ? "School" : "Structure-X", present};
        // Finish initial hub setup before timing the walk; destination has not yet been entered.
        run.tick();
        run.approach.clear();
        app->input.move = {0, 1};
        for (int n = 0; n < 200 && app->dimension_id != destination; ++n)
            run.tick();
        ok &= app->dimension_id == destination;
        for (int n = 0; n < (gate->shape == PortalShape::sphere ? 36 : 9); ++n)
            run.tick();
        app->input.move = {};
        for (int n = 0; n < 16; ++n)
            run.tick();
        run.reverse = true;
        auto *current = world_get_dimension(&app->world, app->dimension_id);
        auto *player = arena_get(&current->players, app->local_player_id);
        auto it = std::find_if(current->portals.begin(), current->portals.end(), [&](const auto &p) {
            return p.destination.center.dimension == app->hub_dimension;
        });
        if (it != current->portals.end()) {
            Vector3 dir = world_delta_meters(it->source.center, player_feet_pos(current, player), 16);
            const float heading = std::atan2(dir.x, -dir.z);
            const float start_yaw = player->yaw;
            const float arc = std::remainder(heading - start_yaw, 2.f * PI);
            const int turn_frames = smooth_turn ? 30 : 1;
            run.changing_heading = true;
            for (int step = 1; step <= turn_frames; ++step) {
                player->yaw = start_yaw + arc * step / turn_frames;
                if (smooth_turn)
                    run.tick();
            }
            run.changing_heading = false;
            app->input.move = {0, 1};
            for (int n = 0; n < 175 && app->dimension_id != app->hub_dimension; ++n)
                run.tick();
        }
        ok &= app->dimension_id == app->hub_dimension;
        app->input.move = {};
        for (int n = 0; n < 24; ++n)
            run.tick();
        run.report("approach", run.approach);
        run.report("crossings", run.crossing);
        run.report("arrival", run.arrival);
        run.report("turn", run.turning);
        run.report("return", run.returning);
        std::printf("PORTAL_CACHE %s peak_mib=%.1f reused_hub_lightmaps=%d within_budget=%d\n", run.name,
                    run.peak_parked_bytes / 1048576., run.reused_hub_textures, run.cache_within_budget);
        ok &= run.crossing.size() == 2 && run.reused_hub_textures && run.cache_within_budget;
        glDeleteQueries(1, &query);
        renderer_shutdown(&app->renderer);
        structure_x_shutdown_audio();
    }
    CloseWindow();
    return ok ? 0 : 1;
}
