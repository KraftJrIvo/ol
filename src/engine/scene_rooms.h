#pragma once
#include "engine/math.h"
#include "engine/scene_controls.h"
#include <algorithm>
#include <iomanip>
#include <sstream>

namespace ol {
struct FootstepZone {
    std::string node, bank;
    Vector3 half{};
};
struct RoomOutput {
    enum Kind { visibility, indicator, display } kind{};
    std::string path, signal, condition;
    Color tint = WHITE;
    int place = 1;
};
struct RoomGate {
    unsigned index = 0;
    std::string signal, condition;
};
struct SceneRoomInfo {
    std::string key, title, step_bank, ambient_loop, sky_channel;
    std::string water_surface, water_proxy;
    Vector3 spawn{};
    float ambient_volume = 1.f;
    std::vector<FootstepZone> zones;
    std::vector<std::pair<std::string, int>> defaults;
    std::vector<u32> sky_textures;
    std::vector<RoomGate> gates;
    std::vector<RoomOutput> outputs;
};
inline const SceneChannel* room_channel(std::span<const SceneChannel> channels, std::string_view name) {
    for (const auto& c : channels)
        if (c.name == name) return &c;
    return nullptr;
}
inline bool room_condition(std::span<const SceneChannel> channels, std::string_view predicate) {
    if (predicate.empty() || predicate == "-") return true;
    bool invert = predicate.front() == '!';
    if (invert) predicate.remove_prefix(1);
    const auto* channel = room_channel(channels, predicate);
    return channel && (bool(channel->get()) != invert);
}
inline std::vector<SceneRoomInfo> read_scene_rooms(std::istream& input) {
    std::string line, op;
    int version;
    if (!(input >> op >> version) || op != "OLROOMS" || version != 1) return {};
    std::getline(input, line);
    std::vector<SceneRoomInfo> rooms;
    while (std::getline(input, line)) {
        std::istringstream r(line);
        if (!(r >> op)) continue;
        if (op == "room") {
            auto& p = rooms.emplace_back();
            if (!(r >> p.key >> std::quoted(p.title) >> p.spawn.x >> p.spawn.y >> p.spawn.z)) return {};
            continue;
        }
        if (rooms.empty()) return {};
        auto& p = rooms.back();
        if (op == "audio") {
            if (!(r >> p.step_bank >> std::quoted(p.ambient_loop) >> p.ambient_volume)) return {};
        } else if (op == "water") {
            if (!(r >> p.water_surface >> p.water_proxy)) return {};
        } else if (op == "zone") {
            auto& z = p.zones.emplace_back();
            if (!(r >> z.node >> z.bank >> z.half.x >> z.half.y >> z.half.z)) return {};
        } else if (op == "default") {
            auto& [name, value] = p.defaults.emplace_back();
            if (!(r >> name >> value)) return {};
        } else if (op == "sky") {
            if (!(r >> p.sky_channel)) return {};
            for (u32 id; r >> id;)
                p.sky_textures.push_back(id);
            if (p.sky_textures.empty() || !r.eof()) return {};
        } else if (op == "gate") {
            auto& g = p.gates.emplace_back();
            if (!(r >> g.index >> g.signal >> g.condition)) return {};
        } else if (op == "visibility" || op == "indicator" || op == "display") {
            auto& b = p.outputs.emplace_back();
            if (!(r >> b.path >> b.signal)) return {};
            if (op == "indicator") {
                int red, green, blue;
                if (!(r >> red >> green >> blue) || std::min({red, green, blue}) < 0 ||
                    std::max({red, green, blue}) > 255)
                    return {};
                b.kind = RoomOutput::indicator;
                b.tint = {u8(red), u8(green), u8(blue), 255};
            } else {
                if (!(r >> b.condition)) return {};
                if (op == "display") {
                    b.kind = RoomOutput::display;
                    if (!(r >> b.place) || b.place <= 0) return {};
                } else
                    b.kind = RoomOutput::visibility;
            }
        } else
            return {};
    }
    return rooms;
}
} // namespace ol
