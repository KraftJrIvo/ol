#include "demo/demo.h"
#include "demo/structure_x_puzzles.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace {
using namespace ol;
void check(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}
Dimension* current(DemoApp* app) { return world_get_dimension(&app->world, app->dimension_id); }
PlayerEntity* local(DemoApp* app) { return arena_get(&current(app)->players, app->local_player_id); }
WorldPos feet(DemoApp* app) { return player_feet_pos(current(app), local(app)); }
Vector3 meters(WorldPos pos) { return world_delta_meters(pos, {}, 16); }
void step(DemoApp* app, int count) {
    for (int i = 0; i < count; ++i)
        demo_fixed_step(app, 1.f / 60);
}
void walk_through(DemoApp* app, u32 dest, const std::string& label) {
    const u32 source = app->dimension_id;
    app->input.move = {0, 1};
    for (int frame = 0; frame < 175 && app->dimension_id == source; ++frame)
        step(app, 1);
    const Vector3 pos = meters(feet(app));
    if (app->dimension_id != dest)
        std::fprintf(stderr, "%s expected %u from %u, now %u at %.3f %.3f %.3f\n", label.c_str(), dest, source,
                     app->dimension_id, pos.x, pos.y, pos.z);
    check(app->dimension_id == dest, label + " crossing");
}

void walk_gate(DemoApp* app, const Portal& gate) {
    const u32 hub = gate.source.center.dimension, dest = gate.destination.center.dimension;
    auto* dim = world_get_dimension(&app->world, dest);
    const std::string label = dim->name;
    const Vector3 axis = meters(gate.source.center);
    const float yaw = std::atan2(axis.x, -axis.z);
    check(demo_travel_to(app, hub, {0, .01f, 0}, yaw, 0), "place on concourse");
    walk_through(app, dest, label + " outbound");
    // Keep walking until clear of the shell. Turn in place, then walk the same
    // route back.
    step(app, gate.shape == PortalShape::sphere ? 36 : 9);
    app->input.move = {};
    step(app, 16);
    check(app->dimension_id == dest, label + " destination stable");
    const auto pose = feet(app);
    if (!local(app)->on_ground || !player_can_use_height(dim, local(app), pose, player_stand_height_m)) {
        const auto p = meters(pose);
        std::fprintf(stderr, "%s arrival at %.4f %.4f %.4f ground=%d standing=%d\n", label.c_str(), p.x, p.y,
                     p.z, local(app)->on_ground,
                     player_can_use_height(dim, local(app), pose, player_stand_height_m));
    }
    check(local(app)->on_ground && player_can_use_height(dim, local(app), pose, player_stand_height_m),
          label + " destination supports a standing player");
    const Vector3 delta = world_delta_meters(gate.destination.center, pose, dim->chunk_size_m);
    local(app)->yaw = std::atan2(delta.x, -delta.z);
    walk_through(app, hub, label + " return");
    app->input.move = {};
    step(app, 16);
    check(local(app)->on_ground, label + " hub landing");
    std::printf("  %s walked both ways\n", label.c_str());
}

