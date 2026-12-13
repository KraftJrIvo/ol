#include "demo/demo.h"
#include "demo/structure_x_puzzles.h"
#include "engine/scene_boards.h"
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
    const auto bytes = ol::structure_x_resource_bytes("boards.olboards");
    ol::SymbolBoardSet asset;
    check(ol::read_symbol_boards(bytes, asset) && asset.scene == "fs0" && asset.boards.size() == 8,
          "asset binds the authored room to its eight save slots");
    if (asset.boards.empty()) return false;
    check(asset.boards[0].placements.size() == 3 && asset.boards[0].labels.size() == 18 &&
              asset.boards[0].rules.size() == 3 && asset.boards[0].rules.front().panels.size() == 3,
          "source piece positions, symbol names and rule panel transforms survive import");
    check(!ol::read_symbol_boards(bytes.substr(0, bytes.size()/2), asset) &&
              !ol::read_symbol_boards("OLBOARDS 2 fs0 1000000",asset) && asset.boards.size() == 8,
          "truncated and oversized catalogues preserve the last valid data");
    ol::SymbolBoard sample;
    sample.width = 5;
    sample.height = 1;
    sample.footprints = {{81, {3, 1}}};
    ol::BoardRule expand;
    expand.cw = expand.ch = expand.rh = 1;
    expand.rw = 2;
    expand.check = {7};
    expand.result = {7, 9};
    sample.rules.push_back(expand);
    std::vector<int> cells{7, 81, -1, -1, -1};
    check(ol::symbol_board_owner(sample, cells, 3, 0) == 1 &&
              ol::symbol_board_matches(sample, cells, 0, 0, 0),
          "an authored three-cell piece owns its trailing cell");
    check(ol::symbol_board_rewrite(sample, cells, 0, 0, 0, cells) &&
              cells == std::vector<int>({7, 9, 81, -1, -1}),
          "a rule pushes the full piece and can safely replace the input board");
    cells = {7, 81, -1, -1, 5};
    const auto blocked = cells;
    check(ol::symbol_board_matches(sample, cells, 0, 0, 0) &&
              !ol::symbol_board_rewrite(sample, cells, 0, 0, 0, cells) && cells == blocked &&
              ol::symbol_board_moves(sample, cells, 0).empty(),
          "a matching rule blocked midway through a push changes no cells");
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
    auto app = std::make_unique<ol::DemoApp>();
    std::snprintf(app->world_name, sizeof(app->world_name), "Structure-X");
    ol::demo_generate_world(app.get());
    auto& board_state = app->structure_x;
    const auto id = app->structure_dimensions[5];
    auto* dim = ol::world_get_dimension(&app->world, id);
    check(ol::demo_travel_to(app.get(), id, {-3.06f, 0, 3.95f}, PI, 0), "walk to authored symbol wall");
    auto* player = ol::arena_get(&dim->players, app->local_player_id);
    auto point = [&](ol::WorldPos pos) {
        auto eye =
            ol::worldpos_offset(ol::player_feet_pos(dim, player),
                                {0, ol::demo_camera_eye_height(app.get(), player), 0}, dim->chunk_size_m);
        const auto dir = ol::safe_norm(ol::world_delta_meters(pos, eye, dim->chunk_size_m));
        player->yaw = std::atan2(dir.x, -dir.z);
        player->pitch = std::asin(dir.y);
        app->frame_input.mouse_left_down = false;
        ol::demo_fixed_step(app.get(), 1.f / 60);
        return ol::structure_x_uses_pointer(app.get()) && !ol::structure_x_modal(app.get());
    };
    auto click = [&] {
        app->frame_input.mouse_left_down = true;
        ol::demo_fixed_step(app.get(), 1.f / 60);
        app->frame_input.mouse_left_down = false;
        ol::demo_fixed_step(app.get(), 1.f / 60);
    };
    auto* cube = ol::arena_get(&dim->meshes, board_state.puzzle_symbol_meshes[0][5]);
    check(cube && point(cube->origin) && board_state.hovered_puzzle == 0 && board_state.puzzle_cursor == 5,
          "native ray selects the physical green cube in the world");
    auto prior = board_state.puzzle_cells[0];
    click();
    check(board_state.puzzle_cells[0] != prior && !ol::structure_x_modal(app.get()),
          "click rewrites the physical board while walking");
    auto control = ol::arena_get(&dim->sprites, board_state.puzzle_controls[0][0]);
    check(control && point(control->origin), "point at authored rules control");
    click();
    check(board_state.panel_open[0] && !board_state.puzzle_panels[0].empty(),
          "plus opens rule geometry beside the board");
    click();
    check(!board_state.panel_open[0] && board_state.puzzle_panels[0].empty(),
          "minus removes the world-space rules");
    if (ok)
        std::puts("Structure-X symbol rewrite, footprint, push, text capture, undo "
                  "and redo tests passed");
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
        std::printf("PortCube aim %s, digits %03d\n", mesh_name, app->structure_x.cube_code);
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
    // Compare the actual room meshes and gate against the pinned Godot player's
    // transform tracks and its rigid-body launch on every fixed physics frame.
    static constexpr float source[][26] = {
#include "structure_x_clip_reference.inl"
    };
    for (int frame = 0; frame < int(std::size(source)); ++frame) {
        if (frame)
            tick();
        const auto& state = app->structure_x;
        const auto& ref = source[frame];
        const int level = state.cube_level;
        const auto dim_id = app->structure_dimensions[level];
        auto* live = world_get_dimension(&app->world, dim_id);
        const auto& room = state.rooms[level];
        if(level!=int(ref[4])) {
            std::fprintf(stderr,"Clip frame %d, expected room %d, got %d\n",frame,int(ref[4]),level);
            return false;
        }
        int checked = 0, segments_checked = 0;
        for (const auto& part : room.meshes) {
            constexpr std::string_view display="port_cube/cube/seg";
            if (part.path.starts_with(display) && part.path.size()==display.size()+3 &&
                part.path[display.size()]>='0' && part.path[display.size()]<='2' &&
                part.path.back()>='a' && part.path.back()<='g') {
                const float brightness=ref[5+(part.path[display.size()]-'0')*7+(part.path.back()-'a')];
                const auto* mesh=arena_get(&live->meshes,part.mesh);
                if (!mesh || mesh->visible!=(brightness>.002f) ||
                    std::abs(int(mesh->color.r)-std::lround(255*brightness))>1) {
                    std::fprintf(stderr,"Clip frame %d, incorrect segment intensity for %s\n",frame,part.path.c_str());
                    return false;
                }
                ++segments_checked;
            }
            const bool root = part.path == "port_cube/cube", leg = part.path == "port_cube/cube/leg",
                       spring = part.path == "port_cube/cube/spring";
            if (!root && !leg && !spring)
                continue;
            const auto* mesh = arena_get(&live->meshes, part.mesh);
            if (!mesh || !mesh->visible)
                return false;
            const float ratio = spring ? ref[3] / .025f : 1.f;
            float y = part.authored_center.y + ref[0];
            if (leg)
                y += (ref[1] + .475f) * .5f;
            if (spring)
                y += (ref[2] + .3f) * .5f + (part.authored_center.y - .10f) * (ratio - 1.f);
            WorldPos zero{};
            zero.dimension = dim_id;
            const float actual = world_delta_meters(mesh->origin, zero, live->chunk_size_m).y;
            if (std::abs(y - actual) > .001f || std::abs(mesh->se3.m5 - ratio) > .001f) {
                std::fprintf(stderr, "Clip frame %d, %s expected y %.5f and scale %.4f, got %.5f/%.4f\n",
                             frame, part.path.c_str(), y, ratio, actual, mesh->se3.m5);
                return false;
            }
            ++checked;
        }
        if (checked < 3 || segments_checked != 21)
            return false;
        const u32 gate = state.rooms[0].cube_portal;
        const bool open = gate < dim->portals.size() && dim->portals[gate].enabled;
        if (open != (frame >= 36))
            return false;
        if (open) {
            const float aperture = portal_iris_openness(dim->portals[gate], 5.f);
            if ((frame == 36 && aperture > .001f) ||
                (frame == 45 && std::abs(aperture - .5f) > .001f) ||
                (frame >= 54 && frame <= 89 && aperture < .999f) ||
                (frame >= 107 && aperture > .001f))
                return false;
        }
        const bool forming = arena_has(&dim->meshes, state.rooms[0].forming_portal);
        if (forming != (frame >= 18 && frame < 36))
            return false;
    }
    player->yaw = 0;
    player->pitch = 0;
    app->input.move = {0, 1};
    for (int i = 0; i < 100 && app->dimension_id == from; ++i)
        tick();
    if (app->dimension_id != destination || app->structure_x.cube_level != 1)
        return false;
    std::puts("First-person PortCube arrows, 91 Godot pose samples, portal "
              "opening, and live 000 to 001 walk passed");
    return true;
}
