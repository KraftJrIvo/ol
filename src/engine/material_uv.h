#pragma once

#include "engine/math.h"

#include <array>

namespace ol {

inline void surface_texture_basis(Vector3 normal, Vector3* out_tangent, Vector3* out_bitangent) {
    normal = safe_norm(normal, {0.0f, 1.0f, 0.0f});
    const Vector3 abs_n = {std::fabs(normal.x), std::fabs(normal.y), std::fabs(normal.z)};
    Vector3 tangent_seed{};
    Vector3 bitangent_seed{};
    if (abs_n.y >= abs_n.x && abs_n.y >= abs_n.z) {
        tangent_seed = {1.0f, 0.0f, 0.0f};
        bitangent_seed = {0.0f, 0.0f, normal.y >= 0.0f ? 1.0f : -1.0f};
    } else if (abs_n.x >= abs_n.z) {
        tangent_seed = {0.0f, 0.0f, normal.x >= 0.0f ? 1.0f : -1.0f};
        bitangent_seed = {0.0f, -1.0f, 0.0f};
    } else {
        tangent_seed = {normal.z >= 0.0f ? -1.0f : 1.0f, 0.0f, 0.0f};
        bitangent_seed = {0.0f, -1.0f, 0.0f};
    }
    Vector3 tangent = tangent_seed - normal * Vector3DotProduct(tangent_seed, normal);
    tangent = safe_norm(tangent, safe_norm(Vector3CrossProduct({0.0f, 1.0f, 0.0f}, normal), {1.0f, 0.0f, 0.0f}));
    Vector3 bitangent = bitangent_seed - normal * Vector3DotProduct(bitangent_seed, normal);
    bitangent -= tangent * Vector3DotProduct(bitangent, tangent);
    bitangent = safe_norm(bitangent, safe_norm(Vector3CrossProduct(normal, tangent), {0.0f, 0.0f, 1.0f}));
    if (out_tangent) *out_tangent = tangent;
    if (out_bitangent) *out_bitangent = bitangent;
}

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
    // For whole-period chunks only the local coordinate contributes. Reduce it
    // directly instead of performing seven double-precision remainders per mesh.
    const float periods = chunk_size_m / grid_period_meters;
    if (periods == std::trunc(periods)) {
        auto phase = [](float local) {
            return local - std::trunc(local / grid_period_meters) * grid_period_meters;
        };
        return {phase(origin.local.x), phase(origin.local.y), phase(origin.local.z)};
    }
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
