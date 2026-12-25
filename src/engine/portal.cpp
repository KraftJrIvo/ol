#include "engine/portal.h"
#include "engine/world.h"

#include <algorithm>
#include <cmath>

namespace ol {

float portal_iris_openness(const Portal& portal, float local_distance) {
    return clampf(2.f * (1.f - local_distance / 5.f), portal.iris_min, portal.iris_max);
}

float portal_iris_light(const Portal& portal, float local_distance) {
    return clampf(1.5f * (1.f - local_distance / 5.f), portal.iris_min, portal.iris_max);
}

// Mirror the contour noise in portal_view.frag for picks in the narrow
// moving band. The 256-cell repeat makes the 1024-second phase wrap seamless.
static float iris_noise(Vector3 p) {
    const int x = int(std::floor(p.x)), y = int(std::floor(p.y)), z = int(std::floor(p.z));
    auto lattice = [](int i, int j, int k) {
        u32 v = (u32(i) & 255u) | ((u32(j) & 255u) << 8) | ((u32(k) & 255u) << 16);
        v = (v ^ (v >> 16)) * 0x7feb352du;
        v = (v ^ (v >> 15)) * 0x846ca68bu;
        return float(v >> 8) / 16777216.f;
    };
    auto smooth = [](float t) { return t*t*(3.f - 2.f*t); };
    const float u = smooth(p.x-x), v = smooth(p.y-y);
    auto layer = [&](int k) {
        return std::lerp(std::lerp(lattice(x,y,k), lattice(x+1,y,k), u),
                         std::lerp(lattice(x,y+1,k), lattice(x+1,y+1,k), u), v);
    };
    return std::lerp(layer(z), layer(z+1), smooth(p.z-z));
}

static bool inside_iris(Vector3 origin, Vector3 direction, float a, float b, float open) {
    const Vector3 impact = origin - direction*(b/a);
    const float distance = Vector3Length(impact);
    if (distance < std::lerp(.05f, 1.f, open)) return true;
    if (distance >= std::lerp(.1f, 1.f, open)) return false;
    const float phase = IsWindowReady() ? static_cast<float>(std::fmod(GetTime(), 1024.0)) : 0.f;
    const Vector3 p = impact * (6.f/distance) + Vector3{.25f,-.5f,.25f}*phase;
    const float n = .7f*iris_noise(p) + .3f*iris_noise(p*2.f + Vector3{13,37,19});
    return distance < std::lerp(.05f + .05f*n*n, 1.f, open);
}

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
    if (portal.periodic && (portal.shape != PortalShape::flat ||
                            portal.source.center.dimension != portal.destination.center.dimension)) return false;
    return frame_valid(portal.source) && frame_valid(portal.destination);
}

u32 dimension_add_portal(Dimension* dim, const Portal& portal) {
    if (!dim || !portal_valid(portal)) return invalid_id;
    const u32 id = static_cast<u32>(dim->portals.size());
    dim->portals.push_back(portal);
    return id;
}

bool dimension_add_loop(Dimension* dim, WorldPos center, Vector3 size, bool repeat_x, bool repeat_z, u32 owner) {
    if (!dim || (!repeat_x && !repeat_z) || !id_valid(center.dimension) ||
        !std::isfinite(Vector3LengthSqr(size)) || size.x < 1 || size.y < 1 || size.z < 1) return false;
    const auto pair = [&](Vector3 normal, float span, float period) {
        const auto edge = [&](float sign) {
            const Vector3 n = normal * sign;
            Matrix b = MatrixIdentity();
            b.m0 = n.z * span * .5f; b.m2 = -n.x * span * .5f;
            b.m5 = size.y * .5f;
            b.m8 = n.x; b.m10 = n.z;
            return PortalFrame{worldpos_offset(center, n * (-.5f * period), dim->chunk_size_m), b};
        };
        Portal p{PortalShape::flat,edge(1),edge(-1)};
        p.periodic = true;
        p.build_id = owner;
        dimension_add_portal(dim,p);
        std::swap(p.source,p.destination);
        dimension_add_portal(dim,p);
    };
    if (repeat_x) pair({1,0,0},size.z,size.x);
    if (repeat_z) pair({0,0,1},size.x,size.z);
    return true;
}

