#pragma once

#include "engine/base.h"
#include "engine/math.h"

#include "raylib.h"

#include <array>
#include <deque>
#include <string>

namespace ol {

enum NetMode : u32 {
    net_offline,
    net_hosting,
    net_client
};

enum NetPacketType : u32 {
    net_packet_input = 1,
    net_packet_snapshot = 2,
    net_packet_join = 3,
    net_packet_welcome = 4,
    net_packet_player_state = 5,
    net_packet_restore_player = 6,
    net_packet_paint_pixel = 7,
    net_packet_structure_action = 8,
    net_packet_structure_state = 9,
    net_packet_paint_batch = 10,
    net_packet_build_request = 11,
    net_packet_build_delta = 12,
    net_packet_build_reject = 13
};

struct NetPlayerState {
    u64 peer_id = 0;
    u32 player_id = invalid_id;
    u32 dimension_id = invalid_id;
    ChunkCoord chunk{};
    Vector3 local = {0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float body_radius = 0.35f;
    float current_height = 1.80f;
    Color color = WHITE;
    char name[32]{};
    bool restore_applied = false;
    bool aim_ray_active = false;
    // Uses the alignment padding in the original player packet. Zero is an unspecified eye height.
    u16 view_height_mm = 0;
    ChunkCoord aim_ray_start_chunk{};
    Vector3 aim_ray_start_local = {0.0f, 0.0f, 0.0f};
    ChunkCoord aim_ray_end_chunk{};
    Vector3 aim_ray_end_local = {0.0f, 0.0f, 0.0f};
};

struct ClientInputPacket {
    NetPacketType type = net_packet_input;
    u32 tick = 0;
    u32 sequence = 0;
    u32 buttons = 0;
    float move_x = 0.0f;
    float move_y = 0.0f;
    float yaw = 0.0f;
    float pitch = 0.0f;
};

struct ServerSnapshotPacket {
    NetPacketType type = net_packet_snapshot;
    u32 tick = 0;
    u32 player_count = 0;
    std::array<NetPlayerState, max_players> players{};
};

struct NetPlayerStatePacket {
    NetPacketType type = net_packet_player_state;
    u64 lobby_id = 0;
    NetPlayerState player{};
};

struct NetPaintPixel {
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
    float erase_radius_pixels = 0.0f;
};

struct NetStructureAction {
    u64 peer = 0;
    int level = 0;
    std::string text;
};

struct NetBuildMessage {
    u64 peer;
    NetPacketType type;
    int sequence;
    std::string data;
};

struct NetSession {
    NetMode mode = net_offline;
    bool steam_available = false;
    bool in_lobby = false;
    bool lobby_owner = false;
    bool pending = false;
    bool host_left = false;
    u64 lobby_id = 0;
    u64 host_peer_id = 0;
    u64 local_peer_id = 0;
    u32 local_tick = 0;
    u32 last_sent_sequence = 0;
    u32 peer_count = 0;
    double last_send_time = 0.0;
    double last_reliable_send_time = -1000.0;
    bool just_entered_lobby = false;
    std::array<u64, max_players> peer_ids{};
    std::array<NetPlayerState, max_players> remote_players{};
    std::array<bool, max_players> remote_player_valid{};
    NetPlayerState local_player{};
    bool local_player_valid = false;
    NetPlayerState restore_player{};
    bool restore_player_valid = false;
    std::deque<NetStructureAction> structure_actions;
    std::deque<NetBuildMessage> build_messages;
    std::string received_structure_state;
    std::deque<NetPaintPixel> received_paints;
    std::array<std::deque<NetPaintPixel>,max_players> pending_paints;
    char session_name[32] = "session";
    char world_name[32] = "playground";
    char status[128]{};
    void* steam_state = nullptr;
};

void net_init(NetSession* net);
void net_shutdown(NetSession* net);
void net_host(NetSession* net, const char* session_name, const char* world_name, bool copy_lobby_id = true);
void net_join_from_clipboard(NetSession* net);
void net_leave(NetSession* net);
void net_copy_lobby_to_clipboard(NetSession* net);
void net_set_local_player(NetSession* net, const NetPlayerState& player);
bool net_send_player_restore(NetSession* net, u64 peer_id, const NetPlayerState& player);
bool net_take_player_restore(NetSession* net, NetPlayerState* out_player);
void net_send_paint_pixel(NetSession* net, const NetPaintPixel& pixel, u64 recipient = 0);
bool net_take_paint_pixel(NetSession* net, NetPaintPixel* out_pixel);
bool net_send_structure_message(NetSession* net, u64 recipient, NetPacketType type, int level, const std::string& text);
void net_update(NetSession* net);

} // namespace ol
