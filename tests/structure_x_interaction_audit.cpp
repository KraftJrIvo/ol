#include "demo/demo.h"
#include "demo/structure_x_puzzles.h"
#include "engine/scene_controls.h"
#include "engine/scene_props.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {
using namespace ol;
using Clock = std::chrono::steady_clock;

// Position the player between exhibits, then use normal aim, hover, key/button
// edges and fixed physics. No mutation of puzzle, device or prop state.
struct InteractionAudit {
    std::unique_ptr<DemoApp> app = std::make_unique<DemoApp>();
    StructureXState& s = app->structure_x;
    std::set<std::string> buttons;
    int passed = 0, failed = 0, ticks = 0, presses = 0;
    Clock::time_point start = Clock::now(), last = start;
    Dimension* dim() { return world_get_dimension(&app->world, app->dimension_id); }
    PlayerEntity* player() { return arena_get(&dim()->players, app->local_player_id); }
    Vector3 position(WorldPos p) { return world_delta_meters(p, {}, dim()->chunk_size_m); }

    bool report(const std::string& test, bool ok) {
        const auto now = Clock::now();
        const auto ms = std::chrono::duration<double, std::milli>(now - last).count();
        last = now;
        if (ok)
            ++passed;
        else
            ++failed;
        const Vector3 feet = position(player_feet_pos(dim(), player()));
        std::printf("SX_INTERACTION case=%s result=%s elapsed_ms=%.3f tick=%d feet=%.2f,%.2f,%.2f\n",
                    test.c_str(), ok ? "pass" : "fail", ms, ticks, feet.x, feet.y, feet.z);
        return ok;
    }
    void step(int count = 1) {
        ticks += count;
        while (count-- > 0)
            demo_fixed_step(app.get(), 1.f / 60.f);
    }
    bool stand(int level, Vector3 feet) {
        app->input = {};
        app->frame_input = {};
        if (!demo_travel_to(app.get(), app->structure_dimensions[level], feet, 0, 0))
            return false;
        step(12);
        return app->dimension_id == app->structure_dimensions[level] && player()->on_ground && !s.dead;
    }
    bool aim(Vector3 target) {
        auto* p = player();
        const auto eye =
            position(player_feet_pos(dim(), p)) + Vector3{0, demo_camera_eye_height(app.get(), p), 0};
        const auto dir = safe_norm(target - eye);
        p->yaw = std::atan2(dir.x, -dir.z);
        p->pitch = std::asin(dir.y);
        step();
        return structure_x_uses_pointer(app.get()) && !structure_x_modal(app.get());
    }
    void click() {
        app->actions.primary = true;
        step();
    }
    bool press(const std::string& button) {
        const int level = structure_x_item_location(app.get(), app->dimension_id);
        for (const auto& ref : s.rooms[level].meshes) {
            if (ref.path != button + "/button")
                continue;
            auto* mesh = arena_get(&dim()->meshes, ref.mesh);
            if (!mesh || !mesh->visible || !aim(position(mesh->origin)))
                return false;
            click();
            buttons.insert(button);
            ++presses;
            return s.pointer == StructureXState::Pointer::press;
        }
        return false;
    }
    void digits(const std::string& prefix, const int& value) {
        for (int i = 0, place = 100; i < 3; ++i, place /= 10) {
            for (int delta : {-1, 1}) {
                auto path = prefix + std::to_string(i) + (delta > 0 ? "/btn_arrow2" : "/btn_arrow");
                bool ok = value == 0;
                for (int n = 1; ok && n <= 10; ++n)
                    ok = press(path) && value == (10 + delta * n) % 10 * place;
                report(path + ".cycle10", ok);
            }
        }
    }
    void switches() {
        const std::string sky = "combiner/CSGBox3D/CSGBox5/button";
        bool ok = stand(0, {0, 0, 36.3f});
        for (int n = 0; n < 7 && ok; ++n) {
            const int expected = (s.sky + 1) % 7;
            ok = press(sky) && s.sky == expected;
        }
        report(sky + ".cycle7", ok);
        auto gates = [&](int first, int end, bool enabled) {
            for (int i = first; i < end; ++i) {
                auto index = s.rooms[1].portals[i];
                if (index >= dim()->portals.size() || dim()->portals[index].enabled != enabled)
                    return false;
            }
            return true;
        };
        const std::string cuts = "button_for_space_cut", displays = "button_7seg_test";
        report(cuts, stand(1, {0, 0, -2.f}) && press(cuts) && s.tunnel_open && gates(0, 4, true) &&
                         press(cuts) && !s.tunnel_open && gates(0, 4, false));
        report(displays, stand(1, {2, 0, 3.75f}) && press(displays) && !s.displays_enabled &&
                             press(displays) && s.displays_enabled);
        digits("combiner/7seg", s.display_code);
        const std::string create = "combiner/button_panel/button_create",
                          open = "combiner/button_panel/button_open";
        report(open + ".blocked",
               stand(1, {-3.2f, 0, 6}) && press(open) && !s.portal_open && gates(4, 5, false));
        report(create, press(create) && s.portal_created && !s.portal_open);
        report(open, press(open) && s.portal_open && gates(4, 5, true));
        report(open + ".close", press(open) && !s.portal_open && gates(4, 5, false));
        report(create + ".destroy_open", press(open) && s.portal_open && press(create) && !s.portal_created &&
                                             !s.portal_open && gates(4, 5, false));
    }

