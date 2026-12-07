#include "engine/portal.h"
#include "engine/world.h"

#include <cmath>

namespace ol {

static bool frame_valid(const PortalFrame& frame) {
    if (!id_valid(frame.center.dimension)) return false;
    const Matrix& m = frame.basis;
    const float axes[] = {m.m0,m.m1,m.m2,m.m4,m.m5,m.m6,m.m8,m.m9,m.m10,
                          frame.center.local.x,frame.center.local.y,frame.center.local.z};
    for (float v : axes) if (!std::isfinite(v)) return false;
    const float determinant = MatrixDeterminant(m);
    return m.m3 == 0 && m.m7 == 0 && m.m11 == 0 && m.m15 == 1 &&
           m.m12 == 0 && m.m13 == 0 && m.m14 == 0 &&
           std::isfinite(determinant) && std::abs(determinant) > 1e-9f;
}

bool portal_valid(const Portal& portal) {
    return frame_valid(portal.source) && frame_valid(portal.destination);
}

u32 dimension_add_portal(Dimension* dim, const Portal& portal) {
    if (!dim || !portal_valid(portal)) return invalid_id;
    const u32 id = static_cast<u32>(dim->portals.size());
    dim->portals.push_back(portal);
    return id;
}

Matrix portal_linear_transform(const Portal& portal) {
    Matrix map = MatrixInvert(portal.source.basis);
    if (portal.shape == PortalShape::flat) map = MatrixMultiply(map, MatrixScale(-1, 1, -1));
    return MatrixMultiply(map, portal.destination.basis);
}

Vector3 portal_map_vector(const Portal& portal, Vector3 vector) {
    return Vector3Transform(vector, portal_linear_transform(portal));
}

WorldPos portal_map_position(const Portal& portal, WorldPos point, float source_chunk_size, float destination_chunk_size) {
    const Vector3 delta = world_delta_meters(point, portal.source.center, source_chunk_size);
    return worldpos_offset(portal.destination.center, portal_map_vector(portal, delta), destination_chunk_size);
}

WorldPos portal_map_avatar_feet(const Portal& portal, WorldPos feet, WorldPos mapped_eye,
                                float eye_height, float source_chunk_size, float destination_chunk_size) {
    // An upright avatar keeps its physical height through a scaled doorway.
    // When gravity changes relative to the aperture, preserve the mapped eye.
    if (safe_norm(portal_map_vector(portal, {0,1,0})).y > .9999f)
        return portal_map_position(portal, feet, source_chunk_size, destination_chunk_size);
    return worldpos_offset(mapped_eye, {0,-eye_height,0}, destination_chunk_size);
}

const Portal* portal_first_crossing(const Dimension* dim, WorldPos before, WorldPos after, float* fraction) {
    if (!dim || before.dimension != after.dimension) return nullptr;
    const Vector3 step = world_delta_meters(after, before, dim->chunk_size_m);
    const Portal* nearest = nullptr;
    float best = 1.0f;
    for (const Portal& portal : dim->portals) {
        if (!portal.enabled || portal.source.center.dimension != before.dimension || !portal_valid(portal)) continue;
        const Matrix inverse = MatrixInvert(portal.source.basis);
        const Vector3 origin = Vector3Transform(world_delta_meters(before, portal.source.center, dim->chunk_size_m), inverse);
        const Vector3 direction = Vector3Transform(step, inverse);
        float t;
        if (portal.shape == PortalShape::flat) {
            if (std::abs(direction.z) < 1e-8f) continue;
            t = -origin.z / direction.z;
            if (std::abs(origin.x+t*direction.x) > 1 || std::abs(origin.y+t*direction.y) > 1) continue;
        } else {
            // Enter the sphere only. The mapped traveller starts on or inside
            // the exit shell and can leave it without an immediate return.
            const float a = Vector3LengthSqr(direction);
            const float b = Vector3DotProduct(origin, direction);
            const float c = Vector3LengthSqr(origin)-1.0f;
            const float discriminant = b*b-a*c;
            if (a == 0 || b >= 0 || c <= 0 || discriminant <= 0) continue;
            t = c / (-b + std::sqrt(discriminant));
        }
        if (t > 0 && t <= best && (!nearest || t < best)) {
            nearest = &portal;
            best = t;
        }
    }
    if (nearest && fraction) *fraction = best;
    return nearest;
}

int portal_ray_segments(const World* world, WorldPos origin, Vector3 direction, float reach,
                        PortalRaySegment (&segments)[portal_max_crossings + 1]) {
    if (!world || !std::isfinite(reach) || reach <= 0 || Vector3LengthSqr(direction) < 1e-12f) return 0;
    direction = Vector3Normalize(direction);
    float scale = 1, travelled = 0;
    int count = 0;
    while (const Dimension* dim = world_get_dimension(world, origin.dimension)) {
        const float remaining = (reach - travelled) * scale;
        const WorldPos end = worldpos_offset(origin, direction * remaining, dim->chunk_size_m);
        float fraction = 1;
        const Portal* gate = portal_first_crossing(dim, origin, end, &fraction);
        const float length = fraction * remaining;
        segments[count++] = {origin, direction, length, travelled, scale};
        if (!gate || count > portal_max_crossings) break;
        const Dimension* next = world_get_dimension(world, gate->destination.center.dimension);
        if (!next) break;
        const auto intersection = worldpos_offset(origin, direction * length, dim->chunk_size_m);
        origin = portal_map_position(*gate, intersection, dim->chunk_size_m, next->chunk_size_m);
        travelled += length / scale;
        const Vector3 mapped = portal_map_vector(*gate, direction);
        const float stretch = Vector3Length(mapped);
        if (stretch < 1e-8f) break;
        direction = mapped / stretch;
        scale *= stretch;
        constexpr float separation = .0002f;
        if ((reach - travelled) * scale <= separation) break;
        origin = worldpos_offset(origin, direction * separation, next->chunk_size_m);
        travelled += separation / scale;
    }
    return count;
}

} // namespace ol