void portal_paint(DemoApp* app, const Portal& gate) {
    const u32 from=gate.source.center.dimension, to=gate.destination.center.dimension;
    const CameraView view{worldpos_offset(gate.source.center,{0,0,.6f},16),0,0,-.32f};
    const auto hit=demo_interaction_ray(app,view.anchor,forward_from_angles(view.yaw,view.pitch),10);
    check(hit.hit && hit.crossings==1 && hit.origin.dimension==to && id_valid(hit.mesh_id),
          "aperture ray selects a real triangle in the receiving corridor");
    auto* source=world_get_dimension(&app->world,from);
    auto* dest=world_get_dimension(&app->world,to);
    check(demo_paint_at_view(app,view,RED) && dest->painted_pixels.size()==1 && source->painted_pixels.empty(),
          "paint through a wall-mounted doorway belongs to its receiving dimension");
    check(dest->painted_pixels.front().mesh_id==hit.mesh_id && demo_erase_at_view(app,view) && dest->painted_pixels.empty(),
          "erase through the same opening targets the visible mark");
    const CameraView paving{make_world_pos(from,{1.25f,1.4f,2.5f},16),0,0,-1.2f};
    check(demo_paint_at_view(app,paving,BLUE) && source->painted_pixels.size()==1 && demo_erase_at_view(app,paving),
          "ordinary Hub paving remains editable");
}
void portal_button(DemoApp* app) {
    const int receiver = 0;
    auto& state = app->structure_x;
    auto* source = current(app);
    const auto from = app->dimension_id, to = app->structure_dimensions[receiver];
    auto* dest = world_get_dimension(&app->world,to);
    const auto& refs = state.rooms[receiver].meshes;
    const auto it = std::find_if(refs.begin(), refs.end(), [](const auto& ref) {
        return ref.path == "port_cube/cube/seg2/btn_arrow2/button";
    });
    check(it!=refs.end(),"cube units button exists");
    const auto* button = arena_get(&dest->meshes,it->mesh);
    const auto cube = state.cube_position;
    const Vector3 remote_eye{cube.x,player_stand_eye_m,cube.z+1.28f};
    const Vector3 direction = safe_norm(meters(button->origin)-remote_eye);
    const Vector3 origin{0,player_stand_eye_m,0};
    Portal gate{};
    // With opposing face normals the two ray frames differ only by translation.
    gate.source = {make_world_pos(from,origin+direction*.24f,16),MatrixIdentity()};
    gate.destination = {make_world_pos(to,remote_eye+direction*.24f,16),MatrixRotateY(PI)};
    const auto gate_id = dimension_add_portal(source,gate);
    check(demo_travel_to(app,from,{0,0,0},std::atan2(direction.x,-direction.z),std::asin(direction.y)),
          "stand in front of the button's test doorway");
    app->frame_input.mouse_left_down=false;
    step(app,1);
    app->frame_input.mouse_left_down=true;
    step(app,1);
    check(state.cube_code==1 && app->dimension_id==from && structure_x_uses_pointer(app),
          "real Hub-side click turns the receiving PortCube dial");
    app->frame_input.mouse_left_down=false;
    step(app,1);
    app->actions.use = true;
    step(app, 2);
    check(state.cube_code == 2 && !app->actions.use, "tap between ticks reaches the dial once");
    state.cube_code=0;
    source->portals[gate_id].enabled=false;
}
void portcube_routes(DemoApp* app) {
    constexpr int codes[]{0, 1, 2, 3, 10, 900};
    auto& state = app->structure_x;
    for (int route = 1; route <= 6; ++route) {
        const int level = state.cube_level;
        const int destination = route % 6;
        const auto cube = state.cube_position;
        check(demo_travel_to(app, app->structure_dimensions[level], {cube.x, .02f, cube.z - 1.42f}, PI, 0),
              "approach PortCube");
        app->input = {};
        step(app, 10);
        state.cube_code = codes[destination];
        check(structure_x_activate(app, level, "port_cube/cube/button"), "activate authored PortCube code");
        step(app, 82);
        check(state.warp_to == destination && state.rooms[level].cube_portal < current(app)->portals.size(),
              "PortCube opened");
        walk_through(app, app->structure_dimensions[destination],
                     "PortCube " + std::to_string(codes[destination]));
        app->input = {};
        step(app, 35);
        check(state.warp_to == -1 && state.cube_level == destination && local(app)->on_ground,
              "PortCube destination and floor");
    }
}

