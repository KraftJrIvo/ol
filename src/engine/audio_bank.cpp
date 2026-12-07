#include "engine/audio_bank.h"
#include "resource_tree.h"

#include <limits>

namespace ol {
namespace {
unsigned device_users = 0;
bool opened_device = false;

bool acquire_device() {
    if (!IsAudioDeviceReady()) {
        InitAudioDevice();
        if (!IsAudioDeviceReady()) return false;
        opened_device = true;
    }
    ++device_users;
    return true;
}
void release_device() {
    if (--device_users == 0 && opened_device) {
        if (IsAudioDeviceReady()) CloseAudioDevice();
        opened_device = false;
    }
}
} // namespace

bool AudioBank::preload(std::string_view path) {
    if (path.empty()) return false;
    if (directory == path) return acquired;
    shutdown();
    directory = path;
    acquired = acquire_device();
    if (!acquired) return false;
    const auto prefix = directory + "/";
    for (unsigned i = 0; i < g_resource_nodes_count; ++i) {
        const auto& file = g_resource_nodes[i];
        const std::string_view name(file.path);
        if (!file.data || !file.len || *file.len <= 1 || !name.starts_with(prefix) || !name.ends_with(".wav"))
            continue;
        // embedfile appends a NUL to all resources, including binary files.
        const auto bytes = *file.len - 1;
        if (bytes > std::numeric_limits<int>::max()) continue;
        Wave wave = LoadWaveFromMemory(".wav", file.data, static_cast<int>(bytes));
        if (!IsWaveValid(wave)) continue;
        Sound sound = LoadSoundFromWave(wave);
        UnloadWave(wave);
        if (IsSoundValid(sound))
            sounds.emplace(std::string(name.substr(prefix.size(), name.size() - prefix.size() - 4)), sound);
    }
    return true;
}

void AudioBank::play(std::string_view key, float volume) const {
    auto entry = sounds.find(key);
    if (entry == sounds.end()) return;
    SetSoundVolume(entry->second, volume);
    PlaySound(entry->second);
}
void AudioBank::loop(std::string_view key, float volume) {
    if (!acquired) return;
    if (current_loop != key) {
        auto old = sounds.find(current_loop);
        if (old != sounds.end()) StopSound(old->second);
        current_loop = key;
    }
    auto entry = sounds.find(key);
    if (entry == sounds.end()) return;
    SetSoundVolume(entry->second, volume);
    if (!IsSoundPlaying(entry->second)) PlaySound(entry->second);
}
void AudioBank::stop() {
    for (const auto& [key, sound] : sounds)
        StopSound(sound);
    current_loop.clear();
}
void AudioBank::shutdown() {
    stop();
    for (const auto& [key, sound] : sounds)
        UnloadSound(sound);
    sounds.clear();
    directory.clear();
    if (acquired) {
        release_device();
        acquired = false;
    }
}
} // namespace ol
