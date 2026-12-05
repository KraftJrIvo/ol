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

} // namespace ol
