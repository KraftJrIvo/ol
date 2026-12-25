#pragma once

#include "engine/math.h"

namespace ol {

struct Dimension;
struct World;

enum class PortalShape { flat, sphere };

struct PortalFrame {
    WorldPos center{};
    // Columns are the right, up and outward axes in metres. A unit flat
    // aperture spans [-1,1] in XY; the spherical aperture is the unit ball.
    Matrix basis = MatrixIdentity();
};

struct Portal {
    PortalShape shape = PortalShape::flat;
    PortalFrame source{};
    PortalFrame destination{};
    bool enabled = true;
    // Camera-facing iris for portals which unfold as the viewer approaches.
    // Its full physical aperture is visible before the crossing threshold.
    bool distance_animated = false;
    // An animation can constrain the automatic iris during creation or
    // hold it open for a passing object, independent of viewing distance.
    float iris_min = 0.f, iris_max = 1.f;
    // A full cell boundary translates to its opposite edge in the same
    // dimension. The outward axis of each frame points into the cell.
    bool periodic = false;
    u32 build_id = 0;
};

constexpr int portal_max_crossings = 3;
// The aperture reaches its full radius before the transmitted view reaches
// full brightness. Both can be held open by a scene animation.
float portal_iris_openness(const Portal& portal, float local_distance);
float portal_iris_light(const Portal& portal, float local_distance);
bool portal_valid(const Portal& portal);
u32 dimension_add_portal(Dimension* dim, const Portal& portal);
// Opposite faces share one full cell. Frame normals point into the cell.
bool dimension_add_loop(Dimension* dim, WorldPos center, Vector3 size, bool repeat_x, bool repeat_z, u32 owner = 0);
Matrix portal_linear_transform(const Portal& portal);
Vector3 portal_map_vector(const Portal& portal, Vector3 vector);
WorldPos portal_map_position(const Portal& portal, WorldPos point, float source_chunk_size, float destination_chunk_size);
WorldPos portal_map_avatar_feet(const Portal& portal, WorldPos feet, WorldPos mapped_eye,
                                float eye_height, float source_chunk_size, float destination_chunk_size);
const Portal* portal_first_crossing(const Dimension* dim, WorldPos before, WorldPos after, float* fraction = nullptr);

// Each segment is measured in its own dimension. scale converts metres
// along the initial ray to metres along the current, possibly scaled ray.
struct PortalRaySegment {
    WorldPos origin{};
    Vector3 direction{};
    float length = 0;
    float travelled = 0;
    float scale = 1;
};
int portal_ray_segments(const World* world, WorldPos origin, Vector3 direction, float reach,
                        PortalRaySegment (&segments)[portal_max_crossings + 1]);

} // namespace ol