void roundtrip(DemoApp* app) {
    for (int i = 0; i < 6; ++i) {
        const u32 id = app->structure_dimensions[i];
        auto* dim = world_get_dimension(&app->world, id);
        check(demo_travel_to(app, id, structure_x_spawn(i), i * .11f, -.15f), "enter Structure-X");
        check(!app->structure_x.rooms[i].meshes.empty(), "authored room " + std::to_string(i));
        PaintedPixel pixel{};
        pixel.center = make_world_pos(id, {3, 0, 2}, 16);
        pixel.color = {static_cast<u8>(31 + i), 73, 107, 255};
        pixel.normal = {0, 1, 0};
        dimension_paint_pixel(dim, pixel);
    }
    const WorldPos before = feet(app);
    app->structure_x.cube_code = 3;
    ++app->structure_x.revision;
    check(app->profile.head_bob,"head bob defaults on");
    app->profile.head_bob = false;
    demo_record_world_state(app);
    demo_save_profile(app);
    app->profile.head_bob = true;
    demo_load_profile(app);
    check(!app->profile.head_bob,"head bob opt-out survives profile reload");
    demo_generate_world(app);
    check(app->dimension_id == before.dimension &&
              Vector3Length(world_delta_meters(before, feet(app), 16)) < .001f,
          "player dimension and feet persisted");
    check(std::fabs(local(app)->yaw - .55f) < .0001f, "saved view");
    check(app->structure_x.cube_code == 3, "Structure-X shared state persisted");
    for (int i = 0; i < 6; ++i) {
        auto* dim = world_get_dimension(&app->world, app->structure_dimensions[i]);
        check(dim->painted_pixels.size() == 1 && dim->painted_pixels.front().color.r == 31 + i,
              "per-dimension paint " + std::to_string(i));
    }
}

void remote_restore(DemoApp* app) {
    auto& net = app->net;
    net.mode = net_client;
    net.in_lobby = true;
    net.local_peer_id = 101;
    net.host_peer_id = 103;
    std::snprintf(net.world_name, sizeof(net.world_name), "hub");
    std::snprintf(net.session_name, sizeof(net.session_name), "%s", app->session_name);
    WorldPos target{app->school_dimensions[2], {1000000, 0, -1000000}, {.12345f, .01f, .54321f}};
    net.restore_player.dimension_id = target.dimension;
    net.restore_player.chunk = target.chunk;
    net.restore_player.local = target.local;
    net.restore_player_valid = true;
    net.peer_count = 1;
    net.peer_ids[0] = 103;
    net.remote_player_valid[0] = true;
    auto& remote = net.remote_players[0];
    remote.peer_id = 103;
    remote.dimension_id = app->structure_dimensions[4];
    net.received_paints.emplace_back();
    net.received_paints[0].dimension_id = app->structure_dimensions[0];
    net.received_paints[0].local = {5, 1, 2};
    net.received_paints[0].color = RED;
    demo_update_network_state(app);
    check(target.dimension == app->dimension_id &&
              Vector3Length(world_delta_meters(feet(app), target, 16)) < .001f,
          "network restore preserves chunk precision");
    auto* room = world_get_dimension(&app->world, app->structure_dimensions[4]);
    check(room->players.count == 1 && room->players.data[0].local == false,
          "remote player independent dimension");
    check(world_get_dimension(&app->world, app->structure_dimensions[0])->painted_pixels.size() == 2,
          "remote paint on inactive dimension");
    remote.dimension_id = app->hub_dimension;
    demo_update_network_state(app);
    check(room->players.count == 0 && world_get_dimension(&app->world, app->hub_dimension)->players.count == 1,
          "remote leaves old dimension");
}

