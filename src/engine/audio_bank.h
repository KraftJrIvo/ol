#pragma once

#include "raylib.h"
#include <map>
#include <string>
#include <string_view>

namespace ol {

// Main-thread audio bank. A directory of embedded WAV files is decoded during
// loading. Playback and loop updates only look up already-prepared sounds.
class AudioBank {
  public:
    AudioBank() = default;
    AudioBank(const AudioBank&) = delete;
    AudioBank& operator=(const AudioBank&) = delete;
    bool preload(std::string_view directory);
    void play(std::string_view sound, float volume) const;
    void loop(std::string_view sound, float volume);
    void stop();
    void shutdown();

  private:
    std::map<std::string, Sound, std::less<>> sounds;
    std::string directory;
    std::string current_loop;
    bool acquired = false;
};
} // namespace ol
