#include "engine/scene_animation.h"
#include <algorithm>
#include <limits>
#include <sstream>

namespace ol {
ScenePoseKey ScenePoseTrack::sample(float time) const {
    if (keys.empty())
        return {};
    const auto b =
        std::upper_bound(keys.begin(), keys.end(), time, [](float t, const auto& k) { return t < k.time; });
    if (b == keys.begin())
        return keys.front();
    if (b == keys.end())
        return keys.back();
    const auto& a = *(b - 1);
    const float u = (time - a.time) / (b->time - a.time);
    return {time, Vector3Lerp(a.offset, b->offset, u), QuaternionSlerp(a.rotation, b->rotation, u),
            Vector3Lerp(a.scale, b->scale, u)};
}
float SampledCurve::sample(float time) const {
    if (values.empty())
        return 0;
    const float frame = std::clamp(time * rate, 0.f, float(values.size() - 1));
    const size_t i = static_cast<size_t>(frame);
    return Lerp(values[i], values[std::min(i + 1, values.size() - 1)], frame - float(i));
}
float SceneClip::event_time(const char* label) const {
    for (const auto& [name, time] : events)
        if (name == label)
            return time;
    return std::numeric_limits<float>::infinity();
}
float SceneClip::local_time(float time) const {
    return loop && duration > 0 ? std::fmod(std::max(time, 0.f), duration) : std::clamp(time, 0.f, duration);
}
const ScenePoseTrack* SceneClip::find_track(std::string_view path) const {
    for (const auto& track : tracks)
        if (track.node == path)
            return &track;
    return nullptr;
}
bool read_scene_clips(std::istream& input, std::vector<SceneClip>& clips) {
    std::vector<SceneClip> parsed;
    std::string line, op;
    while (std::getline(input, line)) {
        std::istringstream row(line);
        if (!(row >> op) || op.front() == '#')
            continue;
        if (op == "clip") {
            auto& c = parsed.emplace_back();
            if (!(row >> c.name >> c.scene >> c.duration >> c.autoplay >> c.loop) ||
                !std::isfinite(c.duration) || c.duration <= 0)
                return false;
        } else {
            if (parsed.empty())
                return false;
            auto& c = parsed.back();
            if (op == "event") {
                auto& [name, time] = c.events.emplace_back();
                if (!(row >> name >> time) || !(time >= 0 && time <= c.duration))
                    return false;
            } else if (op == "curve") {
                auto& curve = c.curves.emplace_back();
                size_t count = 0;
                if (!(row >> curve.name >> curve.rate >> count) || !(curve.rate > 0) || count == 0 ||
                    count > 1000000)
                    return false;
                for (size_t n = 0; n < count; ++n) {
                    float value;
                    if (!(row >> value) || !std::isfinite(value))
                        return false;
                    curve.values.push_back(value);
                }
            } else if (op == "track") {
                if (!(row >> c.tracks.emplace_back().node))
                    return false;
            } else if (op == "key") {
                if (c.tracks.empty())
                    return false;
                auto& keys = c.tracks.back().keys;
                ScenePoseKey k;
                auto& v = k.offset;
                auto& q = k.rotation;
                auto& s = k.scale;
                if (!(row >> k.time >> v.x >> v.y >> v.z >> q.x >> q.y >> q.z >> q.w >> s.x >> s.y >> s.z) ||
                    !(k.time >= 0 && k.time <= c.duration) || (!keys.empty() && k.time <= keys.back().time) ||
                    !std::isfinite(v.x + v.y + v.z + s.x + s.y + s.z + q.w + q.x + q.y + q.z) ||
                    QuaternionLength(q) < 1e-6f)
                    return false;
                k.rotation = QuaternionNormalize(q);
                keys.push_back(k);
            } else
                return false;
        }
        std::string extra;
        if (row >> extra)
            return false;
    }
    if (parsed.empty())
        return false;
    for (const auto& clip : parsed)
        for (const auto& track : clip.tracks)
            if (track.keys.empty())
                return false;
    clips = std::move(parsed);
    return true;
}
Matrix scene_pose_delta(const ScenePoseKey& key, Matrix frame, Matrix inverse) {
    Matrix local =
        MatrixMultiply(MatrixScale(key.scale.x, key.scale.y, key.scale.z), QuaternionToMatrix(key.rotation));
    local.m12 = key.offset.x;
    local.m13 = key.offset.y;
    local.m14 = key.offset.z;
    return MatrixMultiply(MatrixMultiply(inverse, local), frame);
}
} // namespace ol
