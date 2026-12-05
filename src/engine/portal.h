#pragma once

#include "engine/math.h"

namespace ol {

struct Dimension;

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
};

constexpr int portal_max_crossings = 3;
bool portal_valid(const Portal& portal);
u32 dimension_add_portal(Dimension* dim, const Portal& portal);
Matrix portal_linear_transform(const Portal& portal);
Vector3 portal_map_vector(const Portal& portal, Vector3 vector);
WorldPos portal_map_position(const Portal& portal, WorldPos point, float source_chunk_size, float destination_chunk_size);
const Portal* portal_first_crossing(const Dimension* dim, WorldPos before, WorldPos after, float* fraction = nullptr);

} // namespace ol
