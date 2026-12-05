#include "demo/demo.h"
#include "demo/structure_x_puzzles.h"
#include <algorithm>
#include <cstdio>
#include <memory>

bool run_structure_puzzle_tests() {
    auto state = std::make_unique<ol::StructureXState>();
    ol::structure_x_puzzles_init(state.get());
    bool ok = true;
    const auto check = [&](bool test, const char* message) {
        if (!test) {
            std::fprintf(stderr, "Puzzle test failed: %s\n", message);
            ok = false;
        }
    };
    const auto apply = [&](int board, int cell, int rule) {
        const auto moves = ol::structure_x_puzzle_moves(*state, board, cell);
        const auto it =
            std::find_if(moves.begin(), moves.end(), [=](const auto& move) { return move.rule == rule; });
        return it != moves.end() &&
               ol::structure_x_puzzle_apply(state.get(), board, cell, static_cast<int>(it - moves.begin()));
    };
    const auto initial = state->puzzle_cells;
    check(initial[0].size() == 16 && initial[1].size() == 128 && initial[4].size() == 20,
          "authored board sizes");
    check(apply(0, 5, 2) && state->puzzle_cells[0][5] == 10000, "green cube rewrites into a red ball");
    check(ol::structure_x_puzzle_undo(state.get(), 0, false) && state->puzzle_cells[0] == initial[0],
          "undo restores whole board");
    check(ol::structure_x_puzzle_undo(state.get(), 0, true) && state->puzzle_cells[0][5] == 10000,
          "redo restores rewrite");
    check(apply(4, 4, 0) && state->puzzle_cells[4][6] == 15, "expand word Three to One + Two");
    check(apply(4, 1, 2) && state->puzzle_cells[4][0] == 15 && state->puzzle_cells[4][2] == 13,
          "swap two captured operands");
    check(apply(5, 12, 0) && state->puzzle_cells[5][13] == 10000 && state->puzzle_cells[5][14] == 30002,
          "growth pushes adjacent blue cube");
    check(apply(6, 12, 4), "three-by-three expansion pushes the surrounding eight pieces");
    check(std::count(state->puzzle_cells[6].begin(), state->puzzle_cells[6].end(), 10000) == 9,
          "expansion retained all nine balls");
    check(std::count(state->puzzle_cells[6].begin(), state->puzzle_cells[6].end(), 30002) == 8,
          "expansion retained all displaced blocks");
    auto before = state->puzzle_cells[6];
    check(!ol::structure_x_puzzle_apply(state.get(), 6, 120, 3) && before == state->puzzle_cells[6],
          "invalid action leaves puzzle intact");
    if (ok)
        std::puts("Structure-X symbol rewrite, footprint, push, text capture, undo and redo tests passed");
    return ok;
}

bool run_portcube_control_test() {
    using namespace ol;
    auto app = std::make_unique<DemoApp>();
    std::snprintf(app->world_name, sizeof(app->world_name), "Structure-X");
    demo_generate_world(app.get());
    const u32 from = app->structure_dimensions[0], destination = app->structure_dimensions[1];
    auto* dim = world_get_dimension(&app->world, from);
    const Vector3 cube = app->structure_x.cube_position;
    // Stand on the numbered face and operate the same crosshair ray and button
    // input as the game. No interaction path is injected into the action handler.
    if (!demo_travel_to(app.get(), from, {cube.x, 0, cube.z + 1.28f}, 0, 0))
        return false;
    auto* player = arena_get(&dim->players, app->local_player_id);
    const auto tick = [&] { demo_fixed_step(app.get(), 1.f / 60.f); };
    for (int i = 0; i < 24; ++i)
        tick();
    auto click = [&](const char* mesh_name) {
        const auto& refs = app->structure_x.rooms[0].meshes;
        const auto it =
            std::find_if(refs.begin(), refs.end(), [&](const auto& ref) { return ref.path == mesh_name; });
        if (it == refs.end())
            return false;
        const auto* m = arena_get(&dim->meshes, it->mesh);
        if (!m || !m->visible)
            return false;
        const auto feet = player_feet_pos(dim, player);
        const auto eye =
            worldpos_offset(feet, {0, player->eye_height + player->camera_y_offset, 0}, dim->chunk_size_m);
        const auto direction = safe_norm(world_delta_meters(m->origin, eye, dim->chunk_size_m));
        player->yaw = std::atan2(direction.x, -direction.z);
        player->pitch = std::asin(direction.y);
        app->frame_input.mouse_left_down = false;
        tick();
        app->frame_input.mouse_left_down = true;
        tick();
        std::printf("PortCube aim %s: %s, digits %03d\n", mesh_name, app->structure_x.prompt.c_str(),
                    app->structure_x.cube_code);
        return true;
    };
    const int digit_values[] = {100, 10, 1};
    for (int i = 0; i < 3; ++i) {
        const std::string segment = "port_cube/cube/seg" + std::to_string(i);
        if (!click((segment + "/btn_arrow2/button").c_str()) || app->structure_x.cube_code != digit_values[i])
            return false;
        if (!click((segment + "/btn_arrow/button").c_str()) || app->structure_x.cube_code != 0)
            return false;
    }
    if (!click("port_cube/cube/seg2/btn_arrow2/button") || !click("port_cube/cube/button/button") ||
        app->structure_x.warp_to != 1)
        return false;
    app->frame_input.mouse_left_down = false;
    for (int i = 0; i < 84; ++i)
        tick();
    player->yaw = 0;
    player->pitch = 0;
    app->input.move = {0, 1};
    for (int i = 0; i < 100 && app->dimension_id == from; ++i)
        tick();
    if (app->dimension_id != destination || app->structure_x.cube_level != 1)
        return false;
    std::puts("First-person PortCube arrows, top button and live 000 to 001 walk passed");
    return true;
}