Matrix portal_linear_transform(const Portal& portal) {
    if (portal.periodic) return MatrixIdentity();
    Matrix map = MatrixInvert(portal.source.basis);
    if (portal.shape == PortalShape::flat) map = MatrixMultiply(map, MatrixScale(-1, 1, -1));
    return MatrixMultiply(map, portal.destination.basis);
}

Vector3 portal_map_vector(const Portal& portal, Vector3 vector) {
    return Vector3Transform(vector, portal_linear_transform(portal));
}

WorldPos portal_map_position(const Portal& portal, WorldPos point, float source_chunk_size, float destination_chunk_size) {
    if (portal.periodic) {
        const Vector3 offset = world_delta_meters(portal.destination.center, portal.source.center, source_chunk_size);
        return worldpos_offset(point, offset, source_chunk_size);
    }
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

static const Portal* first_crossing(const Dimension* dim, WorldPos before, WorldPos after,
                                    float* fraction, const WorldPos* viewer) {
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
            // Periodic frames face into the cell. A diagonal exit can start
            // the next segment exactly on the other seam, within a few ULPs
            // of its corner. Accept only outward movement at that boundary.
            const float margin = portal.periodic ? 1e-5f : 0.f;
            if (portal.periodic) {
                if (direction.z >= 0 || origin.z < -margin) continue;
                t = std::max(0.f, t);
            }
            if (std::abs(origin.x+t*direction.x) > 1+margin || std::abs(origin.y+t*direction.y) > 1+margin) continue;
        } else {
            // Enter the sphere only. The mapped traveller starts on or inside
            // the exit shell and can leave it without an immediate return.
            const float a = Vector3LengthSqr(direction);
            const float b = Vector3DotProduct(origin, direction);
            const float c = Vector3LengthSqr(origin)-1.0f;
            const float discriminant = b*b-a*c;
            if (a == 0 || b >= 0 || c <= 0 || discriminant <= 0) continue;
            t = c / (-b + std::sqrt(discriminant));
            if (viewer && portal.distance_animated && t <= best) {
                // Mask a pick with the same animated silhouette as
                // portal_view.frag. Once admitted, use the physical shell
                // for the destination clip and the remaining interaction reach.
                const auto eye = world_delta_meters(*viewer, portal.source.center, dim->chunk_size_m);
                const float open = portal_iris_openness(portal, Vector3Length(Vector3Transform(eye, inverse)));
                if (open < 1.f && !inside_iris(origin, direction, a, b, open)) continue;
            }
        }
        if ((t > 0 || (portal.periodic && t == 0)) && t <= best && (!nearest || t < best)) {
            nearest = &portal;
            best = t;
        }
    }
    if (nearest && fraction) *fraction = best;
    return nearest;
}

const Portal* portal_first_crossing(const Dimension* dim, WorldPos before, WorldPos after, float* fraction) {
    return first_crossing(dim, before, after, fraction, nullptr);
}

int portal_ray_segments(const World* world, WorldPos origin, Vector3 direction, float reach,
                        PortalRaySegment (&segments)[portal_max_crossings + 1]) {
    if (!world || !std::isfinite(reach) || reach <= 0 || Vector3LengthSqr(direction) < 1e-12f) return 0;
    direction = Vector3Normalize(direction);
    WorldPos viewer = origin;
    float scale = 1, travelled = 0;
    int count = 0;
    while (const Dimension* dim = world_get_dimension(world, origin.dimension)) {
        const float remaining = (reach - travelled) * scale;
        const WorldPos end = worldpos_offset(origin, direction * remaining, dim->chunk_size_m);
        float fraction = 1;
        const Portal* gate = first_crossing(dim, origin, end, &fraction, &viewer);
        const float length = fraction * remaining;
        segments[count++] = {origin, direction, length, travelled, scale};
        if (!gate || count > portal_max_crossings) break;
        const Dimension* next = world_get_dimension(world, gate->destination.center.dimension);
        if (!next) break;
        const auto intersection = worldpos_offset(origin, direction * length, dim->chunk_size_m);
        viewer = portal_map_position(*gate, viewer, dim->chunk_size_m, next->chunk_size_m);
        origin = portal_map_position(*gate, intersection, dim->chunk_size_m, next->chunk_size_m);
        travelled += length / scale;
        // A wrap has unit scale and an inward-facing exit. Do not step
        // past another coincident boundary at a corner.
        if (gate->periodic) {
            if (travelled >= reach) break;
            continue;
        }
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
