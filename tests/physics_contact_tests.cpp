#include "engine/player_controller.h"

#include <cmath>
#include <cstdio>
#include <memory>

namespace {
using namespace ol;
constexpr float tick = 1.f / 60;

struct Scene {
    std::unique_ptr<World> world = std::make_unique<World>();
    u32 id;
    Dimension* dim;
    WorldPos origin;
    Scene() {
        world_init(world.get());
        id = world_add_dimension(world.get(), "contact", 16, 16);
        dim = world_get_dimension(world.get(),id);
        origin = {id,{1000000,-1000000,1000000},{.1f,.2f,.1f}};
    }
    WorldPos at(Vector3 v) const { return worldpos_offset(origin,v,16); }
    Vector3 relative(WorldPos p) const { return world_delta_meters(p,origin,16); }
    PointMass& ball(Vector3 place, Vector3 speed, float radius = .1f) {
        PointMass m{};
        m.pos = at(place);
        m.radius = radius;
        physics_set_mass_velocity(&m,speed,16,tick/dim->physics.substeps);
        return *arena_get(&dim->physics.masses,physics_add_point_mass(&dim->physics,m));
    }
    u32 box(Vector3 place, Vector3 half, float yaw = 0) {
        BoxCollider b{};
        b.pos = at(place);
        b.half = half;
        b.axis_aligned = yaw == 0;
        b.rotation = QuaternionFromAxisAngle({0,1,0},yaw);
        return physics_add_box(&dim->physics,b);
    }
};

bool check(bool ok, const char* message) {
    if (!ok) std::fprintf(stderr,"FAIL %s\n",message);
    return ok;
}

bool fast_contact(float angle) {
    Scene s;
    auto& physics = s.dim->physics;
    physics.gravity = {};
    physics.substeps = 1;
    const auto normal = Vector3RotateByQuaternion({0,0,1},QuaternionFromAxisAngle({0,1,0},angle));
    s.box(-normal*.5f,{1,1,.01f},angle); // The farther barrier is inserted first.
    s.box({},{1,1,.01f},angle);
    auto& incoming = s.ball(normal,-normal*140.f);
    auto& miss = s.ball(normal+Vector3{0,1.11f,0},-normal*140.f);
    physics_step(s.dim,tick);
    return check(std::abs(Vector3DotProduct(s.relative(incoming.pos),normal)-.11f)<.001f &&
                 Vector3Length(physics_mass_velocity(&incoming,16,tick))<.01f,
                 "A fast ball stops at the first thin wall without tunnelling or gaining speed") &&
           check(Vector3DotProduct(s.relative(miss.pos),normal)<-1.f,"Empty space above the wall stays clear");
}

bool edited_support() {
    Scene s;
    const auto floor = s.box({0,-.5f,0},{2,.5f,2});
    const auto wall = s.box({4,1,0},{.1f,1,2});
    auto& prop = s.ball({0,.25f,0},{},.25f);
    for (int i=0;i<60;++i) physics_step_world(s.world.get(),invalid_id,tick,nullptr,nullptr);
    if (!check(prop.touched_ground,"An unattended prop settles before a remote edit")) return false;
    auto& physics = s.dim->physics;
    auto support = *arena_get(&physics.boxes,floor);
    support.pos = s.at({10,-.5f,0});
    if (!physics_update_box(&physics,floor,support)) return false;
    physics_step_world(s.world.get(),invalid_id,tick,nullptr,nullptr);
    if (!check(s.relative(prop.pos).y<.249f && !prop.touched_ground,"Moving a floor wakes resting remote props")) return false;
    if (!physics_remove_box(&physics,floor)) return false;
    const BoxQuery survivors(s.dim,s.at({4,0,0}),.5f);
    return check(survivors.end()-survivors.begin()==1 && arena_id_at_slot(&physics.boxes,*survivors.begin())==wall,
                 "Collider swap removal preserves the remaining box in the index");
}

bool link_patch() {
    Scene s;
    auto& physics = s.dim->physics;
    physics.gravity = {};
    physics.substeps = 1;
    s.box({-1.5f,-.01f,0},{.05f,.01f,.05f});
    auto& a = s.ball({-2,.25f,0},{0,-50,0});
    auto& b = s.ball({2,.25f,0},{0,-50,0});
    a.collideable = b.collideable = false;
    Link link{};
    link.a = arena_id_at_slot(&physics.masses,0);
    link.b = arena_id_at_slot(&physics.masses,1);
    link.rest_length = 4;
    link.collideable = true;
    link.radius = .1f;
    physics_add_link(&physics,link);
    physics_step(s.dim,tick);
    const auto p = Vector3Lerp(s.relative(a.pos),s.relative(b.pos),.125f);
    return check(p.y > .095f && a.touched_ground,"The entire moving link collides between its endpoints");
}

bool rotated_wall() {
    Scene s;
    constexpr float angle = .63f;
    const auto rotation = QuaternionFromAxisAngle({0,1,0},angle);
    s.box({0,-.5f,0},{12,.5f,12});
    s.box({0,2,0},{4,2,.05f},angle);
    const auto start = s.at(Vector3RotateByQuaternion({0,0,2},rotation));
    const auto id = dimension_add_player(s.dim,"walker",WHITE,start,true);
    auto* player = arena_get(&s.dim->players,id);
    player->yaw = -angle;
    PlayerControllerInput input{};
    input.move.y = 1;
    input.sprint = true;
    for (int i=0; i<60; ++i) player_controller_step(s.dim,player,input,tick);
    const auto point = Vector3RotateByQuaternion(s.relative(player_feet_pos(s.dim,player)),QuaternionInvert(rotation));
    if (!check(player->on_ground && std::abs(point.z-.40f)<.002f && std::abs(point.x)<.003f,
               "Sprinting into a tall rotated wall stops without sideways ejection")) return false;
    s.box({0,1.15f,0},{2,.05f,2},angle);
    return check(player_can_use_height(s.dim,player,start,player_crouch_height_m) &&
                 !player_can_use_height(s.dim,player,start,player_stand_height_m),
                 "A rotated ceiling blocks standing while allowing a crouch");
}

bool impulses() {
    Scene s;
    auto& physics = s.dim->physics;
    physics.gravity = {};
    auto& ball = s.ball({0,1,0},{});
    physics_apply_acceleration(&ball,{12,0,0});
    physics_step(s.dim,tick);
    physics_step(s.dim,tick);
    if (!check(std::abs(physics_mass_velocity(&ball,16,tick/4).x-.2f)<.001f,
               "External acceleration spans the whole tick and clears afterwards")) return false;
    auto& other = s.ball(s.relative(ball.pos),{});
    ball.prev = ball.pos;
    physics_step(s.dim,tick);
    const float separation = Vector3Length(world_delta_meters(ball.pos,other.pos,16));
    return check(std::abs(separation-.2f)<.002f,
                 "Coincident props separate without an artificial launch impulse");
}

bool disabled_door() {
    Scene s;
    auto& physics = s.dim->physics;
    s.box({0,-.5f,0},{6,.5f,6});
    const auto door = s.box({0,1,0},{2,1,.08f});
    const auto start = s.at({0,0,1});
    const auto id = dimension_add_player(s.dim,"walker",WHITE,start,true);
    auto* player = arena_get(&s.dim->players,id);
    const auto center = s.at({});
    if (!check(!player_can_use_height(s.dim,player,center,player_stand_height_m),
               "A closed door prevents standing in the opening")) return false;
    auto opened = *arena_get(&physics.boxes,door);
    opened.filter.mask = 0;
    if (!physics_update_box(&physics,door,opened)) return false;
    if (!check(player_can_use_height(s.dim,player,center,player_stand_height_m),
               "Disabling a door removes the headroom obstruction immediately")) return false;
    PlayerControllerInput input{};
    input.move.y = 1;
    for (int i=0;i<32;++i) player_controller_step(s.dim,player,input,tick);
    if (!check(s.relative(player_feet_pos(s.dim,player)).z < -.45f,
               "The player walks through a disabled door")) return false;
    player_sync_masses_to_pose(s.dim,player,s.at({0,0,.04f}));
    player->velocity = {};
    opened.filter.mask = ~u32(0);
    if (!physics_update_box(&physics,door,opened)) return false;
    player_controller_step(s.dim,player,{},tick);
    const auto after = player_feet_pos(s.dim,player);
    return check(player_can_use_height(s.dim,player,after,player_stand_height_m) &&
                 std::abs(s.relative(after).z - .43f) < .002f,
                 "A door closing around the player pushes them clear to the nearer side");
}

bool fast_pairs(float bounce) {
    Scene s;
    auto& physics = s.dim->physics;
    physics.gravity = {};
    physics.substeps = 1;
    auto& a = s.ball({-1,0,0},{120,0,0});
    auto& b = s.ball({1,0,0},{-120,0,0});
    a.bounce = b.bounce = bounce;
    auto& c = s.ball({-1.8f,0,10},{},2);
    auto& d = s.ball({1.8f,0,10},{},2);
    // Exercise the spatial hash with both long sweeps and oversized bodies.
    for (int i=0; i<18; ++i) s.ball({2.f*i,0,20},{});
    physics_step(s.dim,tick);
    const float distance = .1f + 1.1f*bounce;
    return check(std::abs(s.relative(a.pos).x+distance)<.001f &&
                 std::abs(s.relative(b.pos).x-distance)<.001f &&
                 std::abs(physics_mass_velocity(&a,16,tick).x + 120*bounce)<.01f,
                 "Two crossing balls collide once and keep the correct outgoing velocities") &&
           check(std::abs(s.relative(d.pos).x - s.relative(c.pos).x - 4.f)<.002f,
                 "The spatial hash catches bodies wider than a default cell");
}

bool stacked_bodies() {
    Scene s;
    const auto floor = s.box({0,-.5f,0},{3,.5f,3});
    // Reverse the support order deliberately. This also exercises the hash.
    for (int i=19;i>=0;--i) s.ball({0,.25f+i*.5f,0},{},.25f);
    const auto& top = s.dim->physics.masses.data[0];
    const auto& bottom = s.dim->physics.masses.data[19];
    for (int i=0;i<180;++i) physics_step(s.dim,tick);
    if (!check(std::abs(s.relative(top.pos).y - 9.75f) < .001f &&
               std::abs(s.relative(bottom.pos).y - .25f) < .001f &&
               std::abs(physics_mass_velocity(&top,16,tick/4).y) < .001f,
               "Resting stacks hold their height without accumulating downward velocity")) return false;
    physics_remove_box(&s.dim->physics,floor);
    physics_step_world(s.world.get(),invalid_id,tick,nullptr,nullptr);
    return check(s.relative(top.pos).y < 9.749f && !top.touched_ground,
                 "Removing a floor wakes the entire stack");
}
}

int main() {
    bool ok = fast_contact(0);
    ok &= fast_contact(.65f);
    ok &= edited_support();
    ok &= link_patch();
    ok &= rotated_wall();
    ok &= impulses();
    ok &= disabled_door();
    ok &= fast_pairs(0);
    ok &= fast_pairs(1);
    ok &= stacked_bodies();
    return ok ? 0 : 1;
}
