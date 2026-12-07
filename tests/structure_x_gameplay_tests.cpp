#include "demo/demo.h"
#include "demo/structure_x_puzzles.h"
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>

namespace {
using namespace ol;
void check(bool condition, const std::string &message) {
    if (!condition)
        throw std::runtime_error(message);
}
Dimension *dim(DemoApp *app) { return world_get_dimension(&app->world, app->dimension_id); }
Vector3 meters(WorldPos p) { return world_delta_meters(p, {}, 16); }
Vector3 feet(DemoApp *app) {
    return meters(player_feet_pos(dim(app), arena_get(&dim(app)->players, app->local_player_id)));
}
void step(DemoApp *app, int count = 1) {
    for (int i = 0; i < count; ++i)
        demo_fixed_step(app, 1.f / 60);
}
void go(DemoApp *app, int level, Vector3 pos, float yaw) {
    app->input = {};
    check(demo_travel_to(app, app->structure_dimensions[level], pos, yaw, 0), "position player");
}
void unvisited_prop_physics(DemoApp* app) {
    const auto unloaded_observer = app->structure_dimensions[5];
    for (const auto& prop : app->structure_x.items)
        check(prop.mass != invalid_id && prop.mass_level == prop.level, "each loaded prop has a body before first entry");
    for (int n=0;n<120;++n) {
        physics_step_world(&app->world,unloaded_observer,1.f/60,structure_x_mass_crossed,app);
        structure_x_tick_items(app,1.f/60);
    }
    for (const auto& prop : app->structure_x.items) {
        const auto* room=world_get_dimension(&app->world,app->structure_dimensions[prop.level]);
        const auto* body=arena_get(&room->physics.masses,prop.mass);
        check(body && body->touched_ground && Vector3LengthSqr(prop.velocity)<1e-5f,
              "offscreen props settle before entry or portal previews change room");
    }
}
void room_outputs(DemoApp* app) {
    check(std::string(structure_x_step_bank(2, {0, 0, 1.5f})) == "carpet" &&
              std::string(structure_x_step_bank(2, {3, 0, 1.5f})) == "default",
          "002 footstep area bounds");
    const Matrix water = structure_x_authored_transform(3, "steps_water/collision");
    check(std::string(structure_x_step_bank(3, {water.m12, water.m13, water.m14})) == "shallow_water" &&
              std::string(structure_x_step_bank(3, {0, 0, 0})) == "default",
          "003 footstep area uses authored transform");
    auto* scene = world_get_dimension(&app->world, app->structure_dimensions[1]);
    const auto& refs = app->structure_x.rooms[1];
    const auto lamp = std::find_if(refs.meshes.begin(), refs.meshes.end(),
                                   [](const auto& ref) { return ref.path == "button_for_space_cut/LED1/LED"; });
    check(lamp != refs.meshes.end(), "authored cut indicator exists");
    check(structure_x_activate(app, 1, "button_for_space_cut/button"), "switch authored cut output on");
    const auto* lit = arena_get(&scene->meshes, lamp->mesh);
    check(lit && !lit->lit && lit->color.r == 241 && lit->color.g == 0 && lit->color.b == 255,
          "authored indicator enables original LED emission color");
    for (int n = 0; n < 4; ++n)
        check(scene->portals[refs.portals[n]].enabled, "cut channel controls each authored opening");
    check(structure_x_activate(app, 1, "button_for_space_cut/button") &&
              !scene->portals[refs.portals[0]].enabled && lit->lit && lit->color.r == 0,
          "same authored channel turns emission and gates off");
}
void locomotion(DemoApp* app) {
    for (int room = 0; room < 6; ++room) {
        go(app, room, {0, -55, 0}, 0);
        step(app);
        check(app->structure_x.dead, "falling below room marks player dead");
        check(demo_respawn_player(app), "safe respawn in room " + std::to_string(room));
        step(app, 90);
        auto* player = arena_get(&dim(app)->players, app->local_player_id);
        check(player->on_ground && !app->structure_x.dead && feet(app).y > -12, "supported respawn");
    }
    for (int sign : {-1, 1}) {
        go(app, 2, {0, 0, 2.8f}, sign * PI / 2);
        app->input.move.y = 1;
        app->input.sprint = true;
        step(app, 120);
        check(std::abs(feet(app).x) > 4.4f && std::abs(feet(app).x) < 4.68f,
              "002 long rotated side wall blocks sprint near its far end");
    }
    go(app, 3, {24, -8, 0}, -PI / 2);
    for (int riser = 0; riser < 4; ++riser) {
        const float lower = -8.f + 2.f * riser;
        app->input.move.y = 1;
        app->input.sprint = true;
        step(app, 65);
        check(std::abs(feet(app).y - lower) < .04f, "003 blocks the two-metre riser while walking");
        app->input.jump_pressed = app->input.jump_held = true;
        step(app, 2 + riser * 2);
        app->input.crouch = true;
        step(app, 37);
        app->input = {};
        step(app, 30);
        check(std::abs(feet(app).y - lower - 2.f) < .06f,
              "003 jump and tuck onto riser " + std::to_string(riser) + " at x=" + std::to_string(feet(app).x) +
                  " y=" + std::to_string(feet(app).y));
    }
    go(app, 2, {0, 0, 2}, 0);
    app->input.move.y = 1;
    step(app, 12);
    auto* player = arena_get(&dim(app)->players, app->local_player_id);
    const float bob = player->head_bob;
    check(bob > .01f && bob <= .2f, "walking adds source stride camera motion");
    app->profile.head_bob = false;
    check(std::abs(demo_camera_eye_height(app, player) - player->eye_height - player->camera_y_offset) < 1e-5f,
          "head bob toggle keeps the physical eye and step smoothing");
    app->profile.head_bob = true;
    app->input.crouch = true;
    step(app);
    check(player->head_bob == 0, "crouching suppresses head bob");
}
void item_crosses_worlds(DemoApp* app) {
    const int source = 1;
    const u32 source_id = app->structure_dimensions[source];
    const u32 dest_id = world_add_dimension(&app->world, "other game room", 8, 64);
    auto* a = world_get_dimension(&app->world, source_id);
    auto* b = world_get_dimension(&app->world, dest_id);
    const int destination = structure_x_item_location(app, dest_id);
    auto point = [](u32 id, const Dimension* dim, Vector3 pos) {
        return make_world_pos(id, pos, dim->chunk_size_m);
    };
    const Vector3 base{80, 0, 80}, landing{-50, 0, 40};
    for (auto [room, ground] : {std::pair{a, point(source_id, a, base + Vector3{0, -.5f, 0})},
                                std::pair{b, point(dest_id, b, landing + Vector3{0, -.5f, 0})}}) {
        BoxCollider floor{};
        floor.pos = ground;
        floor.half = {4, .5f, 4};
        physics_add_box(&room->physics, floor);
    }
    Portal gate{};
    gate.source.center = point(source_id, a, base + Vector3{0, 1, 0});
    gate.destination.center = point(dest_id, b, landing + Vector3{0, 1, 0});
    const auto entry_gate=dimension_add_portal(a, gate);
    std::swap(gate.source, gate.destination);
    const auto exit_gate=dimension_add_portal(b, gate);
    go(app, source, base + Vector3{0, 0, .6f}, 0);
    app->frame_input = {};
    step(app, 2);
    auto& state = app->structure_x;
    auto& ball = state.items[2];
    if (ball.mass_level >= 0 && ball.mass != invalid_id) {
        auto* previous = world_get_dimension(&app->world, app->structure_dimensions[ball.mass_level]);
        arena_remove(&previous->physics.masses, ball.mass);
    }
    ball = {};
    ball.level = source;
    ball.position = base + Vector3{0, 1.67f, .18f};
    ball.velocity = {0, 0, -4.f};
    step(app, 8);
    check(ball.level == destination && ball.mass_level == destination && ball.velocity.z > 2.f,
          "free ball enters non-Structure world and retains mapped velocity");
    check(arena_get(&b->physics.masses, ball.mass) && state.rooms[destination].meshes.size() > 0,
          "transported body and visible mesh share destination");
    const auto saved = structure_x_save(state);
    StructureXState restored{};
    check(structure_x_load(&restored, saved) && restored.items[2].level == destination,
          "save/load retains prop in external world");
    app->frame_input.mouse_right_down = true;
    step(app);
    check(state.held == 2, "ordinary hand input grabs through a flat portal while player stays in source");
    step(app, 8);
    check(state.held == 2 && ball.mass_level == destination && app->dimension_id == source_id,
          "remote grab keeps physical body on the far side");
    app->frame_input.mouse_left_down = true;
    step(app);
    check(state.held < 0 && ball.velocity.z > 4.f, "throw through aperture uses destination direction");
    const float z = ball.position.z;
    app->frame_input = {};
    step(app, 4);
    check(ball.position.z > z + .1f, "thrown body continues in an unoccupied world");

    go(app, source, base + Vector3{3, 0, 2}, 0);
    const auto remote_id =
        dimension_add_player(a, "peer", WHITE, point(source_id, a, base + Vector3{0, 0, .6f}), false);
    auto* peer = arena_get(&a->players, remote_id);
    peer->yaw = 0;
    app->remote_peer_ids[0] = 91;
    app->remote_dimension_ids[0] = source_id;
    app->remote_player_ids[0] = remote_id;
    app->net.lobby_owner = true;
    auto* body = arena_get(&b->physics.masses, ball.mass);
    body->pos = body->prev = point(dest_id, b, landing + Vector3{0, 1.7f, .55f});
    ball.velocity = {};
    structure_x_tick_items(app, 1.f / 60);
    const auto from=point(source_id,a,base+Vector3{0,1.7f,.6f});
    const auto grab_eye=point(source_id,a,base+Vector3{0,1.7f,1.25f});
    const auto grab_hit=demo_interaction_ray(app,grab_eye,{0,0,-1},2.f,peer);
    check(structure_x_handle_item(app,destination,"item_grab/2",91,grab_eye,{0,0,-1},&grab_hit) &&
          std::abs(ball.grip_distance-grab_hit.source_distance)<.001f,
          "host accepts authenticated remote grab from mapped aperture ray");
    const float original = ball.position.z;
    for (int tick = 0; tick < 12; ++tick) {
        structure_x_service_remote(app, 1.f / 60);
        physics_step_world(&app->world, source_id, 1.f / 60, structure_x_mass_crossed, app);
        structure_x_tick_items(app, 1.f / 60);
    }
    check(ball.level == destination && ball.position.z > original + .1f,
          "host pursues remote player's grip across aperture");
    check(!structure_x_handle_item(app, source, "item_throw/2", 92, from, {0, 0, -1}),
          "different peer cannot throw a held body");
    check(structure_x_handle_item(app, source, "item_throw/2", 91, from, {0, 0, -1}),
          "owner throws from near side while item stays in remote world");
    const auto v = physics_mass_velocity(body, b->chunk_size_m, (1.f / 60) / b->physics.substeps);
    check(!ball.grabbed && ball.level == destination && v.z > 5.f,
          "host preserves remote pose and maps throw direction (v.z=" + std::to_string(v.z) +
              ", location=" + std::to_string(ball.level) + ")");
    // Two metres of original reach now cover over four destination metres.
    a->portals[entry_gate].destination.basis.m10=3.f;
    b->portals[exit_gate].source.basis.m10=3.f;
    body->pos = body->prev = point(dest_id, b, landing + Vector3{0, 1.7f, 3.f});
    ball.position = world_delta_meters(body->pos, {}, b->chunk_size_m);
    ball.velocity = {};
    structure_x_tick_items(app, 1.f / 60);
    MeshInstance blocker{};
    blocker.geometry=dimension_add_geometry(b,make_box_geometry("grip occluder",{1,1,.12f}));
    blocker.origin=point(dest_id,b,landing+Vector3{0,1.7f,1.f});
    blocker.bounds_radius=1.f;
    const auto blocker_id=dimension_add_mesh(b,blocker);
    const auto blocked=demo_interaction_ray(app,from,{0,0,-1},2.f,peer);
    check(blocked.mesh_id==blocker_id &&
          !structure_x_handle_item(app,destination,"item_grab/2",91,from,{0,0,-1},&blocked) &&
          !structure_x_handle_item(app,destination,"item_store/2",91,from,{0,0,-1},&blocked),
          "ordinary destination geometry blocks both grab and store through a scaled doorway");
    dimension_remove_mesh(b,blocker_id);
    const auto visible = demo_interaction_ray(app, from, {0, 0, -1}, 2.f, peer);
    check(visible.hit && visible.mesh_id != invalid_id && visible.origin.dimension == dest_id &&
          visible.distance>2.f && visible.source_distance<2.f,
          "cross-portal reach is measured in source metres");
    check(structure_x_handle_item(app,destination,"item_grab/2",91,from,{0,0,-1},&visible) &&
          std::abs(ball.grip_distance-visible.source_distance)<.001f,
          "peer grabs beyond two destination metres with the source-space grip distance");
    check(structure_x_handle_item(app,destination,"item_store/2",91,from,{0,0,-1},&visible),
          "peer stores the same far-side prop");
    const auto hidden = demo_interaction_ray(app, from, {0, 0, -1}, 2.f, peer);
    check(!hidden.hit && !arena_get(&b->meshes, visible.mesh_id) && ball.mass == invalid_id,
          "stored prop removes its collider and painted-ray target in destination");
    check(structure_x_handle_item(app,source,"item_take/2",91,from,{0,0,-1},&hidden) &&
          ball.level==destination && std::abs(ball.position.z-(landing.z+(.66f*2.f-.6f)*3.f))<.01f,
          "inventory placement maps the hand distance through the scaled doorway");
    app->net.lobby_owner = false;
}
void cube_route(DemoApp *app) {
    auto &s = app->structure_x;
    constexpr int codes[] = {0, 1, 2, 3, 10, 900};
    check(!structure_x_activate(app, 0, "port_cube/cube/button/button"),
          "PortCube rejects current nearby destination");
    for (int target : {1, 2, 3, 4, 5, 0}) {
        int source = s.cube_level;
        Vector3 cube = s.cube_position;
        go(app, source, {cube.x + 1.8f, 0, cube.z}, -PI / 2);
        int code = codes[target];
        for (int digit = 0; digit < 3; ++digit) {
            int value = code / (digit == 0 ? 100 : digit == 1 ? 10 : 1) % 10;
            for (int n = 0; n < value; ++n)
                check(structure_x_activate(app, source,
                                           "port_cube/cube/seg" + std::to_string(digit) + "/btn_arrow2/button"),
                      "increment digit");
        }
        check(s.cube_code == code, "three numeric controls");
        check(structure_x_activate(app, source, "port_cube/cube/button/button"), "launch PortCube");
        step(app, 82);
        check(s.cube_level == target && s.warp_to == target &&
                  s.rooms[source].cube_portal < dim(app)->portals.size(),
              "cube reaches requested room and leaves gate open");
        check(dim(app)->portals[s.rooms[source].cube_portal].enabled, "active source gate");
        app->input.move = {0, 1};
        for (int n = 0; n < 120 && app->dimension_id == app->structure_dimensions[source]; ++n)
            step(app);
        if (app->dimension_id != app->structure_dimensions[target]) {
            auto f = feet(app);
            std::fprintf(stderr, "PortCube %d -> %d, feet %.2f %.2f %.2f, at cube %.2f %.2f %.2f\n", source,
                         target, f.x, f.y, f.z, cube.x, cube.y, cube.z);
        }
        check(app->dimension_id == app->structure_dimensions[target],
              "actual player crosses PortCube to room " + std::to_string(target));
        app->input = {};
        step(app);
        check(s.warp_to < 0 && !world_get_dimension(&app->world, app->structure_dimensions[source])
                                    ->portals[s.rooms[source].cube_portal]
                                    .enabled,
              "PortCube closes after entry");
    }
}
void chamber(DemoApp *app) {
    auto &s = app->structure_x;
    auto *room = world_get_dimension(&app->world, app->structure_dimensions[1]);
    go(app, 1, structure_x_spawn(1), PI);
    check(!structure_x_activate(app, 1, "combiner/button_panel/button_open/button"),
          "missing portal cannot open");
    check(structure_x_activate(app, 1, "combiner/button_panel/button_create/button") && s.portal_created,
          "create chamber portal");
    check(structure_x_activate(app, 1, "combiner/button_panel/button_open/button") &&
              room->portals[s.rooms[1].portals[4]].enabled,
          "open chamber portal");
    check(structure_x_activate(app, 1, "combiner/button_panel/button_create/button") && !s.portal_open,
          "destruction closes chamber portal");
    check(structure_x_activate(app, 1, "combiner/7seg1/btn_arrow/button") && s.display_code == 90,
          "independent chamber display wraps down");
    check(structure_x_activate(app, 1, "button_for_space_cut/button"), "enable four space cuts");
    const auto &first = room->portals[s.rooms[1].portals[0]];
    const auto center = meters(first.source.center);
    const Vector3 normal = safe_norm({first.source.basis.m8, first.source.basis.m9, first.source.basis.m10});
    Vector3 approach = center + normal * 2.f;
    approach.y -= .5f;
    go(app, 1, approach, std::atan2(-normal.x, normal.z));
    app->input.crouch = true;
    step(app, 20);
    app->input.move = {0, 1};
    bool entered = false, returned = false;
    for (int n = 0; n < 1500; ++n) {
        step(app);
        if (Vector3Distance(feet(app), center) > 500)
            entered = true;
        else if (entered) {
            returned = true;
            break;
        }
    }
    auto f = feet(app);
    if (!entered || !returned)
        std::fprintf(stderr, "001 end at %.2f %.2f %.2f, entered %d, returned %d\n", f.x, f.y, f.z,
                     int(entered), int(returned));
    check(entered && returned, "001 crouch walk through the remote tunnel and back");
    app->input = {};
    auto &obj = s.items[2];
    auto grab_at_entrance = [&]() {
        go(app, 1, approach, std::atan2(-normal.x, normal.z));
        app->frame_input = {};
        app->input.crouch = true;
        step(app, 20);
        auto *ply = arena_get(&room->players, app->local_player_id);
        const Vector3 eye = meters(player_eye_pos(room, ply));
        const Vector3 at = eye - normal * 1.35f;
        obj.level = 1;
        obj.stored = false;
        obj.grabbed = false;
        obj.position = at;
        obj.velocity = {};
        auto *m = arena_get(&room->physics.masses, obj.mass);
        check(m != nullptr, "ball has native physics body");
        m->pos = m->prev = make_world_pos(app->dimension_id, at, 16);
        // Refresh the visible copy at the physics pose, then grab through normal input.
        step(app);
        app->frame_input.mouse_right_down = true;
        step(app);
        check(s.held == 2, "right mouse grabs the authored ball at the hand target");
        auto orientation = obj.rotation;
        obj.angular_velocity = {0, 8, 3};
        step(app, 4);
        check(std::abs(Vector4DotProduct(orientation, obj.rotation)) > .99999f &&
                  Vector3LengthSqr(obj.angular_velocity) < 1e-8f,
              "holding a spinning object locks its orientation");
    };
    grab_at_entrance();
    app->frame_input.mouse_left_down = true;
    step(app);
    check(s.held < 0, "left click releases and throws the held ball");
    app->frame_input = {};
    for (int n = 0; n < 60 && Vector3Distance(obj.position, center) < 500; ++n)
        step(app);
    check(Vector3Distance(obj.position, center) > 500,
          "thrown ball crosses the 001 aperture under normal physics");
    grab_at_entrance();
    app->input.move = {0, 1};
    for (int n = 0; n < 150 && Vector3Distance(feet(app), center) < 500; ++n)
        step(app);
    check(Vector3Distance(feet(app), center) > 500 && s.held == 2,
          "crouching player walks through actual cut while holding");
    check(Vector3Distance(obj.position, center) > 500 && Vector3Distance(obj.position, feet(app)) < 3.5f,
          "held object follows through without double mapping");
    app->frame_input = {};
    app->input = {};
    step(app);
}
void authored_effects(DemoApp *app) {
    auto &s = app->structure_x;
    go(app, 3, structure_x_spawn(3), 0);
    step(app);
    auto *water = dim(app);
    const float t = water->water.time;
    float water_area=0;
    const auto& vertices=water->water.vertices;
    for (size_t i=2;i<vertices.size();i+=3)
        water_area+=0.5f*Vector3Length(Vector3CrossProduct(vertices[i-1]-vertices[i-2],vertices[i]-vertices[i-2]));
    check(vertices.size()<300 && std::abs(water_area-79584.f)<2.f,
          "003 planar water preserves the eight-sided source footprint with a boundary fan");
    step(app);
    check(water->water.time > t, "003 water shader clock advances");
    go(app,4,structure_x_spawn(4),0);
    const auto* recursive=dim(app);
    for (int i=0;i<4;++i) {
        const auto id=s.rooms[4].portals[i];
        check(id<recursive->portals.size(),"010 imports the paired shaft and doorway apertures");
        if (id>=recursive->portals.size()) continue;
        const auto& gate=recursive->portals[id];
        const bool vertical=i>=2;
        const auto p=meters(gate.source.center);
        check(gate.enabled && std::abs(Vector3Length({gate.source.basis.m0,gate.source.basis.m1,gate.source.basis.m2})-1)<.001f &&
              std::abs(Vector3Length({gate.source.basis.m4,gate.source.basis.m5,gate.source.basis.m6})-1.75f)<.001f &&
              (vertical ? std::abs(p.x)<.01f && std::abs(p.y-1.75f)<.01f : std::abs(p.x+8)<.01f),
              "010 live windows span both metres of the original cuts");
    }
    go(app, 5, structure_x_spawn(5), 0);
    step(app);
    const auto *bump = static_cast<const MeshInstance *>(nullptr);
    for (const auto &ref : s.rooms[5].meshes)
        if (ref.path == "bump")
            bump = arena_get(&dim(app)->meshes, ref.mesh);
    check(bump != nullptr, "900 bump exists");
    s.elapsed = 0;
    step(app);
    const Vector3 start = meters(bump->origin);
    step(app, 29);
    const Vector3 halfway = meters(bump->origin);
    step(app, 30);
    const Vector3 end = meters(bump->origin);
    check(halfway.x - start.x > .66f && Vector3Distance(start, end) < .04f, "one second source bump loop");
    go(app, 2, structure_x_spawn(2), 0);
    step(app);
    bool carpet = false;
    for (const auto &ref : s.rooms[2].meshes)
        if (ref.path == "room/carpet") {
            const auto *mesh = arena_get(&dim(app)->geometries, ref.geometry);
            for (u32 k = 0; k < mesh->triangle_count; ++k) {
                auto tri = mesh->triangles[k];
                Vector3 n = Vector3CrossProduct(mesh->vertices[tri.b] - mesh->vertices[tri.a],
                                                mesh->vertices[tri.c] - mesh->vertices[tri.a]);
                check(n.y >= 0, "002 authored carpet faces upward");
                carpet = true;
            }
        }
    check(carpet, "002 authored carpet present");
}
void reload_room(DemoApp *app) {
    auto &s = app->structure_x;
    go(app, 1, structure_x_spawn(1), PI);
    auto *room = dim(app);
    const auto eye = feet(app);
    s.tunnel_open = true;
    s.portal_created = true;
    s.portal_open = true;
    s.display_code = 827;
    s.displays_enabled = false;
    s.sky = 4;
    auto &loose = s.items[2];
    loose.position = {-.4f, 2, 0};
    loose.velocity = {0, 2, 1};
    auto &stored = s.items[3];
    stored.stored = true;
    stored.owner = 343;
    const auto imported_position = s.items[1].position;
    const auto imported_level = s.items[1].level;
    const auto geometry_count = room->geometries.count;
    const auto portal_count = room->portals.size();
    const auto light_count = room->punctual_lights.size();
    auto &ref = s.rooms[1].meshes.front();
    auto *mesh = arena_get(&room->meshes, ref.mesh);
    check(mesh != nullptr, "test scene asset is live before reload");
    auto original = mesh->color;
    mesh->color = PURPLE;
    room->punctual_lights[0].range = 0;
    room->portals[s.rooms[1].portals[5]].enabled = false;
    check(structure_x_reload_room(app, 1), "host reloads current room");
    mesh = arena_get(&room->meshes, ref.mesh);
    check(mesh && ColorIsEqual(mesh->color, original) && room->punctual_lights[0].range > 0,
          "room reload reconstructs scene instances and authored light");
    check(!s.tunnel_open && !s.portal_created && !s.portal_open && s.display_code == 0 && s.displays_enabled,
          "reload restores authored chamber controls");
    check(room->portals[s.rooms[1].portals[5]].enabled && !room->portals[s.rooms[1].portals[0]].enabled,
          "reload restores actual portal states");
    check(s.sky == 4 && stored.stored && stored.owner == 343 && s.items[1].level == imported_level &&
              Vector3Distance(s.items[1].position, imported_position) < .001f &&
              Vector3Distance(eye, feet(app)) < .001f,
          "other rooms, visiting items, inventory and player pose survive reload");
    check(Vector3Distance(loose.position, {6.75f, .25f, 2.75f}) < .001f &&
              Vector3LengthSqr(loose.velocity) == 0,
          "original loose prop returns to its authored pose");
    check(structure_x_reload_room(app, 1) && room->geometries.count == geometry_count &&
              room->portals.size() == portal_count && room->punctual_lights.size() == light_count,
          "repeated reload has stable asset counts");
    s.warp_to = 2;
    check(!structure_x_reload_room(app, 1), "cube transit blocks a state reset");
    s.warp_to = -1;
    s.display_code = 167;
    auto host = structure_x_save_shared(s);
    app->net.mode = net_client;
    app->net.in_lobby = true;
    app->net.lobby_owner = false;
    const auto revision = s.revision;
    check(structure_x_reload_room(app, 1) && s.display_code == 167 && s.pending_reload == 1 &&
              s.revision == revision,
          "guest requests refresh without changing shared state");
    check(structure_x_load_shared(app, host) && s.display_code == 167 && s.pending_reload == -1,
          "guest rebuilds from authoritative state");
    app->net = {};
    go(app, 5, structure_x_spawn(5), 0);
    structure_x_puzzles_init(&s);
    const auto cells = s.puzzle_cells[0];
    s.puzzle_history[0].push_back(cells);
    s.puzzle_cells[0][0] = -1;
    check(structure_x_reload_room(app, 5) && s.puzzle_cells[0] == cells && s.puzzle_history[0].empty() &&
              s.display_code == 167,
          "symbol room reset restores authored board without affecting chamber");
}
void inventory(DemoApp *app) {
    auto &s = app->structure_x;
    go(app, 0, structure_x_spawn(0), 0);
    step(app);
    auto &item = s.items[1];
    WorldPos eye=make_world_pos(app->dimension_id,item.position+Vector3{1.f,0,0},
                               world_get_dimension(&app->world,app->dimension_id)->chunk_size_m);
    Vector3 forward = {-1, 0, 0};
    check(structure_x_handle_item(app, 0, "item_store/1", 123, eye, forward), "store targeted item");
    check(!structure_x_handle_item(app, 0, "item_take/1", 456, eye, forward),
          "peer cannot take another player's stored item");
    go(app, 1, structure_x_spawn(1), PI);
    const auto hand=make_world_pos(app->dimension_id,{3,1.2f,-3},
                                   world_get_dimension(&app->world,app->dimension_id)->chunk_size_m);
    check(structure_x_handle_item(app, 1, "item_take/1", 123, hand, {0, 0, 1}),
          "take inventory item into another room");
    check(item.level == 1 && !item.stored, "inventory transfer has one owner/location");
    check(structure_x_activate(app, 0, "combiner/CSGBox3D/CSGBox5/button/button"), "cycle authored sky");
    StructureXState loaded;
    auto saved = structure_x_save(s);
    check(structure_x_load(&loaded, saved) && structure_x_save(loaded) == saved,
          "all durable state survives native save/load");
    check(!structure_x_load(&loaded, saved.substr(0, saved.size() - 4)) && structure_x_save(loaded) == saved,
          "truncated progress cannot replace a valid save");
    s.inventory = true;
    s.puzzle_cursor = 1;
    check(structure_x_load_shared(app, structure_x_save_shared(s)) && s.inventory && s.puzzle_cursor == 1,
          "shared state preserves local controls");
}
} // namespace
int run_structure_x_gameplay_tests() {
    try {
        auto app = std::make_unique<DemoApp>();
        app->linked_worlds = true;
        app->in_game = true;
        world_init(&app->world);
        for (int n = 0; n < 6; ++n)
            app->structure_dimensions[n] = world_add_dimension(&app->world, structure_x_level_name(n), 16, 64);
        for (int n = 0; n < 6; ++n) {
            auto *d = world_get_dimension(&app->world, app->structure_dimensions[n]);
            structure_x_build(app.get(), d, n);
            check(d->meshes.count > 0 && (!d->static_triangles.empty() || d->physics.boxes.count),
                  "authored room geometry and collision");
        }
        app->dimension_id = app->structure_dimensions[0];
        app->local_player_id = dimension_add_player(dim(app.get()), "test", WHITE,
                                                    make_world_pos(app->dimension_id, {}, 16), true);
        unvisited_prop_physics(app.get());
        room_outputs(app.get());
        locomotion(app.get());
        cube_route(app.get());
        chamber(app.get());
        inventory(app.get());
        app->structure_x.inventory = false;
        authored_effects(app.get());
        reload_room(app.get());
        item_crosses_worlds(app.get());
        std::puts("Structure-X gameplay passed");
        return 0;
    } catch (const std::exception &ex) {
        std::fprintf(stderr, "Structure-X gameplay failed: %s\n", ex.what());
        return 1;
    }
}
