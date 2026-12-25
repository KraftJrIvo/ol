#include "world_tour.h"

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
#include <filesystem>
#include <memory>

namespace ol {
namespace {
Dimension* current(DemoApp* a) { return world_get_dimension(&a->world, a->dimension_id); }
PlayerEntity* player(DemoApp* a) { return arena_get(&current(a)->players, a->local_player_id); }
constexpr const char* output = "test-output/world-tour";
}

void WorldTour::check(bool ok, const char* detail) {
    ++checks;
    failed += !ok;
    std::printf("%s %s %s\n", ok ? "PASS" : "FAIL", route.c_str(), detail);
}

Vector3 WorldTour::feet() const {
    const auto* d = current(app);
    return world_delta_meters(player_feet_pos(d, player(app)), {}, d->chunk_size_m);
}

void WorldTour::tick() {
    auto& r = app->renderer;
    auto id = app->dimension_id;
    const Vector3 before = feet();
    BeginDrawing();
    const double start = GetTime();
    demo_fixed_step(app, 1.f / 60);
    auto* d = current(app);
    auto* p = player(app);
    demo_update_landscape_streaming(app, d, p);
    auto view = demo_player_view(app, d, p);
    if (brush) demo_paint_at_view(app,view,{22,235,123,255});
    const double simulated = GetTime();
    glBeginQuery(GL_TIME_ELAPSED, query);
    renderer_render_dimension_to_target(&r, d, view, app->local_player_id, &app->world);
    rlDrawRenderBatchActive();
    glEndQuery(GL_TIME_ELAPSED);
    const double submitted = GetTime();
    GLuint64 nanos = 0;
    glGetQueryObjectui64v(query, GL_QUERY_RESULT, &nanos);
    const double end = GetTime();
    EndDrawing();
    u64 parked = r.retired_lightmap_bytes;
    for (const auto& room : r.inactive_dimensions) parked += room.gpu_bytes;
    if (parked > inactive_render_gpu_budget || r.retired_lightmaps.size() > max_retired_lightmaps)
        check(false, "inactive room and pending deletion budget");
    const Vector3 pos = feet();
    // The tunnel and the landing in School connect distant locations
    // within one dimension. Report these discontinuities as crossings too.
    const bool crossed = id != app->dimension_id || Vector3Distance(before, pos) > 2;
    crossings += crossed;
    std::fprintf(frames, "%d,%s,%s,%s,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%llu,%u,%u,%u\n",
                 frame, route.c_str(), d->name, warming ? "settle" : crossed ? "cross" : "play",
                 pos.x, pos.y, pos.z, p->yaw, p->pitch, (end-start)*1000., (simulated-start)*1000.,
                 (submitted-simulated)*1000., nanos/1e6, r.debug_portal_prepare_ms, r.debug_lighting_update_ms,
                 r.debug_radiance_scene_build_ms, static_cast<unsigned long long>(r.debug_radiance_surface_texels_submitted),
                 r.debug_radiance_surface_allocations,r.debug_portal_native_views,r.debug_portal_cached_views);
    if (frame % 30 == 0) std::fflush(frames);
    ++frame;
    if (crossed) {
        std::printf("CROSS %s frame=%d dimension=%s ms=%.3f\n", route.c_str(), frame, d->name, (end-start)*1000.);
        shot(("cross-" + std::to_string(crossings)).c_str());
    }
}

void WorldTour::stage(const char* label, u32 dim, Vector3 pos, float yaw, float pitch) {
    route = label;
    app->input = {};
    check(demo_travel_to(app, dim, pos, yaw, pitch), "stage");
    warming = true;
    walk(15, 0);
    warming = false;
    std::fflush(frames);
    std::fflush(stdout);
}

void WorldTour::walk(int ticks, float forward, float strafe, float turn, float tilt, bool jump, bool crouch) {
    app->input.jump_pressed = jump;
    app->input.jump_held = jump;
    app->input.crouch = crouch;
    app->input.move = {strafe, forward};
    for (int i = 0; i < ticks; ++i) {
        auto* p = player(app);
        p->yaw += turn / ticks;
        p->pitch = clampf(p->pitch + tilt / ticks, -1.54f, 1.54f);
        tick();
    }
}

bool WorldTour::paint(bool sprite) {
    auto* d = current(app);
    auto* p = player(app);
    const auto view = demo_player_view(app, d, p);
    const auto eye = worldpos_offset(view.anchor, {0,view.eye_height,0}, d->chunk_size_m);
    const auto target = demo_interaction_ray(app, eye, forward_from_angles(view.yaw,view.pitch), 80, p);
    auto* dest = world_get_dimension(&app->world, target.origin.dimension);
    if (!target.hit || !dest || (sprite && !id_valid(target.sprite_id))) return false;
    const auto count = dest->painted_pixels.size();
    app->last_drag_pixel_valid = false;
    if (!demo_paint_at_view(app, view, ORANGE) || dest->painted_pixels.size() != count+1) return false;
    walk(2, 0);
    return demo_erase_at_view(app, view) && dest->painted_pixels.size() == count;
}

void WorldTour::shot(const char* label) {
    auto image = LoadImageFromTexture(app->renderer.target.texture);
    ImageFlipVertical(&image);
    const auto path = std::string(output) + "/" + label + ".png";
    if (!ExportImage(image, path.c_str())) check(false, "save screenshot");
    UnloadImage(image);
    ++captures;
    const Vector3 pos = feet();
    std::printf("SHOT %s frame=%d %s xyz=%.2f,%.2f,%.2f\n",label,frame,current(app)->name,pos.x,pos.y,pos.z);
    std::fflush(stdout);
}

namespace {
void tour_hub(WorldTour& t) {
    auto& a = *t.app;
    auto* hub = current(&a);
    t.stage("hub", a.hub_dimension, {0,.01f,2}, 0, -.1f);
    t.shot("concourse");
    t.walk(36, 0, 0, PI/2, -.94f);
    t.check(t.paint(), "paint and erase paving");
    t.check(hub->portals.size()==9, "nine Hub destinations");
    int index = 0;
    for (const auto& gate : hub->portals) {
        const auto dest = gate.destination.center.dimension;
        const auto axis = world_delta_meters(gate.source.center, {}, hub->chunk_size_m);
        const auto label = "gate-" + std::to_string(++index);
        t.stage(label.c_str(), a.hub_dimension, {0,.01f,0}, std::atan2(axis.x, -axis.z), 0);
        for (int n=0; n<180 && a.dimension_id==a.hub_dimension; ++n) {
            t.walk(1);
            if (n == 65) t.shot(label.c_str());
        }
        t.check(a.dimension_id==dest, "enter");
        if (a.dimension_id!=dest) continue;
        t.walk(gate.shape==PortalShape::sphere ? 36 : 9);
        t.walk(16,0);
        t.shot((label+"-arrival").c_str());
        const auto delta = world_delta_meters(gate.destination.center, player_feet_pos(current(&a),player(&a)), current(&a)->chunk_size_m);
        t.walk(32,0,0,std::remainder(std::atan2(delta.x,-delta.z)-player(&a)->yaw, 2*PI));
        for (int n=0; n<180 && a.dimension_id==dest; ++n) t.walk(1);
        t.check(a.dimension_id==a.hub_dimension, "walk back");
        t.walk(18, 0);
    }
}

void tour_structure(WorldTour& t) {
    auto& a = *t.app;
    for (int i=0; i<6; ++i) {
        const auto label = std::string("structure-") + structure_x_level_name(i);
        t.stage(label.c_str(), a.structure_dimensions[i], structure_x_spawn(i), PI, -.07f);
        t.shot(label.c_str());
        // The starting island in 003 ends before a full stride sequence.
        t.walk(i==3 ? 7 : 36,1,0,.25f,-.16f);
        t.walk(30,0,0,-.72f,-.72f);
        t.check(t.paint(), "paint and erase");
        t.walk(45,0,0,2.2f,.94f);
        t.shot((label+"-turn").c_str());
        t.check(demo_respawn_player(&a), "respawn");
        t.walk(20,0);
        t.check(player(&a)->on_ground, "grounded");
    }
    t.stage("tunnel", a.structure_dimensions[1], structure_x_spawn(1), PI, 0);
    t.check(structure_x_activate(&a,1,"button_for_space_cut/button"),"open tunnel");
    const auto& gate = current(&a)->portals[a.structure_x.rooms[1].portals[0]];
    const auto center = world_delta_meters(gate.source.center, {}, 16);
    const auto normal = safe_norm({gate.source.basis.m8,gate.source.basis.m9,gate.source.basis.m10});
    t.stage("tunnel", a.structure_dimensions[1], center + normal*2.f - Vector3{0,.5f,0},
            std::atan2(-normal.x,normal.z),0);
    t.walk(20,0,0,0,0,false,true);
    bool entered = false, returned = false;
    for (int i=0; i<1500; ++i) {
        t.walk(1,1,0,0,0,false,true);
        if (i==50) t.shot("tunnel");
        if (Vector3Distance(t.feet(),center)>500) entered=true;
        else if (entered) {returned=true; break;}
    }
    t.check(entered && returned,"crouch through both space cuts");
    t.walk(35);
    t.shot("tunnel-exit");
    t.stage("steps", a.structure_dimensions[3], {24,-8,0}, -PI/2, 0);
    for (int n=0; n<4; ++n) {
        a.input.sprint=true;
        t.walk(65);
        a.input.jump_pressed = a.input.jump_held = true;
        for (int j=0; j<2+n*2+37; ++j) {
            a.input.crouch = j>=2+n*2;
            t.tick();
        }
        a.input = {};
        t.walk(30,0);
        t.check(std::abs(t.feet().y+6-2*n)<.06f,"jump and tuck");
    }
    t.shot("steps");
}

void tour_interactions(WorldTour& t) {
    auto& a = *t.app;
    auto* hub = world_get_dimension(&a.world, a.hub_dimension);
    const auto gate = std::find_if(hub->portals.begin(), hub->portals.end(),
        [&](const auto& g){ return g.destination.center.dimension == a.structure_dimensions.front(); });
    if (gate==hub->portals.end()) {t.check(false,"corridor gate"); return;}
    auto pos = world_delta_meters(gate->source.center, {}, hub->chunk_size_m);
    pos.y=.01f;
    pos.z+=.45f;
    t.stage("door-idle",a.hub_dimension,pos,0,-.75f);
    t.walk(45,0);
    t.shot("brush-before");
    auto* receiver = world_get_dimension(&a.world, a.structure_dimensions[0]);
    const auto marks = receiver->painted_pixels.size();
    t.route = "door-draw";
    t.brush = true;
    for (int i=0; i<150; ++i) {
        player(&a)->yaw = .35f * std::sin(i*.13f);
        player(&a)->pitch = -.95f + .0038f*i;
        t.tick();
    }
    t.brush = false;
    a.last_drag_pixel_valid = false;
    t.shot("brush-after");
    std::printf("BRUSH frames=150 new_marks=%zu\n",receiver->painted_pixels.size()-marks);
    t.check(receiver->painted_pixels.size()>marks+60 && hub->painted_pixels.empty(),"continuous stroke in destination only");

    for (int i : {1,2,5}) {
        const auto& item = a.structure_x.items[i];
        const auto label = "prop-" + std::to_string(i);
        const auto offset = i==1 ? Vector3{1.f,0,0} : Vector3{-1.f,0,0};
        t.stage((label+"-idle").c_str(),a.structure_dimensions[item.level],
                {item.position.x+offset.x,.01f,item.position.z},i==1 ? -PI/2 : PI/2,-.90f);
        t.walk(40,0);
        const Vector3 delta=item.position-t.feet()-Vector3{0,demo_camera_eye_height(&a,player(&a)),0};
        player(&a)->yaw=std::atan2(delta.x,-delta.z);
        player(&a)->pitch=std::atan2(delta.y,std::hypot(delta.x,delta.z));
        t.tick();
        t.shot((label+"-rest").c_str());
        a.frame_input.mouse_right_down=true;
        t.route=label+"-grab";
        t.tick();
        t.check(a.structure_x.held==i,"pick up");
        if (a.structure_x.held==i) {
            t.walk(30,0,0,0,1.f);
            const auto lighting = a.renderer.radiance_emitter_signature;
            const auto lamps = a.renderer.debug_fast_lights;
            t.walk(65,0,0,.74f,-.16f);
            t.shot((label+"-held").c_str());
            // The chamber cube changes chunk membership during this turn.
            // No light or fixed surface changes in either view of the room.
            if (i==5) t.check(a.renderer.fast_lighting ? lamps && lamps==a.renderer.debug_fast_lights :
                              lighting && lighting==a.renderer.radiance_emitter_signature,
                              "carrying across a chunk preserves chamber lighting");
            t.walk(55,0,0,-.8f,.13f);
            t.check(a.structure_x.held==i,"carry during turn");
        }
        a.frame_input.mouse_right_down=false;
        t.route=label+"-drop";
        t.walk(60,0);
        t.check(a.structure_x.held<0,"release");
    }
}

void tour_originals(WorldTour& t) {
    auto& a = *t.app;
    for (auto id : {arena_id_at_slot(&a.world.dimensions,1), a.cave_dimension, a.hills_dimension}) {
        const auto* d = world_get_dimension(&a.world,id);
        t.stage(d->name,id,id==a.cave_dimension ? Vector3{8,0,27} : Vector3{0,.05f,8},0,-.05f);
        t.check(demo_respawn_player(&a),"spawn");
        t.walk(18,0);
        t.shot(d->name);
        t.walk(120,1,0,.45f,-.35f);
        t.walk(35,0,0,0,-.65f);
        t.check(t.paint(),"paint and erase");
        t.walk(75,1,0,-.9f,1.f);
        t.shot((std::string(d->name)+"-walk").c_str());
    }
}
} // namespace
} // namespace ol