void shared_progress(DemoApp* app) {
    auto& net = app->net;
    auto& state = app->structure_x;
    net.mode = net_hosting;
    net.lobby_owner = true;
    auto& session = app->profile.sessions[0];
    auto& saved = session.players[session.player_count++];
    saved.valid = true;
    saved.peer_id = 103;
    saved.dimension_id = app->structure_dimensions[3];
    net.remote_players[0].restore_applied = false;
    demo_update_network_state(app);
    check(saved.dimension_id == app->structure_dimensions[3],
          "unconfirmed client entry cannot overwrite host checkpoint");
    net.remote_players[0].restore_applied = true;
    demo_update_network_state(app);
    check(saved.dimension_id == app->hub_dimension, "confirmed remote pose saved in its current dimension");
    net.pending_paints[0].clear();
    net.peer_count = 2;
    net.peer_ids[1] = 107;
    net.remote_player_valid[1] = true;
    net.remote_players[1].peer_id = 107;
    net.remote_players[1].dimension_id = app->hub_dimension;
    demo_update_network_state(app);
    const auto& history = net.pending_paints[1];
    check(!history.empty() && history.back().erase_radius_pixels < 0 && net.pending_paints[0].empty(),
          "only the newcomer receives the history completion marker");
    for (u32 id : app->structure_dimensions) {
        bool found = false;
        for (const auto& pixel : history)
            if (pixel.dimension_id == id)
                found = true;
        check(found, "late join includes paint from each dimension");
    }
    const auto before = state.puzzle_cells[0];
    u64 hash = 14695981039346656037ull;
    for (int value : before)
        hash = (hash ^ static_cast<u32>(value)) * 1099511628211ull;
    int cell = 0;
    while (cell < int(before.size()) && structure_x_puzzle_moves(state, 0, cell).empty())
        ++cell;
    check(cell < int(before.size()), "first board has a legal authored move");
    const auto action = "board 0 move " + std::to_string(cell) + " 0 " + std::to_string(hash);
    net.structure_actions.push_back({103, 5, action});
    demo_update_network_state(app);
    check(state.puzzle_cells[0] == before, "out-of-world board request ignored");
    auto& peer = net.remote_players[0];
    peer.dimension_id = app->structure_dimensions[5];
    net.structure_actions.push_back({103, 5, action});
    demo_update_network_state(app);
    check(state.puzzle_cells[0] == before, "out-of-reach board request ignored in same room");
    auto* board_room = world_get_dimension(&app->world, peer.dimension_id);
    const auto* symbol = arena_get(&board_room->meshes,state.puzzle_symbol_meshes[0][cell]);
    check(symbol != nullptr, "authored board symbol is present");
    const auto pose = worldpos_offset(symbol->origin,{0,-player_stand_eye_m,-.85f},board_room->chunk_size_m);
    peer.chunk = pose.chunk;
    peer.local = pose.local;
    peer.yaw = PI;
    peer.pitch = 0;
    net.structure_actions.push_back({103, 5, action});
    demo_update_network_state(app);
    const auto after = state.puzzle_cells[0];
    if (after == before) {
        auto* actor = &board_room->players.data[0];
        const auto eye = meters(player_eye_pos(board_room,actor));
        const auto where = meters(symbol->origin);
        const auto hit = demo_interaction_ray(app,player_eye_pos(board_room,actor),forward_from_angles(actor->yaw,actor->pitch),2.08f,actor);
        std::fprintf(stderr, "board cell=%d symbol=%u hit=%u dist=%f actor=(%.3f %.3f %.3f) target=(%.3f %.3f %.3f) valid=%d\n",cell,state.puzzle_symbol_meshes[0][cell],hit.mesh_id,hit.distance,eye.x,eye.y,eye.z,where.x,where.y,where.z,structure_puzzle_validate_target(app,5,action,hit));
    }
    check(after != before && state.puzzle_history[0].size() == 1, "host applies a peer's legal board move");
    net.structure_actions.push_back({103, 5, action});
    demo_update_network_state(app);
    check(state.puzzle_cells[0] == after && state.puzzle_history[0].size() == 1, "stale board edit rejected");
    const std::string snapshot = structure_x_save_shared(state);
    net.mode = net_client;
    net.lobby_owner = false;
    net.just_entered_lobby = true;
    net.received_structure_state = snapshot;
    demo_update_network_state(app);
    check(world_get_dimension(&app->world, app->structure_dimensions[0])->painted_pixels.empty(),
          "new guest discards prior local paint before receiving host history");
    check(state.puzzle_cells[0] == after, "new guest receives shared board");
    state.inventory = true;
    state.inventory_selection = 4;
    state.puzzle_cursor = 3;
    net.received_structure_state = snapshot;
    demo_update_network_state(app);
    check(state.inventory && state.inventory_selection == 4 && state.puzzle_cursor == 3,
          "local menus survive host update");
}

