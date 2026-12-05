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
    check(water->water.vertices.size() == 19968, "original 003 water mesh");
    step(app);
    check(water->water.time > t, "003 water shader clock advances");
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
    Vector3 eye = item.position + Vector3{1.f, 0, 0};
    Vector3 forward = {-1, 0, 0};
    check(structure_x_handle_item(app, 0, "item_store/1", 123, eye, forward), "store targeted item");
    check(!structure_x_handle_item(app, 0, "item_take/1", 456, eye, forward),
          "peer cannot take another player's stored item");
    go(app, 1, structure_x_spawn(1), PI);
    check(structure_x_handle_item(app, 1, "item_take/1", 123, {3, 1.2f, -3}, {0, 0, 1}),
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
    s.active_puzzle = 1;
    check(structure_x_load_shared(app, structure_x_save_shared(s)) && s.inventory && s.active_puzzle == 1,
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
        cube_route(app.get());
        chamber(app.get());
        inventory(app.get());
        app->structure_x.active_puzzle = -1;
        app->structure_x.inventory = false;
        authored_effects(app.get());
        reload_room(app.get());
        std::puts("Structure-X gameplay passed");
        return 0;
    } catch (const std::exception &ex) {
        std::fprintf(stderr, "Structure-X gameplay failed: %s\n", ex.what());
        return 1;
    }
}
