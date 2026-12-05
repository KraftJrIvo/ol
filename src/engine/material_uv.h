#pragma once

#include "engine/math.h"

#include <array>

namespace ol {

struct MaterialUvProjection {
    std::array<Vector4, 2> rows{};

    Vector2 uv(Vector3 local) const {
        auto project = [local](Vector4 row) {
            return row.x * local.x + row.y * local.y + row.z * local.z + row.w;
        };
        return {project(rows[0]), project(rows[1])};
    }
};

constexpr int grid_texels_per_meter = 16;
constexpr int grid_period_meters = 4;

inline Vector3 developer_grid_phase(WorldPos origin, float chunk_size_m) {
    // Reduce the chunk component first so adding a sub-texel local offset
    // keeps its precision, even where a world-space float has metre-sized steps.
    const double chunk_remainder = std::fmod(static_cast<double>(chunk_size_m), grid_period_meters);
    auto phase = [chunk_remainder](i32 chunk, float local) {
        const double chunk_phase = std::fmod(chunk * chunk_remainder, grid_period_meters);
        return static_cast<float>(std::fmod(chunk_phase + local, grid_period_meters));
    };
    return {phase(origin.chunk.x, origin.local.x), phase(origin.chunk.y, origin.local.y),
            phase(origin.chunk.z, origin.local.z)};
}

inline MaterialUvProjection developer_grid_projection(Vector3 phase, Vector3 world_normal) {
    constexpr float scale = 1.0f / grid_period_meters;
    const Vector4 x{scale, 0, 0, phase.x * scale};
    const Vector4 y{0, scale, 0, phase.y * scale};
    const Vector4 z{0, 0, scale, phase.z * scale};
    // Drop the dominant normal axis. Slopes inherit the horizontal or vertical
    // world grid; the sign of a face normal never changes its phase.
    const Vector3 n{std::abs(world_normal.x), std::abs(world_normal.y), std::abs(world_normal.z)};
    if (n.y >= n.x && n.y >= n.z) return {{x, z}};
    if (n.x >= n.z) return {{z, y}};
    return {{x, y}};
}

} // namespace ol
