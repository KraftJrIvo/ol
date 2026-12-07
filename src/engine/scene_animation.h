#pragma once

#include "engine/math.h"
#include <istream>
#include <string>
#include <vector>

namespace ol {
struct ScenePoseKey {
    float time = 0;
    Vector3 offset{};
    Quaternion rotation = QuaternionIdentity();
    Vector3 scale{1, 1, 1};
};
struct ScenePoseTrack {
    std::string node;
    std::vector<ScenePoseKey> keys;
    ScenePoseKey sample(float time) const;
};
struct SampledCurve {
    std::string name;
    float rate = 1;
    std::vector<float> values;
    float sample(float time) const;
};
struct SceneClip {
    std::string name, scene;
    float duration = 0;
    bool autoplay = false, loop = false;
    std::vector<ScenePoseTrack> tracks;
    std::vector<SampledCurve> curves;
    std::vector<std::pair<std::string, float>> events;
    float event_time(const char* name) const;
    float local_time(float time) const;
    const ScenePoseTrack* find_track(std::string_view node) const;
};
bool read_scene_clips(std::istream& input, std::vector<SceneClip>& clips);
// Converts a parent-local offset, rotation and stretch into the world-space
// delta for geometry baked in its rest pose. The frame origin is the joint.
Matrix scene_pose_delta(const ScenePoseKey& key, Matrix frame, Matrix inverse_frame);
} // namespace ol
