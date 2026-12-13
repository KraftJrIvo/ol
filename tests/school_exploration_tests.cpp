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

float surface_distance(const ol::Dimension* dim,ol::u32 id,Vector3 eye,Vector3 direction) {
    float nearest=1000;
    for (ol::u32 i=0;i<dim->meshes.count;++i) {
        const auto& mesh=dim->meshes.data[i];
        const auto* shape=ol::arena_get(&dim->geometries,mesh.geometry);
        const Vector3 origin=ol::world_delta_meters(mesh.origin,ol::make_world_pos(id,{},dim->chunk_size_m),dim->chunk_size_m);
        for (ol::u32 j=0;j<shape->triangle_count;++j) {
            const auto& t=shape->triangles[j];
            const auto hit=GetRayCollisionTriangle({eye,direction},Vector3Add(origin,shape->vertices[t.a]),
                Vector3Add(origin,shape->vertices[t.b]),Vector3Add(origin,shape->vertices[t.c]));
            if (hit.hit) nearest=std::min(nearest,hit.distance);
        }
    }
    return nearest;
}

bool authored_features(const ol::Dimension* dim,ol::u32 id,int area) {
    std::array<int,28> count{};
    for (ol::u32 i=0;i<dim->sprites.count;++i) {
        const auto& sprite=dim->sprites.data[i];
        if (sprite.texture_id<400 || sprite.texture_id>=400+count.size()) return false;
        const auto texture=sprite.texture_id-400;
        ++count[texture];
        const bool wall_mounted = texture==12 || texture==13;
        if (sprite.billboard!=(wall_mounted || texture>=24 ? ol::billboard_none : ol::billboard_vertical)) return false;
        if (wall_mounted) {
            const auto p=ol::world_delta_meters(sprite.origin,ol::make_world_pos(id,{},dim->chunk_size_m),dim->chunk_size_m);
            if (std::abs(std::abs(p.x)-3.982f)>.01f || std::abs(sprite.se3.m0)>.001f) return false;
        }
        if (texture==20 || texture==21) {
            const Vector3 center=ol::world_delta_meters(sprite.origin,ol::make_world_pos(id,{},dim->chunk_size_m),dim->chunk_size_m);
            const float x=texture==20 ? 3.2f : 8.8f, z=texture==20 ? -8.8f : -4.f;
            if (std::abs(center.x-x)>.01f || std::abs(center.y-2.4f)>.01f || std::abs(center.z-z)>.01f ||
                sprite.paint_height!=48 || std::abs(sprite.size.y*77/dim->pixels_per_meter-4.8f)>.01f) return false;
        }
    }
    if (area==0) {
        // The original broad 2D bed footprint must leave a clear aisle down
        // the middle of the bedroom, with the mattress against the side wall.
        return count[0]==1 && count[1]==3 && count[2]==4 && !dim->punctual_lights.empty() &&
            std::abs(surface_distance(dim,id,{0,1.55f,5.6f},{0,-1,0})-1.55f)<.01f &&
            std::abs(surface_distance(dim,id,{-3,1.55f,5.6f},{0,-1,0})-1.05f)<.01f &&
            std::abs(surface_distance(dim,id,{0,1.55f,7.8f},{-1,0,0})-4.0f)<.01f &&
            std::abs(surface_distance(dim,id,{0,.5f,0},{0,1,0})-2.15f)<.05f;
    }
    if (area==1) {
        // The landing must hide the exterior of the starting room. Looking
        // back, the middle pier should split two fully open apertures.
        const Vector3 north{0,0,-1};
        return surface_distance(dim,id,{-4.8f,1.55f,-27},{0,0,1})<7.0f &&
            surface_distance(dim,id,{-5.6f,1.55f,-29},north)<1.5f &&
            surface_distance(dim,id,{-6.4f,1.55f,-29},north)>2.0f &&
            surface_distance(dim,id,{-4.8f,1.55f,-29},north)>2.0f;
    }
    if (area==2) return count[6]==8 && count[7]==15 &&
        std::abs(surface_distance(dim,id,{-0.7f,2,-8.8f},{0,-1,0})-2)<.01f;
    if (area==3) {
        // The footprint behind the blue case used to become a tall grey block.
        return count[20]==1 && count[21]==1 && count[22]==2 && count[23]==1 && count[24]+count[27]==3 &&
            std::abs(surface_distance(dim,id,{7.2f,2,-13.f},{0,-1,0})-2)<.01f;
    }
    if (area==4) {
        // The Isle gate faces a projecting window. The lane beside the
        // building must remain clear for the route to the fenced meadow.
        const auto pane=surface_distance(dim,id,{-4.8f,1.55f,5},{0,0,-1});
        return count[18]==1 && count[19]==1 && count[25]==50 && count[26]==1 &&
            pane>4.f && pane<4.16f &&
            surface_distance(dim,id,{-1,1.55f,2},{0,0,-1})>15.f;
    }
    return true;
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
        if (!authored_features(dim,ids[area],area)) {
            std::fprintf(stderr,"Incorrect imported artwork, wall or ceiling in %s\n",school_world_name(area));
            return 1;
        }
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
            const bool repeats=area==2 || area==3;
            if (!dest || !portal_valid(portal) || portal.periodic!=repeats) return 1;
            const auto center=world_delta_meters(portal.destination.center,{},dim->chunk_size_m);
            if (!floor_support(dest,portal.destination.center,repeats ? -center.y : -1.12f)) return 1;
            if (repeats) {
                // The full 15- or 16-tile edge is visible above low walls,
                // including the 4.8 m tall arch and cactus in the next copy.
                const auto& m=portal.destination.basis;
                const float period=area==2 ? 24.f : 25.6f;
                const auto span=world_delta_meters(portal.destination.center,portal.source.center,16);
                if (dest!=dim || std::abs(Vector3Length(span)-period)>.001f ||
                    std::abs(2.f*Vector3Length({m.m0,m.m1,m.m2})-period)>.001f ||
                    center.y+m.m5<4.8f || center.y-m.m5>0.f) return 1;
            }
            const WorldPos mapped=portal_map_position(portal,portal.source.center,16,16);
            if (Vector3Length(world_delta_meters(mapped,portal.destination.center,16))>.001f) return 1;
        }
    }
    // A corner belongs to both boundaries. Neither a paint ray nor an
    // unconstrained object may lose the second wrap to a separation offset.
    auto* white=world_get_dimension(world.get(),ids[3]);
    const auto pos=[&](float x,float z){return make_world_pos(ids[3],{x,1,z},16);};
    const auto start=pos(15.1f,7.1f);
    PortalRaySegment segments[portal_max_crossings+1];
    const int n=portal_ray_segments(world.get(),start,{1,0,1},1,segments);
    if (n!=3 || Vector3Length(world_delta_meters(segments[2].origin,pos(-10.4f,-18.4f),16))>.001f ||
        std::abs(segments[2].travelled+segments[2].length-1)>.001f) return 1;
    PointMass body{};
    body.pos=start;
    body.radius=.05f;
    const float dt=1.f/60;
    const float substep=dt/white->physics.substeps;
    physics_set_mass_velocity(&body,{12,0,12},16,substep);
    const auto object=physics_add_point_mass(&white->physics,body);
    physics_step_world(world.get(),ids[3],dt,nullptr,nullptr);
    const auto* landed=arena_get(&white->physics.masses,object);
    if (!landed) return 1;
    const auto error=world_delta_meters(landed->pos,pos(-10.3f,-18.3f),16);
    const auto speed=physics_mass_velocity(landed,16,substep);
    if (std::abs(error.x)>.001f || std::abs(error.z)>.001f ||
        std::abs(speed.x-12)>.01f || std::abs(speed.z-12)>.01f) return 1;
    std::puts("School exploration: five authored areas, seventeen rooms and all doorway destinations verified.");
    return 0;
}
