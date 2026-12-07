#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ol {

// Authored node paths bind to channels. A channel can be a switch, a
// selector, one digit of a dial, or a signal consumed by a device.
struct SceneControl {
    std::string scene, path, channel;
    int place = 1, radix = 2, increment = 1;
    std::string prerequisite, clear_on_zero, on_sound, off_sound;
};
struct SceneChannel {
    std::string_view name;
    int* number = nullptr;
    bool* flag = nullptr;
    int get() const { return number ? *number : *flag; }
    void set(int value) const { if (number) *number = value; else *flag = value != 0; }
};
bool read_scene_controls(std::string_view data, std::vector<SceneControl>& controls);
const SceneControl* find_scene_control(std::span<const SceneControl> controls, std::string_view scene,
                                       std::string_view node);
bool apply_scene_control(const SceneControl& control, std::span<const SceneChannel> channels,
                         std::string_view& sound);
}
