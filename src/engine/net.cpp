#include "engine/net.h"

#include <algorithm>
#include <cstddef>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef OL_USE_STEAMWORKS
#include "steam/steam_api.h"
#include "steam/isteamnetworkingmessages.h"
#include "steam/isteamnetworkingutils.h"
#endif

namespace ol {

static void net_status(NetSession* net, const char* fmt, ...) {
    if (!net || !fmt) return;
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(net->status, sizeof(net->status), fmt, args);
    va_end(args);
}

static void net_clear_peers(NetSession* net) {
    net->peer_count = 0;
    net->peer_ids.fill(0);
    net->remote_players.fill(NetPlayerState{});
    net->remote_player_valid.fill(false);
    net->received_paints.clear();
    for (auto& queue : net->pending_paints) queue.clear();
    net->structure_actions.clear();
    net->build_messages.clear();
    net->received_structure_state.clear();
}

static bool net_find_peer(const NetSession* net, u64 peer_id, u32* out_idx) {
    for (u32 i = 0; i < net->peer_count; ++i) {
        if (net->peer_ids[i] == peer_id) {
            if (out_idx) *out_idx = i;
            return true;
        }
    }
    return false;
}

static u32 net_add_peer(NetSession* net, u64 peer_id) {
    if (!peer_id || peer_id == net->local_peer_id) return invalid_id;

    u32 existing = invalid_id;
    if (net_find_peer(net, peer_id, &existing)) return existing;
    if (net->peer_count >= max_players - 1) return invalid_id;

    const u32 idx = net->peer_count++;
    net->peer_ids[idx] = peer_id;
    net->remote_players[idx] = NetPlayerState{};
    net->remote_players[idx].peer_id = peer_id;
    net->remote_player_valid[idx] = false;
    return idx;
}

static void net_remove_peer_at(NetSession* net, u32 idx) {
    if (idx >= net->peer_count) return;
    const u32 last = net->peer_count - 1;
    if (idx != last) {
        net->peer_ids[idx] = net->peer_ids[last];
        net->pending_paints[idx]=std::move(net->pending_paints[last]);
        net->remote_players[idx] = net->remote_players[last];
        net->remote_player_valid[idx] = net->remote_player_valid[last];
    }
    net->peer_ids[last] = 0;
    net->pending_paints[last].clear();
    net->remote_players[last] = NetPlayerState{};
    net->remote_player_valid[last] = false;
    net->peer_count--;
}

static bool parse_lobby_id_text(const char* text, u64* out_id) {
    if (!text || !out_id) return false;

    char digits[32]{};
    u32 count = 0;
    for (const char* at = text; *at && count + 1 < sizeof(digits); ++at) {
        if (*at >= '0' && *at <= '9') {
            digits[count++] = *at;
        }
    }
    if (count == 0) return false;

    char* end = nullptr;
    const unsigned long long value = std::strtoull(digits, &end, 10);
    if (!end || *end != 0 || value == 0) return false;

    *out_id = static_cast<u64>(value);
    return true;
}

#ifdef OL_USE_STEAMWORKS

struct SteamNetCallbacks {
    NetSession* net = nullptr;
    void OnLobbyCreated(LobbyCreated_t* res, bool io_failure);
    void OnLobbyEnter(LobbyEnter_t* res, bool io_failure);
};

struct SteamNetState {
    SteamNetCallbacks callbacks{};
    CCallResult<SteamNetCallbacks, LobbyCreated_t> lobby_created{};
    CCallResult<SteamNetCallbacks, LobbyEnter_t> lobby_enter{};
    bool lobby_metadata_published = false;
    bool member_metadata_published = false;
    bool copy_host_lobby_id = true;
};

// Includes dimension-aware paint batches and shared Structure-X actions.
static constexpr char lobby_protocol_version[] = "0.2";

static SteamNetState* steam_state(NetSession* net) {
    return static_cast<SteamNetState*>(net->steam_state);
}

static CSteamID steam_lobby_id(const NetSession* net) {
    return CSteamID(static_cast<uint64>(net->lobby_id));
}

static void steam_accept_peer_session(u64 peer_id) {
    if (!peer_id || !SteamNetworkingMessages()) return;

    SteamNetworkingIdentity peer_identity{};
    peer_identity.SetSteamID64(peer_id);
    SteamNetworkingMessages()->AcceptSessionWithUser(peer_identity);
}

static void steam_copy_lobby_id_to_clipboard(NetSession* net) {
    if (!net->lobby_id) return;
    char text[32]{};
    std::snprintf(text, sizeof(text), "%llu", static_cast<unsigned long long>(net->lobby_id));
    SetClipboardText(text);
}

static void steam_publish_lobby_metadata(NetSession* net) {
    if (!net->in_lobby || !SteamMatchmaking()) return;
    SteamNetState* state = steam_state(net);
    if (!state) return;

    const CSteamID lobby = steam_lobby_id(net);
    if (net->lobby_owner && !state->lobby_metadata_published) {
        SteamMatchmaking()->SetLobbyJoinable(lobby, true);
        SteamMatchmaking()->SetLobbyData(lobby, "name", net->session_name);
        SteamMatchmaking()->SetLobbyData(lobby, "world", net->world_name);
        SteamMatchmaking()->SetLobbyData(lobby, "ol_version", lobby_protocol_version);
        state->lobby_metadata_published = true;
    }

    if (net->local_player_valid && !state->member_metadata_published) {
        SteamMatchmaking()->SetLobbyMemberData(lobby, "name", net->local_player.name);
        char color[16]{};
        std::snprintf(color, sizeof(color), "%u,%u,%u",
            static_cast<unsigned>(net->local_player.color.r),
            static_cast<unsigned>(net->local_player.color.g),
            static_cast<unsigned>(net->local_player.color.b));
        SteamMatchmaking()->SetLobbyMemberData(lobby, "color", color);
        state->member_metadata_published = true;
    }
}

static bool steam_sync_lobby_session_name(NetSession* net) {
    if (!net->in_lobby || net->lobby_owner || !SteamMatchmaking()) return false;

    const char* name = SteamMatchmaking()->GetLobbyData(steam_lobby_id(net), "name");
    if (!name || !name[0] || std::strcmp(name, net->session_name) == 0) return false;

    std::snprintf(net->session_name, sizeof(net->session_name), "%s", name);
    return true;
}

static bool steam_sync_lobby_world_name(NetSession* net) {
    if (!net->in_lobby || net->lobby_owner || !SteamMatchmaking()) return false;

    const char* world = SteamMatchmaking()->GetLobbyData(steam_lobby_id(net), "world");
    if (!world || !world[0] || std::strcmp(world, net->world_name) == 0) return false;

    std::snprintf(net->world_name, sizeof(net->world_name), "%s", world);
    return true;
}

static void steam_finish_lobby_enter(NetSession* net, CSteamID lobby, bool created_by_local_user) {
    net->pending = false;
    net->in_lobby = true;
    net->lobby_id = lobby.ConvertToUint64();
    net->local_peer_id = SteamUser() ? SteamUser()->GetSteamID().ConvertToUint64() : 0;
    net->last_send_time = 0.0;
    net->last_reliable_send_time = -1000.0;
    net->restore_player_valid = false;
    net->host_left = false;
    net->just_entered_lobby = true;

    CSteamID owner = SteamMatchmaking() ? SteamMatchmaking()->GetLobbyOwner(lobby) : CSteamID();
    const CSteamID local = SteamUser() ? SteamUser()->GetSteamID() : CSteamID();
    net->host_peer_id = owner.IsValid() ? owner.ConvertToUint64() : (created_by_local_user ? net->local_peer_id : 0);
    net->lobby_owner = created_by_local_user || (owner.IsValid() && local.IsValid() && owner == local);
    net->mode = net->lobby_owner ? net_hosting : net_client;
    steam_sync_lobby_session_name(net);
    steam_sync_lobby_world_name(net);

    steam_publish_lobby_metadata(net);
    if (net->lobby_owner) {
        const bool copy_id = steam_state(net)->copy_host_lobby_id;
        if (copy_id) steam_copy_lobby_id_to_clipboard(net);
        net_status(net, "Hosting Steam lobby %llu%s", static_cast<unsigned long long>(net->lobby_id),
            copy_id ? " (id copied to clipboard)" : "");
    } else {
        net_status(net, "Joined Steam lobby %llu",
            static_cast<unsigned long long>(net->lobby_id));
    }
}

void SteamNetCallbacks::OnLobbyCreated(LobbyCreated_t* res, bool io_failure) {
    if (!net) return;
    if (!net->pending) return;
    net->pending = false;
    if (io_failure || !res || res->m_eResult != k_EResultOK) {
        net->mode = net_offline;
        net->in_lobby = false;
        net->lobby_owner = false;
        if (SteamUser() && !SteamUser()->BLoggedOn())
            net_status(net, "Steam is offline. Reconnect the client to host a lobby.");
        else
            net_status(net, "Steam lobby creation failed (result %d)", res ? static_cast<int>(res->m_eResult) : -1);
        return;
    }

    steam_finish_lobby_enter(net, CSteamID(res->m_ulSteamIDLobby), true);
}

void SteamNetCallbacks::OnLobbyEnter(LobbyEnter_t* res, bool io_failure) {
    if (!net) return;
    if (!net->pending) return;
    net->pending = false;
    if (io_failure || !res || res->m_EChatRoomEnterResponse != k_EChatRoomEnterResponseSuccess) {
        net->mode = net_offline;
        net->in_lobby = false;
        net->lobby_owner = false;
        net_status(net, "Steam lobby join failed");
        return;
    }

    const CSteamID lobby(res->m_ulSteamIDLobby);
    const char* version = SteamMatchmaking()->GetLobbyData(lobby, "ol_version");
    if (version && *version && std::strcmp(version, lobby_protocol_version) != 0) {
        SteamMatchmaking()->LeaveLobby(lobby);
        net->mode = net_offline;
        net->in_lobby = false;
        net_status(net, "This session uses a different OL network version");
        return;
    }
    steam_finish_lobby_enter(net, lobby, false);
}

static void steam_on_messages_session_request(SteamNetworkingMessagesSessionRequest_t* request) {
    if (!request || !SteamNetworkingMessages()) return;
    SteamNetworkingMessages()->AcceptSessionWithUser(request->m_identityRemote);
}

static void steam_sync_lobby_members(NetSession* net) {
    if (!net->in_lobby || !SteamMatchmaking() || !SteamUser()) return;
    const bool session_changed = steam_sync_lobby_session_name(net);
    const bool world_changed = steam_sync_lobby_world_name(net);
    if (session_changed || world_changed) {
        net->just_entered_lobby = true;
    }

    const CSteamID lobby = steam_lobby_id(net);
    const CSteamID local = SteamUser()->GetSteamID();
    bool changed = false;

    const int count = SteamMatchmaking()->GetNumLobbyMembers(lobby);
    for (int i = 0; i < count; ++i) {
        const CSteamID member = SteamMatchmaking()->GetLobbyMemberByIndex(lobby, i);
        if (!member.IsValid() || member == local) continue;
        const u64 peer_id = member.ConvertToUint64();
        const u32 before = net->peer_count;
        const u32 peer_idx = net_add_peer(net, peer_id);
        if (id_valid(peer_idx)) steam_accept_peer_session(peer_id);
        changed = changed || before != net->peer_count;
    }

    for (u32 i = 0; i < net->peer_count;) {
        bool still_in_lobby = false;
        for (int member_idx = 0; member_idx < count; ++member_idx) {
            const CSteamID member = SteamMatchmaking()->GetLobbyMemberByIndex(lobby, member_idx);
            if (member.IsValid() && member.ConvertToUint64() == net->peer_ids[i]) {
                still_in_lobby = true;
                break;
            }
        }

        if (!still_in_lobby) {
            SteamNetworkingIdentity peer_identity{};
            peer_identity.SetSteamID64(net->peer_ids[i]);
            if (SteamNetworkingMessages()) {
                SteamNetworkingMessages()->CloseSessionWithUser(peer_identity);
            }
            net_remove_peer_at(net, i);
            changed = true;
        } else {
            ++i;
        }
    }

    const CSteamID owner = SteamMatchmaking()->GetLobbyOwner(lobby);
    const u64 owner_peer_id = owner.IsValid() ? owner.ConvertToUint64() : 0;
    if (!net->lobby_owner && net->host_peer_id && owner_peer_id != net->host_peer_id) {
        net->host_left = true;
        net->mode = net_client;
        net->lobby_owner = false;
        net_status(net, "Host left");
        changed = true;
    } else {
        const bool owner_now = owner.IsValid() && owner == local;
        if (owner_now != net->lobby_owner) {
            net->lobby_owner = owner_now;
            net->mode = owner_now ? net_hosting : net_client;
            changed = true;
        }
    }

    if (changed && !net->host_left) {
        net_status(net, "Steam lobby %llu | peers %u",
            static_cast<unsigned long long>(net->lobby_id),
            static_cast<unsigned>(net->peer_count));
    }
}

struct StructureHeader {
    NetPacketType type;
    int level;
    u64 lobby_id;
};
constexpr size_t structure_snapshot_limit = 128 * 1024;
static bool receive_structure_message(NetSession* net, u64 from, const void* data, int bytes) {
    if (bytes <= int(sizeof(StructureHeader)))
        return false;
    StructureHeader header;
    std::memcpy(&header, data, sizeof(header));
    const bool build=header.type==net_packet_build_request || header.type==net_packet_build_delta ||
                     header.type==net_packet_build_reject;
    if (!build && header.type != net_packet_structure_action && header.type != net_packet_structure_state)
        return false;
    const char* payload = static_cast<const char*>(data) + sizeof(header);
    const size_t size = bytes - sizeof(header);
    if (header.lobby_id != net->lobby_id)
        return true;
    if (build) {
        const bool request=header.type==net_packet_build_request;
        if (header.level>=0 && net->lobby_owner==request && (request || from==net->host_peer_id) &&
            size<=(request?400u:32768u) && net->build_messages.size()<256)
            net->build_messages.push_back({from,header.type,header.level,std::string(payload,size)});
        return true;
    }
    if (header.type == net_packet_structure_state && !net->lobby_owner && from == net->host_peer_id &&
        size <= structure_snapshot_limit)
        net->received_structure_state.assign(payload, size);
    if (header.type == net_packet_structure_action && net->lobby_owner && header.level >= 0 &&
        size <= 512 && net->structure_actions.size() < 256)
        net->structure_actions.push_back({from, header.level, std::string(payload, size)});
    return true;
}

struct PaintBatch {
    NetPacketType type = net_packet_paint_batch;
    u32 count = 0;
    u64 lobby = 0;
    std::array<NetPaintPixel, 128> pixels;
};

static bool receive_paint_batch(NetSession* net, u64 from, const void* data, int bytes) {
    constexpr size_t header = offsetof(PaintBatch, pixels);
    if (bytes < int(header))
        return false;
    PaintBatch batch;
    std::memcpy(&batch, data, header);
    if (batch.type != net_packet_paint_batch)
        return false;
    if (batch.lobby != net->lobby_id || batch.count > batch.pixels.size() ||
        bytes != header + batch.count * sizeof(NetPaintPixel) ||
        (!net->lobby_owner && from != net->host_peer_id))
        return true;
    std::memcpy(batch.pixels.data(), static_cast<const char*>(data) + header, bytes - header);
    for (u32 n = 0; n < batch.count; ++n) {
        const auto& pixel = batch.pixels[n];
        if (net->lobby_owner && pixel.erase_radius_pixels < 0)
            continue;
        net->received_paints.push_back(pixel);
        if (net->lobby_owner)
            net_send_paint_pixel(net, pixel);
    }
    return true;
}

static void flush_paint_batches(NetSession* net) {
    // A late join can carry the entire session drawing. Keep history, its completion
    // marker and subsequent strokes in-order through Steam send-buffer backpressure.
    PaintBatch batch;
    batch.lobby = net->lobby_id;
    for (u32 i = 0; i < net->peer_count; ++i) {
        auto& queue = net->pending_paints[i];
        SteamNetworkingIdentity identity{};
        identity.SetSteamID64(net->peer_ids[i]);
        for (int n = 0; n < 4 && !queue.empty(); ++n) {
            batch.count = static_cast<u32>(std::min(queue.size(), batch.pixels.size()));
            std::copy_n(queue.begin(), batch.count, batch.pixels.begin());
            const auto bytes = offsetof(PaintBatch, pixels) + batch.count * sizeof(NetPaintPixel);
            if (SteamNetworkingMessages()->SendMessageToUser(
                    identity, &batch, static_cast<uint32>(bytes),
                    k_nSteamNetworkingSend_Reliable | k_nSteamNetworkingSend_AutoRestartBrokenSession,
                    0) != k_EResultOK)
                break;
            queue.erase(queue.begin(), queue.begin() + batch.count);
        }
    }
}

static void steam_receive(NetSession* net) {
    if (!net->in_lobby || !SteamNetworkingMessages()) return;

    SteamNetworkingMessage_t* incoming[16]{};
    const int count = SteamNetworkingMessages()->ReceiveMessagesOnChannel(0, incoming, 16);
    for (int i = 0; i < count; ++i) {
        SteamNetworkingMessage_t* msg = incoming[i];
        if (!msg) continue;

        const u64 from = msg->m_identityPeer.GetSteamID64();
        if (!net_find_peer(net,from,nullptr) || receive_structure_message(net,from,msg->m_pData,msg->m_cbSize) ||
            receive_paint_batch(net,from,msg->m_pData,msg->m_cbSize)) {
            msg->Release();
            continue;
        }
        if (msg->m_cbSize == static_cast<int>(sizeof(NetPlayerStatePacket))) {
            steam_accept_peer_session(from);

            NetPlayerStatePacket packet{};
            std::memcpy(&packet, msg->m_pData, sizeof(packet));
            if (packet.lobby_id && net->lobby_id && packet.lobby_id != net->lobby_id) {
                msg->Release();
                continue;
            }

            if (packet.type == net_packet_player_state) {
                const u32 peer_idx = net_add_peer(net, from);
                if (id_valid(peer_idx)) {
                    packet.player.peer_id = from;
                    net->remote_players[peer_idx] = packet.player;
                    net->remote_player_valid[peer_idx] = true;
                }
            } else if (packet.type == net_packet_restore_player && !net->lobby_owner && from == net->host_peer_id) {
                net->restore_player = packet.player;
                net->restore_player.peer_id = net->local_peer_id;
                net->restore_player_valid = true;
            }

        }

        msg->Release();
    }
}

static void steam_send(NetSession* net) {
    if (!net->in_lobby || !net->local_player_valid || !SteamNetworkingMessages()) return;
    if (net->peer_count == 0) return;

    const double now = GetTime();
    if (now - net->last_send_time < (1.0 / 30.0)) return;
    net->last_send_time = now;
    const bool reliable_heartbeat = now - net->last_reliable_send_time >= 1.0;
    if (reliable_heartbeat) net->last_reliable_send_time = now;

    NetPlayerStatePacket packet{};
    packet.type = net_packet_player_state;
    packet.lobby_id = net->lobby_id;
    packet.player = net->local_player;
    packet.player.peer_id = net->local_peer_id;

    for (u32 i = 0; i < net->peer_count; ++i) {
        SteamNetworkingIdentity peer_identity{};
        peer_identity.SetSteamID64(net->peer_ids[i]);
        steam_accept_peer_session(net->peer_ids[i]);
        SteamNetworkingMessages()->SendMessageToUser(
            peer_identity,
            &packet,
            sizeof(packet),
            reliable_heartbeat
                ? (k_nSteamNetworkingSend_Reliable | k_nSteamNetworkingSend_AutoRestartBrokenSession)
                : (k_nSteamNetworkingSend_UnreliableNoDelay | k_nSteamNetworkingSend_AutoRestartBrokenSession),
            0
        );
    }
}

#endif

void net_init(NetSession* net) {
    *net = NetSession{};
    net_clear_peers(net);
#ifdef OL_USE_STEAMWORKS
    net->steam_available = SteamAPI_Init();
    if (net->steam_available) {
        auto* state = new SteamNetState();
        state->callbacks.net = net;
        net->steam_state = state;
        net->local_peer_id = SteamUser() ? SteamUser()->GetSteamID().ConvertToUint64() : 0;
        if (SteamNetworkingUtils()) {
            SteamNetworkingUtils()->SetGlobalCallback_MessagesSessionRequest(steam_on_messages_session_request);
        }
    }
    net_status(net, net->steam_available ? "Steam ready" : "Steam init failed; offline mode");
#else
    net->steam_available = false;
    net_status(net, "Offline build; Steamworks disabled");
#endif
}

void net_shutdown(NetSession* net) {
#ifdef OL_USE_STEAMWORKS
    if (net->steam_available) {
        if (net->in_lobby && SteamMatchmaking()) {
            SteamMatchmaking()->LeaveLobby(steam_lobby_id(net));
        }
        if (SteamNetworkingMessages()) {
            for (u32 i = 0; i < net->peer_count; ++i) {
                SteamNetworkingIdentity peer_identity{};
                peer_identity.SetSteamID64(net->peer_ids[i]);
                SteamNetworkingMessages()->CloseSessionWithUser(peer_identity);
            }
        }
        delete steam_state(net);
        net->steam_state = nullptr;
        SteamAPI_Shutdown();
    }
#else
    (void)net;
#endif
}

void net_host(NetSession* net, const char* session_name, const char* world_name, bool copy_lobby_id) {
    std::snprintf(net->session_name, sizeof(net->session_name), "%s",
        session_name && session_name[0] ? session_name : "session");
    std::snprintf(net->world_name, sizeof(net->world_name), "%s",
        world_name && world_name[0] ? world_name : "playground");
    net_clear_peers(net);
    net->mode = net_hosting;
    net->lobby_owner = true;
    net->in_lobby = false;
    net->pending = false;
    net->host_left = false;
    net->lobby_id = 0;
    net->host_peer_id = net->local_peer_id;
    net->last_send_time = 0.0;
    net->last_reliable_send_time = -1000.0;
    net->restore_player_valid = false;
    net->just_entered_lobby = false;
#ifdef OL_USE_STEAMWORKS
    if (net->steam_available && SteamMatchmaking() && steam_state(net)) {
        steam_state(net)->lobby_metadata_published = false;
        steam_state(net)->member_metadata_published = false;
        steam_state(net)->copy_host_lobby_id = copy_lobby_id;
        const SteamAPICall_t call = SteamMatchmaking()->CreateLobby(k_ELobbyTypeFriendsOnly, max_players);
        if (call == k_uAPICallInvalid) {
            net_status(net, "Steam lobby creation failed to start");
            return;
        }
        steam_state(net)->lobby_created.Set(call, &steam_state(net)->callbacks, &SteamNetCallbacks::OnLobbyCreated);
        net->pending = true;
        net_status(net, "Creating Steam lobby");
        return;
    }
#endif
    net_status(net, "Hosting offline session: %s / %s", net->session_name, net->world_name);
}

void net_join_from_clipboard(NetSession* net) {
#ifdef OL_USE_STEAMWORKS
    const char* clip = GetClipboardText();
    u64 lobby_id = 0;
    if (!net->steam_available || !SteamMatchmaking() || !steam_state(net) || !parse_lobby_id_text(clip, &lobby_id)) {
        net_status(net, "No lobby id in clipboard or Steam unavailable");
        return;
    }

    const CSteamID lobby(static_cast<uint64>(lobby_id));
    if (!lobby.IsValid()) {
        net_status(net, "Clipboard does not contain a valid lobby id");
        return;
    }

    net_clear_peers(net);
    steam_state(net)->lobby_metadata_published = false;
    steam_state(net)->member_metadata_published = false;
    net->mode = net_client;
    net->lobby_owner = false;
    net->in_lobby = false;
    net->pending = true;
    net->host_left = false;
    net->lobby_id = lobby_id;
    net->host_peer_id = 0;
    net->session_name[0] = 0;
    net->world_name[0] = 0;
    net->last_send_time = 0.0;
    net->last_reliable_send_time = -1000.0;
    net->restore_player_valid = false;
    net->just_entered_lobby = false;

    const SteamAPICall_t call = SteamMatchmaking()->JoinLobby(lobby);
    if (call == k_uAPICallInvalid) {
        net->pending = false;
        net_status(net, "Steam lobby join failed to start");
        return;
    }

    steam_state(net)->lobby_enter.Set(call, &steam_state(net)->callbacks, &SteamNetCallbacks::OnLobbyEnter);
    net_status(net, "Joining Steam lobby");
#else
    (void)net;
    net_status(net, "Join requires OL_USE_STEAMWORKS");
#endif
}

void net_leave(NetSession* net) {
#ifdef OL_USE_STEAMWORKS
    if (net->steam_available) {
        if (net->in_lobby && SteamMatchmaking()) {
            SteamMatchmaking()->LeaveLobby(steam_lobby_id(net));
        }
        if (SteamNetworkingMessages()) {
            for (u32 i = 0; i < net->peer_count; ++i) {
                SteamNetworkingIdentity peer_identity{};
                peer_identity.SetSteamID64(net->peer_ids[i]);
                SteamNetworkingMessages()->CloseSessionWithUser(peer_identity);
            }
        }
        if (steam_state(net)) {
            steam_state(net)->lobby_metadata_published = false;
            steam_state(net)->member_metadata_published = false;
        }
    }
#endif
    net_clear_peers(net);
    net->mode = net_offline;
    net->in_lobby = false;
    net->lobby_owner = false;
    net->pending = false;
    net->host_left = false;
    net->lobby_id = 0;
    net->host_peer_id = 0;
    net->local_player_valid = false;
    net->restore_player_valid = false;
    net->last_send_time = 0.0;
    net->last_reliable_send_time = -1000.0;
    net->just_entered_lobby = false;
    net_status(net, net->steam_available ? "Left session" : "Offline build; Steamworks disabled");
}

void net_copy_lobby_to_clipboard(NetSession* net) {
    if (!net->lobby_id) {
        net_status(net, "No lobby id to copy");
        return;
    }
    char text[32]{};
    std::snprintf(text, sizeof(text), "%llu", static_cast<unsigned long long>(net->lobby_id));
    SetClipboardText(text);
    net_status(net, "Lobby id copied");
}

void net_set_local_player(NetSession* net, const NetPlayerState& player) {
    net->local_player = player;
    net->local_player.peer_id = net->local_peer_id;
    net->local_player_valid = true;
}

bool net_send_structure_message(NetSession* net, u64 recipient, NetPacketType type, int level,
                                const std::string& text) {
#ifdef OL_USE_STEAMWORKS
    if (!net->in_lobby || !net->steam_available || !SteamNetworkingMessages() ||
        !net_find_peer(net, recipient, nullptr) || text.empty())
        return false;
    if (type==net_packet_build_request) {
        if (net->lobby_owner || recipient!=net->host_peer_id || text.size()>400) return false;
    } else if (type==net_packet_build_delta || type==net_packet_build_reject) {
        if (!net->lobby_owner || text.size()>32768) return false;
    } else if (type == net_packet_structure_action) {
        if (net->lobby_owner || recipient != net->host_peer_id || text.size() > 512)
            return false;
    } else if (type != net_packet_structure_state || !net->lobby_owner ||
               text.size() > structure_snapshot_limit)
        return false;
    const StructureHeader header{type, level, net->lobby_id};
    std::vector<char> packet(sizeof(header) + text.size());
    std::memcpy(packet.data(), &header, sizeof(header));
    std::memcpy(packet.data() + sizeof(header), text.data(), text.size());
    SteamNetworkingIdentity identity{};
    identity.SetSteamID64(recipient);
    return SteamNetworkingMessages()->SendMessageToUser(
               identity, packet.data(), static_cast<uint32>(packet.size()),
               k_nSteamNetworkingSend_Reliable | k_nSteamNetworkingSend_AutoRestartBrokenSession,
               0) == k_EResultOK;
#else
    return false;
#endif
}

void net_send_paint_pixel(NetSession* net, const NetPaintPixel& pixel, u64 recipient) {
    if (!net || !net->in_lobby)
        return;
    for (u32 i = 0; i < net->peer_count; ++i) {
        const u64 peer = net->peer_ids[i];
        if ((!recipient || peer == recipient) && (net->lobby_owner || peer == net->host_peer_id))
            net->pending_paints[i].push_back(pixel);
    }
}

bool net_take_paint_pixel(NetSession* net, NetPaintPixel* out_pixel) {
    if (!net || !out_pixel || net->received_paints.empty())
        return false;
    *out_pixel = net->received_paints.front();
    net->received_paints.pop_front();
    return true;
}

bool net_send_player_restore(NetSession* net, u64 peer_id, const NetPlayerState& player) {
#ifdef OL_USE_STEAMWORKS
    if (!net->steam_available || !net->in_lobby || !SteamNetworkingMessages() || !peer_id) return false;

    NetPlayerStatePacket packet{};
    packet.type = net_packet_restore_player;
    packet.lobby_id = net->lobby_id;
    packet.player = player;
    packet.player.peer_id = peer_id;

    SteamNetworkingIdentity peer_identity{};
    peer_identity.SetSteamID64(peer_id);
    steam_accept_peer_session(peer_id);
    return SteamNetworkingMessages()->SendMessageToUser(
        peer_identity,
        &packet,
        sizeof(packet),
        k_nSteamNetworkingSend_Reliable,
        0
    ) == k_EResultOK;
#else
    (void)net;
    (void)peer_id;
    (void)player;
    return false;
#endif
}

bool net_take_player_restore(NetSession* net, NetPlayerState* out_player) {
    if (!net->restore_player_valid) return false;
    if (out_player) *out_player = net->restore_player;
    net->restore_player = NetPlayerState{};
    net->restore_player_valid = false;
    return true;
}

void net_update(NetSession* net) {
#ifdef OL_USE_STEAMWORKS
    if (net->steam_available) {
        SteamAPI_RunCallbacks();
        if (net->in_lobby) {
            steam_sync_lobby_members(net);
            steam_publish_lobby_metadata(net);
            if (net->host_left) return;
            steam_receive(net);
            if (net->just_entered_lobby) return;
            flush_paint_batches(net);
            steam_send(net);
        }
    }
#else
    (void)net;
#endif
}

} // namespace ol
