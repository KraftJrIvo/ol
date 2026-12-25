#pragma once

#include "demo/menu.h"
#include "demo/editor.h"
#include "demo/structure_x.h"
#include <string>
#include "engine/net.h"
#include "engine/player_controller.h"
#include "engine/render.h"
#include "engine/world.h"

#include <array>
#include <vector>

namespace ol {

struct PlayerInput {
    Vector2 move = {0.0f, 0.0f};
    bool jump_pressed = false;
    bool jump_held = false;
    bool sprint = false;
    bool crouch = false;
};

struct DemoFrameInput {
    bool mouse_left_pressed = false;
    bool mouse_left_down = false;
    bool mouse_left_released = false;
    bool mouse_right_down = false;
    bool tab_pressed = false;
    bool backspace_pressed = false;
    bool escape_pressed = false;
    bool enter_pressed = false;
    bool plus_pressed = false;
    bool minus_pressed = false;
    bool f3_pressed = false;
    bool f5_pressed = false;
    bool p_pressed = false;
    bool f11_pressed = false;
    bool r_pressed = false;
    bool c_pressed = false;
    bool o_pressed = false;
    bool space_pressed = false;
};

// Edges wait for the next simulation step. Held state still comes from the
// current frame, and mouse look is applied at display rate.
struct StepActions {
    bool use = false, primary = false, grab = false, inventory = false;
    bool up = false, down = false, enter = false, cancel = false;
    float wheel = 0;
    bool wheel_shift = false;
};

struct SavedPlayerState {
    u32 dimension_id = 0;
    bool valid = false;
    u64 peer_id = 0;
    char name[32]{};
    Color color = WHITE;
    ChunkCoord chunk{};
    Vector3 local = {0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float body_radius = player_radius_m;
    float current_height = player_stand_height_m;
};

struct SavedPaintPixel {
    u32 dimension_id = 0;
    ChunkCoord chunk{};
    Vector3 local{};
    Vector3 normal = {0.0f, 1.0f, 0.0f};
    Vector3 tangent = {1.0f, 0.0f, 0.0f};
    Color color = WHITE;
    Vector2 quad_offset{};
    Vector2 quad_half_size{};
    u32 mesh_id = invalid_id;
    u32 sprite_id = invalid_id;
    i32 sprite_pixel_x = 0;
    i32 sprite_pixel_y = 0;
};

struct SavedSessionState {
    bool valid = false;
    char name[32]{};
    char world_name[32] = "playground";
    u32 player_count = 0;
    std::array<SavedPlayerState, max_players> players{};
    std::vector<SavedPaintPixel> painted_pixels{};
    // Runtime-only source revision for the in-memory paint snapshot. It is intentionally
    // not serialized: a freshly loaded/generated dimension is captured once, then only
    // captured again when its paint data actually changes.
    std::array<u64, max_dimensions> captured_paint_revisions{};
    u64 captured_paint_revision = 0;
    std::string structure_progress;
    std::string edits;
    u32 saved_revisions=0;
    bool shared_build=true;
};

struct DemoProfile {
    char player_name[32] = "player";
    char session_name[32] = "session";
    char world_name[32] = "playground";
    Color player_color = {90, 180, 255, 255};
    int fov = 90;
    int scale_power = 0;
    int render_radius_chunks = 0;
    RadianceCascadeSettings lighting{};
    bool fullscreen = false;
    bool show_fps = false;
    bool head_bob = true;
    bool fast_lighting = true;
    u32 session_count = 0;
    std::array<SavedSessionState, max_saved_sessions> sessions{};
};

constexpr u32 max_streamed_chunk_meshes = 48;
constexpr u32 max_streamed_chunk_boxes = 32;

struct StreamedWorldChunk {
    bool valid = false;
    bool colliders_loaded = false;
    ChunkCoord coord{};
    u32 mesh_count = 0;
    std::array<u32, max_streamed_chunk_meshes> meshes{};
    u32 box_count = 0;
    std::array<u32, max_streamed_chunk_boxes> boxes{};
};

struct LandscapeChunkLoad {
    ChunkCoord coord{};
    i32 distance_sq = 0;
    bool collidable = false;
    u32 existing_slot = invalid_id;
};

struct LandscapeChunkUnload {
    u32 slot = invalid_id;
    bool colliders_only = false;
};

struct DemoApp {
    EditorState editor{};
    StructureXState structure_x{};
    u64 captured_structure_revision = 0;
    std::array<u64,max_players> peer_structure_revision{};
    double next_structure_publish = 0;
    std::array<u32, 6> structure_dimensions{};
    std::vector<u32> school_dimensions;
    bool linked_worlds = false;
    bool explicit_world_start = false;
    u32 hub_dimension = invalid_id;
    u32 hills_dimension = invalid_id;
    u32 cave_dimension = invalid_id;
    int world_scroll = 0;
    std::array<u32, max_players> remote_dimension_ids{};
    World world{};
    RenderState renderer{};
    Texture2D menu_backdrop{};
    NetSession net{};
    u32 dimension_id = invalid_id;
    u32 local_player_id = invalid_id;
    PlayerInput input{};
    float fixed_accum = 0.0f;
    bool in_game = false;
    bool mouse_captured = false;
    bool paused = false;
    bool blocking_screen_cursor_released = false;
    bool joining_screen_active = false;
    bool joining_restore_applied = false;
    bool joining_paint_history_complete = false;
    double joining_started = 0.0;
    u32 active_menu_field = menu_input_player;
    u32 dragged_menu_control = menu_control_none;
    u32 dragged_pause_control = pause_control_none;
    bool sessions_open = false;
    int session_scroll = 0;
    int deleting_session_index = -1;
    double delete_hold_started = 0.0;
    bool delete_hold_active = false;
    bool worlds_open = false;
    char player_name[32] = "player";
    char session_name[32] = "session";
    char world_name[32] = "playground";
    Color player_color = {90, 180, 255, 255};
    bool color_picker_open = false;
    bool profile_dirty = false;
    double last_profile_save_time = 0.0;
    void* profile_save_worker = nullptr;
    u64 debug_profile_paint_snapshots = 0;
    u64 debug_profile_autosaves_queued = 0;
    u64 debug_profile_sync_saves = 0;
    DemoProfile profile{};
    std::array<u64, max_players> remote_peer_ids{};
    std::array<u32, max_players> remote_player_ids{};
    std::array<u64, max_players> restore_sent_peer_ids{};
    std::array<u64, max_players> paint_sync_sent_peer_ids{};
    bool last_drag_pixel_valid = false;
    WorldPos last_drag_pixel_center{};
    Vector3 last_drag_pixel_normal{};
    u32 last_drag_sprite_id = invalid_id;
    u32 last_drag_mesh_id = invalid_id;
    i32 last_drag_sprite_x = 0;
    i32 last_drag_sprite_y = 0;
    StepActions actions{};
    WorldPos previous_feet{};
    float previous_eye_height = 0;
    bool paused_scene_ready = false;
    DemoFrameInput frame_input{};
    std::array<bool, 512> previous_key_down{};
    bool previous_mouse_left_down = false;
    bool suppress_primary_until_release = false;
    bool landscape_streaming = false;
    u32 landscape_cube_geom = invalid_id;
    u32 landscape_window_geom = invalid_id;
    bool landscape_stream_center_valid = false;
    ChunkCoord landscape_stream_center{};
    i32 landscape_stream_radius = 0;
    bool landscape_bulk_resize = false;
    std::vector<StreamedWorldChunk> streamed_chunks{};
    std::vector<u32> free_streamed_slots{};
    std::vector<LandscapeChunkLoad> pending_chunk_loads{};
    std::vector<LandscapeChunkUnload> pending_chunk_unloads{};
    u32 debug_landscape_chunks_loaded = 0;
    u32 debug_landscape_chunks_unloaded = 0;
    std::array<u32, 3> cave_emissive_mesh_ids = {invalid_id, invalid_id, invalid_id};
    std::array<Vector3, 3> cave_emissive_base_positions{};
    float cave_animation_time = 0.0f;
};

bool demo_travel_to(DemoApp* app, u32 dimension_id, Vector3 feet, float yaw, float pitch);
WorldPos demo_spawn(const DemoApp* app,u32 dimension_id,float chunk_size);
bool demo_respawn_player(DemoApp* app);
float demo_camera_eye_height(const DemoApp* app, const PlayerEntity* player);
CameraView demo_player_view(const DemoApp* app, const Dimension* dim, const PlayerEntity* player);
void demo_fixed_step(DemoApp* app, float dt);
void demo_record_world_state(DemoApp* app);
void demo_load_profile(DemoApp* app);
void demo_save_profile(DemoApp* app);
bool demo_update_network_state(DemoApp* app);
bool demo_request_structure_action(DemoApp* app, int level, const std::string& action);
void demo_init(DemoApp* app);
void demo_shutdown(DemoApp* app);
void demo_select_world(DemoApp* app, const char* world_name);
bool demo_prepare_host_session(DemoApp* app);
void demo_generate_world(DemoApp* app);
void demo_update_landscape_streaming(DemoApp* app, Dimension* dim, const PlayerEntity* player);
void demo_draw_menu(DemoApp* app);
struct InteractionRay {
    WorldPos origin{};
    Vector3 direction{}, point{}, mesh_origin{};
    Vector3 normal{0, 1, 0};
    float distance = 0;
    float source_distance = 0;
    float first_segment_distance = 0;
    int crossings = 0;
    bool hit = false;
    u32 mesh_id = invalid_id, sprite_id = invalid_id;
    i32 sprite_pixel_x = 0, sprite_pixel_y = 0;
};
using InteractionMeshFilter = bool (*)(const MeshInstance&, void*);
InteractionRay demo_interaction_ray(DemoApp* app, WorldPos origin, Vector3 direction, float reach,
                                    const PlayerEntity* observer = nullptr,
                                    InteractionMeshFilter include = nullptr, void* filter_data = nullptr);
bool demo_paint_at_view(DemoApp* app, const CameraView& view, Color color);
bool demo_erase_at_view(DemoApp* app, const CameraView& view);
bool demo_update_and_draw(DemoApp* app);
int demo_run_steam_host_smoke(double timeout_s, double hold_s);
int demo_run_steam_join_smoke(const char* lobby_id, double timeout_s);

} // namespace ol