void hills_paint_layout(DemoApp* app) {
    app->net={};
    // These are recorded surfaces of the old generator. This house is in
    // chunk (-5,1); its north-west yard was 1.315 m below its new foundation.
    std::ofstream("ol_state.txt") <<
        "OL_STATE 2\nworld 68696c6c73\nsession 6f6c6468696c6c73\nbegin 6f6c6468696c6c73 68696c6c73\n"
        "px -5 0 1 4.03125 .926918 4.03125 0 1 0 1 0 0 1 20 30\n"
        "px 0 -1 0 8.04 15 4 1 0 0 0 0 1 2 20 30\n"
        "px -5 0 1 3.8 2.221728 8 -1 0 0 0 0 1 3 20 30\n"
        "px -5 0 1 8 5.646728 8 0 1 0 1 0 0 4 20 30\n"
        "px -5 0 1 8 3.521728 7.6 0 1 0 1 0 0 5 20 30\n"
        "px -5 0 1 3.775 3.1 7 -1 0 0 0 0 1 6 20 30\n"
        "end\n";
    demo_load_profile(app);
    demo_generate_world(app);
    const std::array<Vector3,6> expected = {{{-75.96875f,2.241728f,20.03125f}, {8,-1,4},
        {-76.225f,2.221728f,24},{-72,5.671728f,24},{-72,3.481728f,23.6f},{-76.225f,3.1f,23}}};
    auto verify=[&] {
        const auto& marks=current(app)->painted_pixels;
        check(marks.size()==expected.size(),"old Hills paint count");
        for (const auto& mark:marks) {
            const int index=mark.color.r-1;
            check(index>=0 && index<int(expected.size()) && Vector3Distance(meters(mark.center),expected[index])<.001f,
                  "legacy Hills paint at actual yard, edge, roof or fixture "+std::to_string(index));
        }
    };
    verify();
    demo_record_world_state(app);
    demo_save_profile(app);
    demo_load_profile(app);
    demo_generate_world(app);
    verify();

    // A remote legacy mark can arrive while its chunk is unloaded. Both a
    // current history resend and the remote legacy eraser must hit that mark.
    NetPaintPixel wire{};
    wire.dimension_id=app->hills_dimension;
    wire.chunk={-5,0,1};
    wire.local={4.03125f,.926918f,4.03125f};
    wire.color={1,20,30,255};
    app->net.received_paints.push_back(wire);
    NetPaintPixel converted=wire;
    converted.local.y=2.241728f;
    app->net.received_paints.push_back(converted);
    demo_update_network_state(app);
    verify();
    wire.erase_radius_pixels=1;
    app->net.received_paints.push_back(wire);
    demo_update_network_state(app);
    check(current(app)->painted_pixels.size()==expected.size()-1,"legacy Hills remote eraser");
}

