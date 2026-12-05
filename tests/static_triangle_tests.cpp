#include "engine/player_controller.h"

#include <cmath>
#include <cstdio>
#include <memory>

namespace {
using namespace ol;

bool expect(bool condition, const char* message) {
    if (!condition) std::fprintf(stderr,"FAIL: %s\n",message);
    return condition;
}

bool test_controller() {
    auto world=std::make_unique<World>();
    world_init(world.get());
    const u32 id=world_add_dimension(world.get(),"triangular ramp",16,64);
    auto* dim=world_get_dimension(world.get(),id);
    const WorldPos origin{id,{1000000,-1000000,1000000},{8,8,8}};
    const Vector3 a{-2,0,2}, b{2,0,2}, c{2,1,-2}, d{-2,1,-2};
    dimension_add_static_triangle(dim,origin,a,b,c);
    dimension_add_static_triangle(dim,origin,d,c,a); // Opposite winding on the same ramp.
    const auto player_id=dimension_add_player(dim,"walker",WHITE,worldpos_offset(origin,{0,2,1.2f},16),true);
    auto* player=arena_get(&dim->players,player_id);
    for (int i=0;i<90;++i) player_controller_step(dim,player,{},1.0f/60);
    const Vector3 before=world_delta_meters(player_feet_pos(dim,player),origin,16);
    bool ok=expect(player->on_ground && std::abs(before.y-.20f)<.04f, "Player lands on the authored ramp at distant chunk coordinates");
    PlayerControllerInput fwd{}; fwd.move={0,1};
    for (int i=0;i<18;++i) player_controller_step(dim,player,fwd,1.0f/60);
    const Vector3 after=world_delta_meters(player_feet_pos(dim,player),origin,16);
    ok=expect(player->on_ground && after.z<before.z-.95f && after.y>before.y+.22f,
        "Player walks up a two-sided triangulated slope across its internal edge") && ok;
    const WorldPos feet=player_feet_pos(dim,player);
    dimension_add_static_triangle(dim,feet,{-2,1.08f,-2},{-2,1.08f,2},{2,1.08f,2});
    dimension_add_static_triangle(dim,feet,{-2,1.08f,-2},{2,1.08f,-2},{2,1.08f,2});
    return expect(player_can_use_height(dim,player,feet,player_crouch_height_m) &&
        !player_can_use_height(dim,player,feet,player_stand_height_m),
        "Overhead triangle mesh permits crouching while blocking standing") && ok;
}

bool test_sweep_and_dynamics() {
    auto world=std::make_unique<World>();
    world_init(world.get());
    const u32 id=world_add_dimension(world.get(),"thin geometry",16,64);
    auto* dim=world_get_dimension(world.get(),id);
    const WorldPos origin=make_world_pos(id,{},16);
    dimension_add_static_triangle(dim,origin,{-2,-2,0},{2,-2,0},{-2,2,0});
    bool ok=true;
    for (float sign:{-1.f,1.f}) {
        const Vector3 p{-1,-1,2*sign}, d{0,0,-4*sign};
        TriangleContact hit{};
        ok=expect(physics_sweep_static_triangles(dim,origin,p,p,d,d,.2f,&hit) &&
            std::fabs(hit.time-.45f)<.001f && hit.normal.z*sign>.99f,"Fast sphere meets either side of a thin face") && ok;
        const Vector3 outside{1.6f,1.6f,2*sign};
        ok=expect(!physics_sweep_static_triangles(dim,origin,outside,outside,d,d,.2f,&hit),
            "The triangle's empty half stays traversable") && ok;
    }
    dim->physics.gravity={}; dim->physics.substeps=1; dim->physics.solver_iterations=4;
    PointMass mass{}; mass.radius=.2f; mass.pos=make_world_pos(id,{-1,-1,1},16);
    mass.prev=make_world_pos(id,{-1,-1,4},16);
    const u32 ball_id=physics_add_point_mass(&dim->physics,mass);
    physics_step(dim,1.0f/60);
    const auto* ball=arena_get(&dim->physics.masses,ball_id);
    ok=expect(std::abs(world_delta_meters(ball->pos,origin,16).z-.2f)<.002f,
        "A fast Verlet point mass stops on the mesh surface") && ok;

    // A small patch touches the link at 12.5% of its length, between sampled endpoints.
    dimension_add_static_triangle(dim,origin,{-1.7f,0,4.7f},{-1.3f,0,4.7f},{-1.5f,0,5.3f});
    PointMass end{}; end.collideable=false; end.pos=make_world_pos(id,{-2,.20f,5},16);
    const u32 a=physics_add_point_mass(&dim->physics,end);
    end.pos=make_world_pos(id,{2,.20f,5},16);
    const u32 b=physics_add_point_mass(&dim->physics,end);
    Link link{}; link.a=a; link.b=b; link.rest_length=4; link.collideable=true; link.radius=.32f;
    physics_add_link(&dim->physics,link);
    physics_step(dim,1.0f/60);
    const Vector3 pa=world_delta_meters(arena_get(&dim->physics.masses,a)->pos,origin,16);
    const Vector3 pb=world_delta_meters(arena_get(&dim->physics.masses,b)->pos,origin,16);
    return expect((pa*.875f+pb*.125f).y>.315f,"The interior of a Verlet link collides with a narrow triangle") && ok;
}
}

int main() {
    return test_controller() && test_sweep_and_dynamics() ? 0 : 1;
}