    void device() {
        const std::string root = "port_cube/cube/";
        const auto cube = s.cube_position;
        report("cube.reject_current", stand(0, {cube.x, 0, cube.z + 1.28f}) && press(root + "button") &&
                                          s.cube_error_time > 0 && s.warp_to < 0);
        step(40);
        digits(root + "seg", s.cube_code);
        constexpr int codes[] = {0, 1, 2, 3, 10, 900};
        for (int target : {1, 2, 3, 4, 5, 0}) {
            const auto base = s.cube_position;
            const int source = s.cube_level;
            const u32 from = app->structure_dimensions[source];
            bool entered = stand(source, {base.x, 0, base.z + 1.28f});
            for (int i = 0, place = 100; i < 3; ++i, place /= 10)
                for (int k = 0; k < codes[target] / place % 10; ++k)
                    entered &= press(root + "seg" + std::to_string(i) + "/btn_arrow2");
            const auto name =
                "cube.route." + std::to_string(codes[source]) + "->" + std::to_string(codes[target]);
            if (!report(name + ".launch", entered && s.cube_code == codes[target] && press(root + "button") &&
                                              s.warp_to == target && s.warp_from == source))
                break;
            step(110);
            auto* before = dim();
            const u32 gate = s.rooms[source].cube_portal;
            const bool open = gate < before->portals.size() && before->portals[gate].enabled;
            player()->yaw = player()->pitch = 0;
            app->input.move.y = 1.f;
            for (int n = 0; n < 100 && app->dimension_id == from; ++n)
                step();
            app->input = {};
            step(20);
            if (!report(name + ".walk", open && app->dimension_id == app->structure_dimensions[target] &&
                                            s.cube_level == target && s.warp_to < 0 &&
                                            !before->portals[gate].enabled && !s.dead))
                break;
        }
    }
    void props() {
        std::istringstream input{std::string(structure_x_resource_bytes("props.olprops"))};
        const auto assets = read_scene_props(input);
        if (!report("props.catalogue", assets.size() == s.items.size()))
            return;
        for (int i = 0; i < int(assets.size()); ++i) {
            const auto& object = s.items[i];
            const std::string name = "prop." + assets[i].path;
            const Vector3 feet{object.position.x + (object.position.x > 0 ? -1.f : 1.f), 0,
                               object.position.z};
            bool selected = stand(assets[i].scene, feet) && aim(object.position) &&
                            s.pointer == StructureXState::Pointer::hand;
            app->frame_input.mouse_right_down = true;
            step(6);
            report(name + ".grab", selected && s.held == i && object.grabbed && !object.stored);
            app->frame_input.mouse_right_down = false;
            step(40);
            report(name + ".drop", s.held < 0 && !object.grabbed && object.mass != invalid_id);
            selected = aim(object.position) && s.pointer == StructureXState::Pointer::hand;
            app->actions.use = true;
            step();
            report(name + ".store", selected && object.stored && object.mass == invalid_id);
            player()->pitch = 0;
            player()->yaw = object.position.x > 0 ? -PI / 2 : PI / 2;
            app->actions.inventory = true;
            step();
            report(name + ".inventory", s.inventory && s.inventory_selection == i);
            app->actions.enter = true;
            app->frame_input.mouse_right_down = true;
            step(5);
            if (!report(name + ".retrieve",
                        !s.inventory && !object.stored && s.held == i && object.grabbed)) {
                if (s.inventory)
                    app->actions.cancel = true;
                app->frame_input = {};
                step();
                continue;
            }
            const auto origin = object.position;
            click();
            const auto speed = Vector3Length(object.velocity);
            app->frame_input.mouse_right_down = false;
            step(4);
            report(name + ".throw", s.held < 0 && !object.grabbed && speed > 4 &&
                                        Vector3Distance(object.position, origin) > .1f);
        }
    }