void legacy(DemoApp* app) {
    app->net = {};
    std::ofstream("ol_state.txt") << "OL_STATE 2\nworld 63617665\nsession 6c6567616379\nbegin 6c6567616379 "
                                     "63617665\n"
                                     "p 0 1 0 -1 0.25 0 1.5 0.6 0 0.35 1.8 1 2 3 706c61796572\n"
                                     "px 0 0 0 2.5 0 2.5 0 1 0 1 0 0 8 9 10\nend\n";
    demo_load_profile(app);
    demo_generate_world(app);
    check(!app->linked_worlds && app->dimension_id == 0 && std::strcmp(current(app)->name, "cave") == 0,
          "legacy single cave world");
    check(feet(app).chunk.x == 1 && feet(app).chunk.z == -1 && std::fabs(local(app)->yaw - .6f) < .0001f,
          "legacy player dimension");
    check(current(app)->painted_pixels.size() == 1 && current(app)->painted_pixels.front().color.r == 8,
          "legacy paint dimension");
}
void display_motion(DemoApp* app) {
    auto* player = local(app);
    const auto actual = feet(app);
    app->previous_feet = worldpos_offset(actual, {-.18f, 0, 0}, 16);
    app->fixed_accum = 1.f / 120;
    app->previous_eye_height = demo_camera_eye_height(app, player) - .04f;
    const auto view = demo_player_view(app, current(app), player);
    check(std::fabs(world_delta_meters(actual, view.anchor, 16).x - .09f) < .0001f &&
              std::fabs(view.eye_height - demo_camera_eye_height(app, player) + .02f) < .0001f,
          "display samples the half-step across a chunk boundary");
    check(demo_travel_to(app, app->dimension_id, {0, .02f, 2}, 0, 0) &&
              !id_valid(app->previous_feet.dimension), "same-room teleport clears interpolation");
    app->fixed_accum = 0;
}
void full_profile(DemoApp* app) {
    app->profile.session_count = max_saved_sessions;
    auto& oldest = app->profile.sessions.back();
    oldest.valid = true;
    std::snprintf(oldest.name, sizeof(oldest.name), "keep-me");
    oldest.painted_pixels.resize(1);
    std::snprintf(app->session_name, sizeof(app->session_name), "new-name");
    check(!demo_prepare_host_session(app) && std::strcmp(oldest.name, "keep-me") == 0 &&
              oldest.painted_pixels.size() == 1, "a full list preserves the oldest save");
}

void walk_school_doors(DemoApp* app) {
    // A mapped center with floor support can still be inaccessible if the
    // approach intersects a planter or a wall was cut only on the visible side.
    for (int area : {0, 1}) {
        const u32 id = app->school_dimensions[area];
        const auto* room = world_get_dimension(&app->world, id);
        for (const auto& gate : room->portals) {
            const Matrix& basis = gate.source.basis;
            const Vector3 axis = safe_norm({basis.m8, basis.m9, basis.m10});
            Vector3 approach = meters(gate.source.center) + axis * .75f;
            approach.y += .02f - basis.m5;
            check(demo_travel_to(app, id, approach, std::atan2(-axis.x, axis.z), 0), "School approach");
            app->input = {};
            app->input.move = {0, 1};
            step(app, 20);
            app->input = {};
            step(app, 6);
            const auto landing = gate.destination.center;
            check(app->dimension_id == landing.dimension && local(app)->on_ground &&
                      Vector3Distance(meters(feet(app)), meters(landing)) < 3.f,
                  std::string(room->name) + " walk through to the destination floor");
        }
    }
}