int run_world_tour(bool interactions_only,bool fast) {
    using namespace ol;
    std::filesystem::create_directories(output);
    auto* frames = std::fopen("test-output/world-tour/frames.csv","w");
    if (!frames) return 1;
    std::fputs("frame,route,room,phase,x,y,z,yaw,pitch,wall_ms,simulation_ms,submit_ms,gpu_ms,portals_ms,lighting_ms,scene_ms,texels,allocations,live_views,cached_views\n",frames);
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(1280,720,"OL world tour");
    auto a = std::make_unique<DemoApp>();
    std::snprintf(a->world_name,sizeof(a->world_name),"hub");
    a->in_game = true;
    renderer_init(&a->renderer);
    a->renderer.fast_lighting=fast;
    demo_generate_world(a.get());
    renderer_ensure_target(&a->renderer);
    WorldTour t{a.get()};
    t.frames = frames;
    glGenQueries(1,&t.query);
    if (!interactions_only) {
        tour_hub(t);
        tour_originals(t);
        tour_structure(t);
        tour_school(t);
    }
    tour_interactions(t);
    glDeleteQueries(1,&t.query);
    if (std::fclose(frames)) t.check(false,"write frames");
    renderer_shutdown(&a->renderer);
    if (!a->renderer.retired_lightmaps.empty() || a->renderer.retired_lightmap_bytes)
        t.check(false, "release pending lightmaps on shutdown");
    std::printf("TOUR frames=%d checks=%d failures=%d crossings=%d images=%d\n",
                t.frame,t.checks,t.failed,t.crossings,t.captures);
    structure_x_shutdown_audio();
    CloseWindow();
    return t.failed ? 1 : 0;
}
