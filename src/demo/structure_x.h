#pragma once

#include "engine/math.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace ol {
struct DemoApp;
struct InteractionRay;
struct MeshGeometry;
struct Portal;
struct Dimension;
struct RenderState;

struct SceneClip;
struct RoomOutput;
struct ScenePoseTrack;
struct StructureMeshRef {
    const SceneClip* clip = nullptr;
    const ScenePoseTrack* track = nullptr;
    Matrix track_frame=MatrixIdentity(), inverse_track_frame=MatrixIdentity();
    int prop_id = -1;
    bool device_part = false;
    bool ray_only = false;
    const RoomOutput* output = nullptr;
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
    std::vector<u32> lights;
    u32 cube_portal = invalid_id;
    u32 forming_portal=invalid_id, forming_geometry=invalid_id;
    u32 cube_collider = invalid_id;
    float animation_start=0;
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
    float grip_distance = 1.25f;
    u32 mass = invalid_id;
    int mass_level = -1;
};
struct StructureXState {
    u64 revision = 1;
    std::array<StructureRoom, 6 + max_dimensions> rooms{};
    std::array<StructureItem, 6> items{};
    int cube_level = 0;
    Vector3 cube_position{};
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
    bool warp_entered=false;
    int warp_to = -1;
    int warp_from = -1;
    Vector3 warp_position{};
    float warp_time = 0;
    int previous_level = -1;
    int pending_reload = -1;
    enum class Pointer { crosshair, hand, grab, point, press } pointer = Pointer::crosshair;
    float press_time = 0;
    float cube_error_time = 0;
    std::array<std::vector<int>, 8> puzzle_cells{};
    std::array<std::vector<std::vector<int>>, 8> puzzle_history{};
    std::array<std::vector<u32>, 8> puzzle_symbol_meshes{};
    std::array<u32, 3> puzzle_geometry{};
    std::array<std::vector<u32>, 8> puzzle_controls{}, puzzle_panels{}, puzzle_panel_sprites{}, puzzle_symbol_sprites{};
    std::array<bool, 8> panel_open{}, second_toggle{};
    std::vector<u32> puzzle_highlight;
    int highlight_board = -1, highlight_cell = -1, highlight_rule = -1;
    u64 highlight_revision = 0;
    std::array<std::vector<int>, 8> drawn_puzzle_cells{};
    int hovered_puzzle = -1;
    int puzzle_cursor = 0;
    int puzzle_rule = 0;
    std::array<std::vector<std::vector<int>>, 8> puzzle_future{};
    bool use_was_down = false;
    bool inventory_was_down = false;
    bool undo_was_down = false;
    bool primary_was_down = false;
    bool initialized = false;
    float elapsed = 0;
    float step_time = 0;
    u32 step_index = 0;
    bool step_grounded = false;
    bool dead = false;
    Vector3 previous_feet{};
};

const char *structure_x_level_name(int index);
int structure_x_scene_index(std::string_view tag);
std::string_view structure_x_resource_bytes(const char* name);
Matrix structure_x_authored_transform(int level, const char *path);
Vector3 structure_x_spawn(int index);
const char* structure_x_step_bank(int level, Vector3 feet);
void register_structure_x_textures(RenderState *renderer);
void structure_x_build(DemoApp *app, Dimension *dim, int level);
void structure_x_build_template(Dimension* dim, u32 id, int level);
void structure_x_build_lights(DemoApp *app, Dimension *dim, int level);
int structure_x_item_location(const DemoApp* app, u32 dimension_id);
void structure_x_move_held(DemoApp* app, Dimension* dim, int level, Ray ray, bool release, bool throwing);
void structure_x_tick_items(DemoApp* app, float dt);
void structure_x_mass_crossed(const Portal& gate, u32 old_id, u32 new_id, void* context);
bool structure_x_reload_room(DemoApp *app, int level);
void structure_x_update(DemoApp *app, Dimension *dim, float dt);
void structure_x_draw_hud(DemoApp *app);
void structure_x_prepare_audio();
void structure_x_stop_audio();
void structure_x_shutdown_audio();
void structure_x_release_peer(DemoApp *app, u64 peer);
void structure_x_service_remote(DemoApp *app, float dt);
void structure_x_peer_arrived(DemoApp *app, int from, int to, Vector3 feet);
bool structure_x_handle_item(DemoApp *app, int level, const std::string &action, u64 peer, WorldPos eye,
                             Vector3 forward, const InteractionRay* selection = nullptr);
bool structure_x_activate(DemoApp *app, int level, const std::string &path);
bool structure_x_uses_pointer(const DemoApp *app);
bool structure_x_modal(const DemoApp *app);
std::string structure_x_save_shared(const StructureXState &state);
bool structure_x_load_shared(DemoApp *app, const std::string &data);
std::string structure_x_save(const StructureXState &state);
bool structure_x_load(StructureXState *state, const std::string &data);
} // namespace ol