void walk_school_loops(DemoApp* app) {
    // Use the authored tile extents, independently of the imported portal
    // transforms. A wrap must preserve the entire step, including overshoot.
    const auto cross = [&](u32 id, Vector3 edge, Vector3 opposite, bool jump = false) {
        const auto direction = safe_norm(edge - opposite);
        const float yaw = std::atan2(direction.x, -direction.z);
        const std::string label = std::string(world_get_dimension(&app->world, id)->name) +
            (jump ? " jump" : " walk") + " at " + std::to_string(edge.x) + ", " + std::to_string(edge.z);
        app->input = {};
        const auto start = edge - direction * (jump ? 3.05f : 1.4f) + Vector3{0, .02f, 0};
        check(demo_travel_to(app, id, start, yaw, -.12f), label + " approach");
        step(app, 10);
        check(local(app)->on_ground, label + " starts on floor");
        app->input.move = {0, 1};
        step(app, 8);  // Reach walking speed before takeoff or crossing.
        app->input.jump_pressed = app->input.jump_held = jump;
        int wraps = 0;
        for (int frame = 0; frame < (jump ? 50 : 14); ++frame) {
            const Vector3 before = meters(feet(app));
            const float vy = local(app)->velocity.y;
            step(app, 1);
            check(app->dimension_id == id, label + " stays in the room");
            const auto* player = local(app);
            const auto after = meters(feet(app));
            const Vector3 velocity{player->velocity.x, 0, player->velocity.z};
            check(Vector3Distance(velocity, direction * player_walk_speed_mps) < .01f &&
                      Vector3Distance(flat_forward_from_yaw(player->yaw), direction) < .001f &&
                      std::abs(player->pitch + .12f) < .001f,
                  label + " preserves momentum and view");
            if (!jump)
                check(player->on_ground && std::abs(after.y) < .01f, label + " continuous ground contact");
            const Vector3 offset = Vector3{after.x - before.x, 0, after.z - before.z} - velocity * (1.f / 60);
            if (Vector3Length(offset) < .002f) continue;
            check(Vector3Distance(offset, opposite - edge) < .002f, label + " translates by full period");
            // A rendered frame can fall on either side of this simulation
            // tick. The interpolated camera must never sweep across the map.
            app->previous_feet = make_world_pos(id,before,16);
            app->fixed_accum = .5f / 60;
            const auto eye = meters(demo_player_view(app,current(app),player).anchor);
            const auto middle = (before+after-offset)*.5f;
            check(std::min(Vector3Distance(eye,middle),Vector3Distance(eye,middle+offset))<.002f,
                  label + " smooth camera interpolation");
            app->previous_feet = {};
            app->fixed_accum = 0;
            ++wraps;
            if (jump) {
                // The old doorway ended at 2.72 m, below the eye at the apex.
                check(!player->on_ground && after.y + player->eye_height > 2.72f &&
                          std::abs(player->velocity.y - (vy + current(app)->physics.gravity.y / 60)) < .01f,
                      label + " clears the old lintel without interrupting the jump");
            }
        }
        check(wraps == 1 && local(app)->on_ground && std::abs(meters(feet(app)).y) < .01f,
              label + " wraps once and lands on the opposite floor");
        app->input = {};
    };
    const auto well = app->school_dimensions[2], white = app->school_dimensions[3];
    for (const auto id : {well, white}) {
        const float x = id == well ? 1.6f : -6.4f;
        const float z = id == well ? -8.f : 4.f;
        const Vector3 west{-10.4f, 0, z}, east{id == well ? 13.6f : 15.2f, 0, z};
        const Vector3 north{x, 0, id == well ? -20.f : -18.4f}, south{x, 0, id == well ? 4.f : 7.2f};
        cross(id, west, east);
        cross(id, east, west);
        cross(id, north, south);
        cross(id, south, north);
        cross(id, north, south, true);
    }
    // Both axes cross at the same instant. A single-axis wrap loses the
    // other edge and walks off the floor on the following tick.
    cross(white, {15.2f, 0, 7.2f}, {-10.4f, 0, -18.4f});
    cross(white, {-10.4f, 0, -18.4f}, {15.2f, 0, 7.2f});
}

