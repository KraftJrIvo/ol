#include "engine/scene_controls.h"

#include <algorithm>
#include <limits>
#include <sstream>

namespace ol {
bool read_scene_controls(std::string_view data, std::vector<SceneControl>& controls) {
    std::istringstream input{std::string(data)};
    std::vector<SceneControl> records;
    std::string line;
    while (std::getline(input, line)) {
        line = line.substr(0, line.find('#'));
        std::istringstream row(line);
        SceneControl c;
        if (!(row >> c.scene)) continue;
        std::string extra;
        if (!(row >> c.path >> c.channel >> c.place >> c.radix >> c.increment >> c.prerequisite
                  >> c.clear_on_zero >> c.on_sound >> c.off_sound) || (row >> extra)) return false;
        if (c.place < 0 || (c.place && (c.radix < 2 || c.place > std::numeric_limits<int>::max() / c.radix)))
            return false;
        records.push_back(std::move(c));
    }
    controls = std::move(records);
    return true;
}

const SceneControl* find_scene_control(std::span<const SceneControl> controls, std::string_view scene,
                                       std::string_view node) {
    const SceneControl* best = nullptr;
    for (const auto& c : controls) {
        if (c.scene != "*" && c.scene != scene) continue;
        if (!node.starts_with(c.path) || (node.size() > c.path.size() && node[c.path.size()] != '/')) continue;
        if (!best || c.path.size() > best->path.size()) best = &c;
    }
    return best;
}

bool apply_scene_control(const SceneControl& c, std::span<const SceneChannel> channels, std::string_view& sound) {
    const auto lookup = [&](const std::string& name) {
        return std::find_if(channels.begin(), channels.end(), [&](const SceneChannel& p) { return p.name == name; });
    };
    const auto target = lookup(c.channel), required = lookup(c.prerequisite), clear = lookup(c.clear_on_zero);
    if (!c.place || target == channels.end() || target->get() < 0) return false;
    if (c.prerequisite != "-" && (required == channels.end() || !required->get())) return false;
    if (c.clear_on_zero != "-" && clear == channels.end()) return false;
    const int value = target->get(), digit = value / c.place % c.radix;
    const int next = int(((static_cast<long long>(digit) + c.increment) % c.radix + c.radix) % c.radix);
    const long long changed = value + static_cast<long long>(next - digit) * c.place;
    if (changed > std::numeric_limits<int>::max()) return false;
    target->set(static_cast<int>(changed));
    if (!changed && clear != channels.end()) clear->set(0);
    sound = changed ? c.on_sound : c.off_sound;
    return true;
}
}
