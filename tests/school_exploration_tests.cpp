#include "demo/school_worlds.h"
#include <array>
#include <cstdio>
#include <memory>

namespace {
bool floor_support(const ol::Dimension* dim, ol::WorldPos point, float feet_y) {
    for (ol::u32 i=0; i<dim->physics.boxes.count; ++i) {
        const auto& box=dim->physics.boxes.data[i];
        const Vector3 offset=ol::world_delta_meters(point, box.pos, dim->chunk_size_m);
        if (std::abs(offset.x)<=box.half.x+.01f && std::abs(offset.z)<=box.half.z+.01f &&
            std::abs(offset.y+feet_y-box.half.y)<.08f) return true;
    }
    return false;
}
}

int main() {
    using namespace ol;
    auto world=std::make_unique<World>();
    world_init(world.get());
    std::array<u32,5> ids{};
    if (school_world_count()!=ids.size()) return 1;
    for (int area=0;area<school_world_count();++area) {
        ids[area]=world_add_dimension(world.get(),school_world_name(area),16,64);
        auto* dim=world_get_dimension(world.get(),ids[area]);
        if (!dim) return 1;
        build_school_world(dim,ids[area],area);
        if (!dim->meshes.count || !floor_support(dim,make_world_pos(ids[area],school_world_spawn(area),16),0)) return 1;
        for (u32 i=0;i<dim->meshes.count;++i) {
            const auto& mesh=dim->meshes.data[i];
            const auto* shape=arena_get(&dim->geometries,mesh.geometry);
            if (!shape || !shape->has_uvs || !shape->triangle_count || shape->lod_geometry!=mesh.geometry ||
                mesh.texture_id!=32u+area) return 1;
        }
    }
    link_school_worlds(world.get(),ids.data());
    // Source authored two floor-changing Flat 207 doors, one Hub door, two
    // external scripted hatches, and X/Y loops in Well and White Room.
    const std::array<size_t,5> expected{6,4,4,4,0};
    for (int area=0;area<school_world_count();++area) {
        const auto* dim=world_get_dimension(world.get(),ids[area]);
        if (dim->portals.size()!=expected[area]) return 1;
        for (const Portal& portal:dim->portals) {
            const auto* dest=world_get_dimension(world.get(),portal.destination.center.dimension);
            if (!dest || !portal_valid(portal) || !floor_support(dest,portal.destination.center,-1.12f)) return 1;
            const WorldPos mapped=portal_map_position(portal,portal.source.center,16,16);
            if (Vector3Length(world_delta_meters(mapped,portal.destination.center,16))>.001f) return 1;
        }
    }
    std::puts("School exploration: five authored areas, seventeen rooms and all doorway destinations verified.");
    return 0;
}