void choose_worlds(DemoApp* app) {
    const auto previous = feet(app);
    demo_select_world(app, "hub");
    check(std::strcmp(app->session_name, "legacy") == 0 &&
              std::strcmp(app->profile.sessions[0].world_name, "cave") == 0,
          "selecting a different layout leaves the saved session intact");
    check(demo_prepare_host_session(app), "start linked layout");
    check(std::strcmp(app->session_name, "legacy-hub") == 0 && app->profile.session_count == 2,
          "separate linked session");
    demo_generate_world(app);
    check(current(app)->painted_pixels.empty() && app->dimension_id == app->hub_dimension,
          "new Hub did not import cave paint");
    PaintedPixel pixel{};
    pixel.center = feet(app);
    pixel.color = BLUE;
    dimension_paint_pixel(current(app), pixel);
    demo_record_world_state(app);
    demo_select_world(app, "school-isle");
    check(demo_prepare_host_session(app), "select direct School entry");
    demo_generate_world(app);
    check(app->dimension_id == app->school_dimensions[4] && app->profile.session_count == 3 &&
          app->hub_dimension == invalid_id && app->world.dimensions.count == 5,
          "direct School session loads only School areas");
    for (u32 i=0; i<app->world.dimensions.count; ++i)
        for (const auto& gate : app->world.dimensions.data[i].portals)
            check(gate.destination.center.dimension >= 10, "School only has its own connections");
    walk_school_doors(app);
    walk_school_loops(app);
    check(demo_travel_to(app, app->school_dimensions[2], {.875f, .01f, -.5f}, .1f, .2f), "travel inside School");
    demo_record_world_state(app);
    demo_save_profile(app);
    demo_load_profile(app);
    demo_generate_world(app);
    check(app->dimension_id == app->school_dimensions[2] && std::fabs(feet(app).local.x - .875f) < .001f,
          "standalone resume restores exact position with stable dimension IDs");
    demo_select_world(app, "Structure-X");
    check(demo_prepare_host_session(app), "start direct Structure-X session");
    demo_generate_world(app);
    check(app->dimension_id == 4 && app->world.dimensions.count == 6 && app->hub_dimension == invalid_id &&
          current(app)->portals.empty(), "direct Structure-X has its original closed starting corridor");
    std::snprintf(app->session_name, sizeof(app->session_name), "legacy-hub");
    std::snprintf(app->world_name, sizeof(app->world_name), "hub");
    demo_generate_world(app);
    check(world_get_dimension(&app->world,app->hub_dimension)->painted_pixels.size() == 1,
          "Hub session and paint survive direct sessions");
    std::snprintf(app->session_name, sizeof(app->session_name), "legacy");
    std::snprintf(app->world_name, sizeof(app->world_name), "cave");
    demo_generate_world(app);
    check(feet(app).dimension == previous.dimension &&
              Vector3Length(world_delta_meters(previous, feet(app), 16)) < .001f &&
              current(app)->painted_pixels.size() == 1,
          "original legacy cave remains independently resumable");
}

} // namespace

int run_linked_world_tests() {
    const auto original = std::filesystem::current_path();
    const auto isolated = std::filesystem::temp_directory_path() /
                          ("ol-linked-world-tests-" +
                           std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(isolated);
    std::filesystem::current_path(isolated);
    int result = 0;
    try {
        auto app = std::make_unique<DemoApp>();
        std::snprintf(app->world_name, sizeof(app->world_name), "hub");
        app->in_game = true;
        demo_generate_world(app.get());
        check(app->linked_worlds && current(app.get())->portals.size() == 9, "nine hub gates");
        const auto portals = current(app.get())->portals;
        display_motion(app.get());
        portal_paint(app.get(),portals.front());
        for (const auto& gate : portals) {
            try {
                for (Vector3 axis : {Vector3{1,0,0}, Vector3{0,1,0}, Vector3{0,0,1}}) {
                    check(std::fabs(Vector3Length(portal_map_vector(gate, axis)) - 1.f) < .001f,
                          "Hub gateways preserve camera and player scale");
                }
                walk_gate(app.get(), gate);
            } catch (const std::exception& e) {
                std::fprintf(stderr, "FAIL %s\n", e.what());
                result = 1;
            }
        }
        portal_button(app.get());
        portcube_routes(app.get());
        roundtrip(app.get());
        remote_restore(app.get());
        shared_progress(app.get());
        hills_paint_layout(app.get());
        legacy(app.get());
        choose_worlds(app.get());
        full_profile(app.get());
        if (!result)
            std::puts("All linked world traversal and session checks passed");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        result = 1;
    }
    std::filesystem::current_path(original);
    std::filesystem::remove_all(isolated);
    return result;
}
