#pragma once

#include "engine/math.h"

#include <array>
#include <string>
#include <vector>

namespace ol {
struct DemoApp;
struct MeshGeometry;
struct Portal;
struct Dimension;
struct RenderState;

struct StructureMeshRef {
    const MeshGeometry *authored_geometry = nullptr;
    u32 mesh = invalid_id;
    u32 geometry = invalid_id;
    u32 texture = invalid_id;
    std::string path;
    Vector3 authored_center{};
    Color tint = WHITE;
    float bounds_radius = 0;
};
struct StructureRoom {
    std::vector<StructureMeshRef> meshes;
    std::array<u32, 6> portals{invalid_id, invalid_id, invalid_id, invalid_id, invalid_id, invalid_id};
    u32 light = invalid_id;
    u32 cube_portal = invalid_id;
    u32 cube_collider = invalid_id;
};
struct StructureItem {
    Quaternion rotation = QuaternionIdentity();
    Vector3 angular_velocity{};
    int level = -1;
    Vector3 position{};
    Vector3 velocity{};
    bool stored = false;
    u64 owner = 0;
    bool grabbed = false;
    u64 grabber = 0;
    u32 mass = invalid_id;
    int mass_level = -1;
};
struct StructureXState {
    u64 revision = 1;
    std::array<StructureRoom, 6> rooms{};
    std::array<StructureItem, 6> items{};
    int cube_level = 0;
    Vector3 cube_position = {0, 0.25f, 33};
    int cube_code = 0;
    int display_code = 0;
    int sky = 1;
    bool tunnel_open = false;
    bool portal_created = false;
    bool portal_open = false;
    bool displays_enabled = true;
    bool inventory = false;
    int inventory_selection = 0;
    int inventory_drag = -1;
    std::array<Vector2, 6> inventory_slots{
        {{-.55f, -.45f}, {0.f, -.45f}, {.55f, -.45f}, {-.55f, .35f}, {0.f, .35f}, {.55f, .35f}}};
    int last_clicked = -1;
    float last_click_time = 0;
    bool grab_was_down = false;
    int held = -1;
    float grab_distance = 1.25f;
    int warp_to = -1;
    int warp_from = -1;
    Vector3 warp_position{};
    float warp_time = 0;
    int previous_level = -1;
    int pending_reload = -1;
    std::string prompt;
    float feedback_time = 0;
    std::string feedback;
    int active_puzzle = -1;
    std::array<std::vector<int>, 8> puzzle_cells{};
    std::array<std::vector<std::vector<int>>, 8> puzzle_history{};
    std::array<std::vector<u32>, 8> puzzle_symbol_meshes{};
    std::array<u32, 3> puzzle_geometry{};
    std::array<std::vector<int>, 8> drawn_puzzle_cells{};
    int hovered_puzzle = -1;
    u64 puzzle_input_frame = ~u64(0);
    int puzzle_cursor = 0;
    int puzzle_rule = 0;
    std::array<std::vector<std::vector<int>>, 8> puzzle_future{};
    bool use_was_down = false;
    bool inventory_was_down = false;
    bool undo_was_down = false;
    bool primary_was_down = false;
    bool initialized = false;
    float elapsed = 0;
    float bump_started = 0;
    float step_time = 0;
    u32 step_index = 0;
    bool step_grounded = false;
    bool dead = false;
    Vector3 previous_feet{};
};

const char *structure_x_level_name(int index);
Matrix structure_x_authored_transform(int level, const char *path);
Vector3 structure_x_spawn(int index);
void register_structure_x_textures(RenderState *renderer);
void structure_x_build(DemoApp *app, Dimension *dim, int level);
void structure_x_build_lights(DemoApp *app, Dimension *dim, int level);
void structure_x_cross_held(DemoApp *app, const Portal &gate);
bool structure_x_reload_room(DemoApp *app, int level);
void structure_x_update(DemoApp *app, Dimension *dim, float dt);
void structure_x_draw_hud(DemoApp *app);
void structure_x_stop_audio();
void structure_x_shutdown_audio();
bool structure_x_validate_action(DemoApp *app, int level, const std::string &path, Vector3 eye,
                                 Vector3 forward);
void structure_x_release_peer(DemoApp *app, u64 peer);
void structure_x_service_remote(DemoApp *app, float dt);
void structure_x_peer_arrived(DemoApp *app, int from, int to, Vector3 feet);
bool structure_x_handle_item(DemoApp *app, int level, const std::string &action, u64 peer, Vector3 eye,
                             Vector3 forward);
bool structure_x_activate(DemoApp *app, int level, const std::string &path);
bool structure_x_modal(const DemoApp *app);
std::string structure_x_save_shared(const StructureXState &state);
bool structure_x_load_shared(DemoApp *app, const std::string &data);
std::string structure_x_save(const StructureXState &state);
bool structure_x_load(StructureXState *state, const std::string &data);
} // namespace ol