    void scroll(float delta, bool history) {
        app->actions.wheel = delta;
        app->actions.wheel_shift = history;
        step();
    }
    void puzzles() {
        SymbolBoardSet asset;
        const int level = structure_x_puzzle_level();
        if (!report("boards.catalogue",
                    read_symbol_boards(structure_x_resource_bytes("boards.olboards"), asset) &&
                        asset.boards.size() == s.puzzle_cells.size() && level >= 0 && stand(level, {})))
            return;
        for (int i = 0; i < int(asset.boards.size()); ++i) {
            const auto& board = asset.boards[i];
            const auto name = "board." + board.name;
            const auto pose = structure_x_authored_transform(level, board.name.c_str());
            const auto approach = [&](WorldPos target) {
                const auto p = position(target);
                auto feet = p + safe_norm({pose.m8, 0, pose.m10}) * 1.1f;
                feet.y = 0;
                return stand(level, feet) && aim(p) && s.hovered_puzzle == i;
            };
            if (!report(name + ".controls", s.puzzle_controls[i].size() == board.buttons.size()))
                continue;
            for (int side = 0; side < int(board.buttons.size()); ++side) {
                const auto& toggle = side ? s.second_toggle[i] : s.panel_open[i];
                for (bool open : {true, false}) {
                    auto* sprite = arena_get(&dim()->sprites, s.puzzle_controls[i][side]);
                    const bool selected = sprite && approach(sprite->origin);
                    if (selected)
                        click();
                    report(name + ".panel" + std::to_string(side) + (open ? ".open" : ".close"),
                           selected && toggle == open && (side || s.puzzle_panels[i].empty() != open));
                }
            }
            const auto original = s.puzzle_cells[i];
            for (int cell = 0; cell < int(original.size()); ++cell) {
                if (original[cell] < 0)
                    continue;
                const auto piece = name + ".cell" + std::to_string(cell);
                const auto* mesh = arena_get(&dim()->meshes, s.puzzle_symbol_meshes[i][cell]);
                const auto* sprite = arena_get(&dim()->sprites, s.puzzle_symbol_sprites[i][cell]);
                const bool selected = (mesh || sprite) && approach(mesh ? mesh->origin : sprite->origin) &&
                                      s.puzzle_cursor == cell;
                if (!report(piece + ".select", selected))
                    continue;
                const auto moves = structure_x_puzzle_moves(s, i, cell);
                if (moves.empty()) {
                    click();
                    report(piece + ".inert", s.puzzle_cells[i] == original && !structure_x_modal(app.get()));
                }
                for (int k = 0; k < int(moves.size()); ++k) {
                    for (int n = 0; n < k; ++n)
                        scroll(-1, false);
                    const auto move = piece + ".move" + std::to_string(k);
                    click();
                    if (!report(move, s.puzzle_cells[i] == moves[k].result && !s.puzzle_history[i].empty() &&
                                          !structure_x_modal(app.get())))
                        break;
                    scroll(-1, true);
                    if (!report(move + ".undo", s.puzzle_cells[i] == original))
                        break;
                    scroll(1, true);
                    if (!report(move + ".redo", s.puzzle_cells[i] == moves[k].result))
                        break;
                    scroll(-1, true);
                    if (!report(move + ".restore", s.puzzle_cells[i] == original))
                        break;
                }
            }
        }
    }
};
} // namespace

int audit_structure_interactions() {
    InteractionAudit audit;
    std::snprintf(audit.app->world_name, sizeof(audit.app->world_name), "Structure-X");
    ol::demo_generate_world(audit.app.get());
    audit.step(120);
    audit.switches();
    audit.device();
    audit.props();
    audit.puzzles();
    std::vector<ol::SceneControl> controls;
    bool complete = ol::read_scene_controls(ol::structure_x_resource_bytes("controls.olrules"), controls);
    for (const auto& c : controls)
        if (!audit.buttons.contains(c.path)) {
            std::printf("SX_INTERACTION missed=%s\n", c.path.c_str());
            complete = false;
        }
    audit.report("buttons.coverage", complete && audit.buttons.size() == controls.size());
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - audit.start).count();
    std::printf("SX_AUDIT passed=%d failed=%d buttons=%zu/%zu presses=%d ticks=%d elapsed_ms=%.3f\n",
                audit.passed, audit.failed, audit.buttons.size(), controls.size(), audit.presses, audit.ticks,
                ms);
    return audit.failed ? 1 : 0;
}
