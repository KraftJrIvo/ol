#pragma once

#include "engine/workshop.h"
#include <span>

namespace ol {

// Immutable views into the same loaded batches the playable room uses.
// Animated devices are sampled in their resting pose for the editor.
struct StructureXPartView {
    const MeshGeometry* geometry;
    const char* name;
    Vector3 center;
    Color color;
    u32 texture;
    float emission, radius;
};
std::vector<StructureXPartView> structure_x_parts(int level, std::span<const std::string> roots);
void structure_x_catalogue(BuildLibrary& library);

} // namespace ol
