#include "engine/physics.h"

#include "engine/world.h"

#include <algorithm>
#include <cmath>

namespace ol {

static u64 hash_cell(PhysicsCell c) {
    u64 x = static_cast<u64>(c.x) * 0x9E3779B185EBCA87ull;
    u64 y = static_cast<u64>(c.y) * 0xC2B2AE3D27D4EB4Full;
    u64 z = static_cast<u64>(c.z) * 0x165667B19E3779F9ull;
    u64 h = x ^ (y + 0x9E3779B97F4A7C15ull + (x << 6) + (x >> 2)) ^ z;
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    return h;
}

static bool cell_equal(PhysicsCell a, PhysicsCell b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

static PhysicsCell physics_cell_for_pos(WorldPos pos, float chunk_size, float cell_size) {
    return {
        static_cast<i64>(std::floor(world_axis_meters(pos.chunk.x, pos.local.x, chunk_size) / cell_size)),
        static_cast<i64>(std::floor(world_axis_meters(pos.chunk.y, pos.local.y, chunk_size) / cell_size)),
        static_cast<i64>(std::floor(world_axis_meters(pos.chunk.z, pos.local.z, chunk_size) / cell_size)),
    };
}

static u32 hash_find_bucket(const SpatialHash* hash, PhysicsCell cell) {
    u32 start = static_cast<u32>(hash_cell(cell) & (physics_hash_buckets - 1));
    for (u32 probe = 0; probe < physics_hash_buckets; ++probe) {
        const u32 idx = (start + probe) & (physics_hash_buckets - 1);
        const PhysicsBucket* bucket = &hash->buckets[idx];
        if (!bucket->used) return invalid_id;
        if (cell_equal(bucket->cell, cell)) return idx;
    }
    return invalid_id;
}

static u32 hash_get_or_add_bucket(SpatialHash* hash, PhysicsCell cell) {
    u32 start = static_cast<u32>(hash_cell(cell) & (physics_hash_buckets - 1));
    for (u32 probe = 0; probe < physics_hash_buckets; ++probe) {
        const u32 idx = (start + probe) & (physics_hash_buckets - 1);
        PhysicsBucket* bucket = &hash->buckets[idx];
        if (!bucket->used) {
            bucket->used = true;
            bucket->cell = cell;
            bucket->first = invalid_id;
            return idx;
        }
        if (cell_equal(bucket->cell, cell)) return idx;
    }
    return invalid_id;
}

static void spatial_hash_clear(SpatialHash* hash) {
    for (u32 i = 0; i < hash->ref_count; ++i)
        hash->buckets[hash->refs[i].bucket].used = false;
    hash->ref_count = 0;
}

static void spatial_hash_insert(SpatialHash* hash, PhysicsCell cell, u32 index) {
    if (hash->ref_count >= physics_hash_refs) return;
    const u32 bucket_id = hash_get_or_add_bucket(hash, cell);
    if (!id_valid(bucket_id)) return;

    const u32 ref_id = hash->ref_count++;
    hash->refs[ref_id].bucket = bucket_id;
    hash->refs[ref_id].order_index = index;
    hash->refs[ref_id].next = hash->buckets[bucket_id].first;
    hash->buckets[bucket_id].first = ref_id;
}

static void rebuild_spatial_hash(Dimension* dim, const u32* order, u32 count) {
    SpatialHash* hash = &dim->physics.hash;
    spatial_hash_clear(hash);
    // Bodies whose sweeps can meet must finish in the same or adjacent
    // cells. Include travel in addition to the largest collision radius.
    hash->cell_size = 1.5f;
    for (u32 i = 0; i < count; ++i) {
        const auto& mass = dim->physics.masses.data[order[i]];
        const float travel = Vector3Length(world_delta_meters(mass.pos,mass.prev,dim->chunk_size_m));
        hash->cell_size = std::max(hash->cell_size,2*(mass.radius+travel));
    }
    for (u32 i = 0; i < count; ++i) {
        const auto& mass = dim->physics.masses.data[order[i]];
        spatial_hash_insert(hash, physics_cell_for_pos(mass.pos, dim->chunk_size_m, hash->cell_size), i);
    }
}

void physics_init(PhysicsWorld* physics) {
    arena_clear(&physics->masses);
    arena_clear(&physics->links);
    arena_clear(&physics->boxes);
    physics->box_index.clear();
    physics->contacts_dirty = false;
    spatial_hash_clear(&physics->hash);
    physics->hash.cell_size = 1.5f;
    physics->gravity = {0.0f, -18.0f, 0.0f};
    physics->substeps = 4;
    physics->solver_iterations = 6;
}

u32 physics_add_point_mass(PhysicsWorld* physics, PointMass mass) {
    if (!id_valid(mass.prev.dimension)) {
        mass.prev = mass.pos;
    }
    if (mass.mass <= 0.0f || mass.fixed) {
        mass.inv_mass = 0.0f;
    } else {
        mass.inv_mass = 1.0f / mass.mass;
    }
    return arena_acquire(&physics->masses, mass);
}

u32 physics_add_link(PhysicsWorld* physics, Link link) {
    link.axis = safe_norm(link.axis, {0.0f, 1.0f, 0.0f});
    return arena_acquire(&physics->links, link);
}

static BoxCollider canonical_box(BoxCollider box) {
    if (!box.axis_aligned) {
        // Quarter-turns and axis permutations still describe world-aligned boxes.
        // Store their world extents so all broadphase and character tests agree.
        box.rotation = QuaternionNormalize(box.rotation);
        const Matrix axes = QuaternionToMatrix(box.rotation);
        const Vector3 x{std::abs(axes.m0), std::abs(axes.m1), std::abs(axes.m2)};
        const Vector3 y{std::abs(axes.m4), std::abs(axes.m5), std::abs(axes.m6)};
        const Vector3 z{std::abs(axes.m8), std::abs(axes.m9), std::abs(axes.m10)};
        const auto axial = [](Vector3 v) { return v.x + v.y + v.z < 1.00001f; };
        if (axial(x) && axial(y) && axial(z)) {
            box.half = x * box.half.x + y * box.half.y + z * box.half.z;
            box.rotation = QuaternionIdentity();
            box.axis_aligned = true;
        }
    }
    return box;
}

void physics_wake_contacts(PhysicsWorld* physics) {
    physics->contacts_dirty = true;
}

static void boxes_changed(PhysicsWorld* physics) {
    physics->box_index.clear();
    physics_wake_contacts(physics);
}

u32 physics_add_box(PhysicsWorld* physics, BoxCollider box) {
    const u32 id = arena_acquire(&physics->boxes, canonical_box(box));
    if (id_valid(id)) boxes_changed(physics);
    return id;
}

bool physics_update_box(PhysicsWorld* physics, u32 box_id, BoxCollider box) {
    auto* old = physics ? arena_get(&physics->boxes, box_id) : nullptr;
    if (!old) return false;
    box = canonical_box(box);
    if (old->pos.dimension != box.pos.dimension || !chunk_equal(old->pos.chunk, box.pos.chunk) ||
        Vector3DistanceSqr(old->pos.local, box.pos.local) != 0 || Vector3DistanceSqr(old->half, box.half) != 0 ||
        old->axis_aligned != box.axis_aligned || old->rotation.x != box.rotation.x ||
        old->rotation.y != box.rotation.y || old->rotation.z != box.rotation.z || old->rotation.w != box.rotation.w)
        boxes_changed(physics);
    else if (old->filter.mask != box.filter.mask || old->filter.group != box.filter.group)
        physics_wake_contacts(physics); // Door state changes leave the indexed bounds intact.
    *old = box;
    return true;
}

bool physics_remove_box(PhysicsWorld* physics, u32 box_id) {
    if (!physics || !arena_remove(&physics->boxes, box_id)) return false;
    boxes_changed(physics);
    return true;
}

static std::array<double, 3> box_coordinates(WorldPos p, float size) {
    return {world_axis_meters(p.chunk.x, p.local.x, size),
            world_axis_meters(p.chunk.y, p.local.y, size),
            world_axis_meters(p.chunk.z, p.local.z, size)};
}

static void build_box_tree(std::vector<BoxNode>& tree, BoxNode* first, BoxNode* last) {
    tree.push_back(*first);
    auto& node = tree.back();
    if (last - first > 1) {
        node.slot = invalid_id;
        for (auto* b = first + 1; b != last; ++b) {
            for (int axis = 0; axis < 3; ++axis) {
                node.low[axis] = std::min(node.low[axis], b->low[axis]);
                node.high[axis] = std::max(node.high[axis], b->high[axis]);
            }
        }
        int split = 0;
        for (int axis = 1; axis < 3; ++axis)
            if (node.high[axis]-node.low[axis] > node.high[split]-node.low[split]) split = axis;
        auto* mid = first + (last-first)/2;
        std::nth_element(first,mid,last,[split](const BoxNode& a, const BoxNode& b) {
            return a.low[split]+a.high[split] < b.low[split]+b.high[split];
        });
        build_box_tree(tree,first,mid);
        build_box_tree(tree,mid,last);
    }
    node.next = static_cast<u32>(tree.size());
}

static void index_boxes(const Dimension* dim) {
    const auto& boxes = dim->physics.boxes;
    std::vector<BoxNode> leaves(boxes.count);
    for (u32 slot = 0; slot < boxes.count; ++slot) {
        const auto& box = boxes.data[slot];
        Vector3 half = box.half;
        if (!box.axis_aligned) {
            const auto m = QuaternionToMatrix(box.rotation);
            half = {std::abs(m.m0)*box.half.x + std::abs(m.m4)*box.half.y + std::abs(m.m8)*box.half.z,
                    std::abs(m.m1)*box.half.x + std::abs(m.m5)*box.half.y + std::abs(m.m9)*box.half.z,
                    std::abs(m.m2)*box.half.x + std::abs(m.m6)*box.half.y + std::abs(m.m10)*box.half.z};
        }
        const auto [x,y,z] = box_coordinates(box.pos,dim->chunk_size_m);
        leaves[slot] = {{x-half.x,y-half.y,z-half.z},{x+half.x,y+half.y,z+half.z},0,slot};
    }
    auto& tree = dim->physics.box_index;
    tree.reserve(2*boxes.count-1);
    build_box_tree(tree,leaves.data(),leaves.data()+leaves.size());
}

BoxQuery::BoxQuery(const Dimension* dim, WorldPos origin, Vector3 low, Vector3 high, CollisionFilter filter) {
    if (!dim->physics.boxes.count) return;
    const auto& tree = dim->physics.box_index;
    if (tree.empty()) index_boxes(dim);
    const auto [x,y,z] = box_coordinates(origin,dim->chunk_size_m);
    constexpr double pad = .001;
    for (u32 i = 0; i < tree.size();) {
        const auto& node = tree[i];
        if (x+low.x > node.high[0]+pad || x+high.x < node.low[0]-pad ||
            y+low.y > node.high[1]+pad || y+high.y < node.low[1]-pad ||
            z+low.z > node.high[2]+pad || z+high.z < node.low[2]-pad) {
            i = node.next;
            continue;
        }
        if (id_valid(node.slot) && collision_filters_match(filter,dim->physics.boxes.data[node.slot].filter))
            slots[count++] = node.slot;
        ++i;
    }
    // Keep the same solver order after a rebuild and across platforms.
    if (count > 1) std::sort(slots.begin(), slots.begin()+count);
}

BoxQuery::BoxQuery(const Dimension* dim, WorldPos feet, float radius)
    : BoxQuery(dim,feet,{-radius,-1e30f,-radius},{radius,1e30f,radius}) {
}

Vector3 physics_mass_velocity(const PointMass* mass, float chunk_size, float dt) {
    if (dt <= 0.0f) return Vector3Zero();
    return world_delta_meters(mass->pos, mass->prev, chunk_size) / dt;
}

void physics_set_mass_velocity(PointMass* mass, Vector3 velocity, float chunk_size, float dt) {
    mass->prev = worldpos_offset(mass->pos, -velocity * dt, chunk_size);
}

void physics_apply_acceleration(PointMass* mass, Vector3 acceleration) {
    if (!mass->fixed) {
        mass->acceleration += acceleration;
    }
}

static void integrate_masses(Dimension* dim, float dt) {
    for (u32 slot = 0; slot < dim->physics.masses.count; ++slot) {
        PointMass* mass = &dim->physics.masses.data[slot];
        mass->touched_ground = false;
        if (mass->fixed) {
            mass->prev = mass->pos;
            mass->acceleration = Vector3Zero();
            continue;
        }

        const Vector3 displacement = world_delta_meters(mass->pos, mass->prev, dim->chunk_size_m);
        WorldPos old_pos = mass->pos;
        worldpos_add_delta(&mass->pos, displacement + (mass->acceleration + dim->physics.gravity) * (dt * dt), dim->chunk_size_m);
        mass->prev = old_pos;
    }
}

static float mass_share(const PointMass* a, const PointMass* b) {
    const float total = a->inv_mass + b->inv_mass;
    if (total <= 0.0f) return 0.5f;
    return a->inv_mass / total;
}

static void move_mass(PointMass* mass, Vector3 delta, float chunk_size) {
    if (!mass || mass->fixed || mass->inv_mass == 0.0f) return;
    worldpos_add_delta(&mass->pos, delta, chunk_size);
}

static void solve_links(Dimension* dim, float dt) {
    (void)dt;
    for (u32 slot = 0; slot < dim->physics.links.count; ++slot) {
        Link* link = &dim->physics.links.data[slot];
        PointMass* a = arena_get(&dim->physics.masses, link->a);
        PointMass* b = arena_get(&dim->physics.masses, link->b);
        if (!a || !b || (a->fixed && b->fixed)) continue;

        Vector3 delta = world_delta_meters(b->pos, a->pos, dim->chunk_size_m);
        float dist = safe_len(delta);
        if (dist <= 0.00001f) continue;

        const float share_a = mass_share(a, b);
        const float share_b = 1.0f - share_a;

        if (link->axis_lock) {
            const float sign = Vector3DotProduct(delta, link->axis) < 0.0f ? -1.0f : 1.0f;
            const Vector3 desired = link->axis * (link->rest_length * sign);
            const Vector3 error = delta - desired;
            if (link->axis_lock_anchor_a) {
                move_mass(b, -error * link->stiffness, dim->chunk_size_m);
            } else {
                move_mass(a, error * share_a * link->stiffness, dim->chunk_size_m);
                move_mass(b, -error * share_b * link->stiffness, dim->chunk_size_m);
            }
            continue;
        }

        const float error = dist - link->rest_length;
        const Vector3 correction = safe_norm(delta) * (error * link->stiffness);
        move_mass(a, correction * share_a, dim->chunk_size_m);
        move_mass(b, -correction * share_b, dim->chunk_size_m);
    }
}

static Vector3 closest_point_aabb(Vector3 p, Vector3 half) {
    return {
        clampf(p.x, -half.x, half.x),
        clampf(p.y, -half.y, half.y),
        clampf(p.z, -half.z, half.z),
    };
}

// The squared distance from a segment to a box is quadratic between each
// crossing of its six planes. Minimize on those intervals to cover the entire
// link, even a thin support between the usual endpoint and midpoint tests.
static float closest_box_fraction(Vector3 a, Vector3 b, Vector3 half) {
    const Vector3 axis = b-a;
    if (Vector3LengthSqr(axis) < 1e-12f) return 0;
    std::array<float,8> split{0,1};
    int count = 2;
    const auto add_axis = [&](float p, float v, float h) {
        if (std::abs(v) < 1e-8f) return;
        for (float plane : {-h,h}) {
            const float t = (plane-p)/v;
            if (t > 0 && t < 1) split[count++] = t;
        }
    };
    add_axis(a.x,axis.x,half.x);
    add_axis(a.y,axis.y,half.y);
    add_axis(a.z,axis.z,half.z);
    std::sort(split.begin(),split.begin()+count);
    float best = 0, distance = 1e30f;
    for (int i = 1; i < count; ++i) {
        const float mid = .5f*(split[i-1]+split[i]);
        const Vector3 p = a+axis*mid;
        const Vector3 diff = p-closest_point_aabb(p,half);
        const Vector3 v{diff.x != 0 ? axis.x : 0, diff.y != 0 ? axis.y : 0, diff.z != 0 ? axis.z : 0};
        const float speed = Vector3LengthSqr(v);
        const float t = speed > 1e-12f ?
            clampf(mid-Vector3DotProduct(diff,v)/speed,split[i-1],split[i]) : mid;
        const float d = Vector3LengthSqr(diff+v*(t-mid));
        if (d < distance || (d == distance && std::abs(t-.5f)<std::abs(best-.5f))) {
            distance = d;
            best = t;
        }
    }
    return best;
}

bool physics_sweep_box(const BoxCollider& box, Vector3 a, Vector3 b, Vector3 da, Vector3 db,
                       float radius, TriangleContact& best) {
    if (!box.axis_aligned) {
        const auto inv = QuaternionInvert(box.rotation);
        a = Vector3RotateByQuaternion(a,inv);
        b = Vector3RotateByQuaternion(b,inv);
        da = Vector3RotateByQuaternion(da,inv);
        db = Vector3RotateByQuaternion(db,inv);
    }
    // Advance to the separating plane of the closest pair. Using the
    // faster end's approach bounds contact time even for a rotating link.
    float t = 0;
    constexpr float epsilon = .00002f;
    for (int i = 0; i < 24 && t <= best.time; ++i) {
        const auto pa = a+da*t, pb = b+db*t;
        const float along = closest_box_fraction(pa,pb,box.half);
        const auto p = pa+(pb-pa)*along;
        const auto diff = p-closest_point_aabb(p,box.half);
        const float distance = Vector3Length(diff);
        float gap = distance-radius;
        Vector3 normal{};
        if (distance > .000001f) normal = diff/distance;
        else {
            // An edit can enclose an existing body. Use the nearest face.
            const float x = box.half.x-std::abs(p.x);
            const float y = box.half.y-std::abs(p.y);
            const float z = box.half.z-std::abs(p.z);
            if (x <= y && x <= z) normal.x = std::copysign(1.f,p.x);
            else if (y <= z) normal.y = std::copysign(1.f,p.y);
            else normal.z = std::copysign(1.f,p.z);
            gap = -radius-std::min({x,y,z});
        }
        const float closing = -std::min(Vector3DotProduct(da,normal),Vector3DotProduct(db,normal));
        if (gap <= epsilon) {
            if (t == 0 && gap >= -epsilon && closing <= epsilon) return false;
            const float depth = std::max(0.f,-gap);
            if (t == best.time && depth < best.penetration) return false;
            if (!box.axis_aligned) normal = Vector3RotateByQuaternion(normal,box.rotation);
            best = {t,depth,along,normal};
            return true;
        }
        if (closing <= epsilon) return false;
        t += gap/closing;
    }
    return false;
}

static bool sweep_surface(const Dimension* dim, WorldPos origin, Vector3 axis, Vector3 da, Vector3 db,
                          float radius, CollisionFilter filter, TriangleContact& hit, const BoxCollider*& box) {
    bool found = collision_filters_match(filter,{}) &&
        physics_sweep_static_triangles(dim,origin,{},axis,da,db,radius,&hit);
    box = nullptr;
    const Vector3 pad{radius,radius,radius};
    const auto low = Vector3Min(Vector3Min({},axis),Vector3Min(da,axis+db))-pad;
    const auto high = Vector3Max(Vector3Max({},axis),Vector3Max(da,axis+db))+pad;
    for (u32 slot : BoxQuery(dim,origin,low,high,filter)) {
        const auto& candidate = dim->physics.boxes.data[slot];
        const Vector3 a = world_delta_meters(origin,candidate.pos,dim->chunk_size_m);
        if (physics_sweep_box(candidate,a,a+axis,da,db,radius,hit)) {
            box = &candidate;
            found = true;
        }
    }
    return found;
}

static void collide_mass_world(Dimension* dim, PointMass& mass, float dt, bool sweep) {
    const float size = dim->chunk_size_m;
    auto at = sweep ? mass.prev : mass.pos;
    auto velocity = world_delta_meters(mass.pos,mass.prev,size);
    float remaining = sweep ? 1.f : 0.f;
    for (int pass = 0; pass < 5; ++pass) {
        const Vector3 travel = velocity*remaining;
        TriangleContact hit{};
        const BoxCollider* box;
        if (!sweep_surface(dim,at,{},travel,travel,mass.radius,mass.filter,hit,box)) {
            if (!pass) return;
            worldpos_add_delta(&at,travel,size);
            break;
        }
        worldpos_add_delta(&at,travel*hit.time+hit.normal*hit.penetration,size);
        remaining *= 1-hit.time;
        const float impact = -Vector3DotProduct(velocity,hit.normal);
        if (impact > 0) {
            // Express impulses in Verlet displacements. Pure depenetration
            // never becomes extra launch velocity, even after an edit.
            const auto slide = velocity+hit.normal*impact;
            const float speed = Vector3Length(slide);
            const float bounce = impact > .2f*dt ? clampf(std::max(mass.bounce,box ? box->bounce : 0.f),0,1) : 0;
            const float friction = std::max(0.f,mass.friction*(box ? box->friction : 1.f));
            const float drag = friction*(1+bounce)*impact;
            velocity = hit.normal*(bounce*impact);
            if (speed > drag) velocity += slide*(1-drag/speed);
        }
        if (hit.normal.y > .45f) mass.touched_ground = true;
    }
    mass.pos = at;
    mass.prev = worldpos_offset(at,-velocity,size);
}

static bool collide_mass_mass(Dimension* dim, PointMass* a, PointMass* b, bool sweep) {
    if (!a->collideable || !b->collideable || (a->fixed && b->fixed)) return false;
    if (!collision_filters_match(a->filter,b->filter)) return false;
    const float size = dim->chunk_size_m;
    const auto delta = world_delta_meters(b->pos,a->pos,size);
    const float radius = a->radius+b->radius;
    const auto va = world_delta_meters(a->pos,a->prev,size);
    const auto vb = world_delta_meters(b->pos,b->prev,size);
    const auto closing = va-vb;
    const auto start = sweep ? delta+closing : delta;
    const float gap = Vector3LengthSqr(start)-radius*radius;
    float contact_time = sweep ? 0.f : 1.f;
    Vector3 normal{};
    if (gap > 0) {
        if (!sweep) return false;
        // First root of |start - closing*t| = radius. This form avoids
        // cancellation near contact. Two fast bodies can have disjoint
        // endpoints and still cross each other within a single substep.
        const float b_dot = Vector3DotProduct(start,closing);
        if (b_dot <= 0) return false;
        const float discriminant = b_dot*b_dot-Vector3LengthSqr(closing)*gap;
        if (discriminant <= 0) return false;
        contact_time = gap/(b_dot+std::sqrt(discriminant));
        if (contact_time > 1) return false;
        normal = safe_norm(start-closing*contact_time);
    } else {
        normal = safe_norm(start,safe_norm(delta,{1,0,0}));
        if (Vector3DotProduct(delta,normal) >= radius) return false;
    }
    const float approach = std::max(0.f,Vector3DotProduct(closing,normal));
    const float rebound = approach*clampf(std::max(a->bounce,b->bounce),0,1);
    const float penetration = std::max(0.f,radius-Vector3DotProduct(delta,normal)) + rebound*(1-contact_time);
    // Propagate vertical support up a resting stack. Splitting each correction
    // equally would push the lower bodies back into the floor on every pass.
    float share = mass_share(a,b);
    if (normal.y > .999f && !b->fixed && (a->fixed || a->touched_ground)) {
        share = 0;
        b->touched_ground = true;
    } else if (normal.y < -.999f && !a->fixed && (b->fixed || b->touched_ground)) {
        share = 1;
        a->touched_ground = true;
    }
    move_mass(a,-normal*(penetration*share),size);
    move_mass(b,normal*(penetration*(1-share)),size);
    const float impulse = approach+rebound;
    if (!a->fixed) a->prev = worldpos_offset(a->pos,normal*(impulse*share)-va,size);
    if (!b->fixed) b->prev = worldpos_offset(b->pos,-normal*(impulse*(1-share))-vb,size);
    return true;
}

static bool collide_pairs(Dimension* dim, const u32* order, u32 count, bool sweep) {
    if (count < 2) return false;
    auto& masses = dim->physics.masses;
    bool changed = false;
    // A handful of loose items cost less to test directly than 27 hash
    // probes per body. Large groups use a grid sized for the widest body.
    if (count <= 16) {
        for (u32 i=0; i<count; ++i)
            for (u32 j=i+1; j<count; ++j)
                changed |= collide_mass_mass(dim,&masses.data[order[i]],&masses.data[order[j]],sweep);
        return changed;
    }
    rebuild_spatial_hash(dim,order,count);
    auto& hash = dim->physics.hash;
    for (u32 i = 0; i < count; ++i) {
        auto& mass = masses.data[order[i]];
        const auto c = physics_cell_for_pos(mass.pos,dim->chunk_size_m,hash.cell_size);
        for (i64 z=c.z-1;z<=c.z+1;++z) for (i64 y=c.y-1;y<=c.y+1;++y) for (i64 x=c.x-1;x<=c.x+1;++x) {
            const u32 bucket_id = hash_find_bucket(&hash,{x,y,z});
            if (!id_valid(bucket_id)) continue;
            for (u32 ref = hash.buckets[bucket_id].first; id_valid(ref); ref = hash.refs[ref].next) {
                const u32 other = hash.refs[ref].order_index;
                if (other > i) changed |= collide_mass_mass(dim,&mass,&masses.data[order[other]],sweep);
            }
        }
    }
    return changed;
}

static void collide_links(Dimension* dim, bool sweep) {
    for (u32 slot = 0; slot < dim->physics.links.count; ++slot) {
        const auto& link = dim->physics.links.data[slot];
        if (!link.collideable) continue;
        auto* a = arena_get(&dim->physics.masses,link.a);
        auto* b = arena_get(&dim->physics.masses,link.b);
        if (!a || !b || (a->fixed && b->fixed)) continue;
        const auto start = sweep ? a->prev : a->pos;
        const Vector3 axis = world_delta_meters(sweep ? b->prev : b->pos,start,dim->chunk_size_m);
        const Vector3 da = world_delta_meters(a->pos,a->prev,dim->chunk_size_m);
        const Vector3 db = world_delta_meters(b->pos,b->prev,dim->chunk_size_m);
        TriangleContact hit{};
        const BoxCollider* box;
        if (!sweep_surface(dim,start,axis,sweep ? da : Vector3{},sweep ? db : Vector3{},
                           link.radius,link.filter,hit,box)) continue;
        const float t = hit.axis_fraction;
        const float wa = a->fixed ? 0 : a->inv_mass*(1-t), wb = b->fixed ? 0 : b->inv_mass*t;
        const float denominator = (1-t)*wa+t*wb;
        if (denominator <= 1e-8f) continue;
        const float inward = std::min(0.0f,Vector3DotProduct(da*(1-t)+db*t,hit.normal));
        const Vector3 push = hit.normal * ((hit.penetration - inward*(sweep ? 1-hit.time : 0.f)) / denominator);
        move_mass(a,push*wa,dim->chunk_size_m);
        move_mass(b,push*wb,dim->chunk_size_m);
        // Preserve tangential motion while cancelling normal velocity at the contact.
        const auto shift = push+hit.normal*(inward/denominator);
        if (!a->fixed) worldpos_add_delta(&a->prev,shift*wa,dim->chunk_size_m);
        if (!b->fixed) worldpos_add_delta(&b->prev,shift*wb,dim->chunk_size_m);
        if (hit.normal.y > .45f) a->touched_ground = b->touched_ground = true;
    }
}

void physics_step(Dimension* dim, float dt) {
    if (!dim || !(dt > 0) || !std::isfinite(dt)) return;
    auto& physics = dim->physics;
    physics.contacts_dirty = false;
    bool moving = false, constrained = false;
    std::array<u32,max_point_masses> order;
    u32 count = 0;
    for (u32 i = 0; i < physics.masses.count; ++i) {
        auto& mass = physics.masses.data[i];
        if (mass.fixed) {
            mass.prev = mass.pos;
            mass.acceleration = {};
            mass.touched_ground = false;
        } else moving = true;
        if (mass.collideable) order[count++] = i;
    }
    if (!moving) return;
    // Solve from the floor up, independent of prop insertion/removal order.
    if (count > 1) std::sort(order.begin(),order.begin()+count,[&](u32 i, u32 j) {
        const auto& a = physics.masses.data[i].pos;
        const auto& b = physics.masses.data[j].pos;
        if (a.chunk.y != b.chunk.y) return a.chunk.y < b.chunk.y;
        if (a.local.y != b.local.y) return a.local.y < b.local.y;
        return i < j;
    });
    for (u32 i = 0; i < physics.links.count; ++i) {
        const auto& link = physics.links.data[i];
        const auto* a = arena_get(&physics.masses,link.a);
        const auto* b = arena_get(&physics.masses,link.b);
        if (a && b && (!a->fixed || !b->fixed)) { constrained = true; break; }
    }
    const u32 substeps = std::max(1u,physics.substeps);
    const float sdt = dt/static_cast<float>(substeps);
    for (u32 sub = 0; sub < substeps; ++sub) {
        integrate_masses(dim,sdt);
        for (u32 i = 0; i < physics.solver_iterations; ++i) {
            // A collision rewrites prev to encode the *outgoing* velocity.
            // Only the first pass can use it as the start of a swept path.
            const bool sweep = i == 0;
            if (constrained) solve_links(dim,sdt);
            for (u32 j = 0; j < physics.masses.count; ++j) {
                auto& mass = physics.masses.data[j];
                if (!mass.fixed && mass.collideable) collide_mass_world(dim,mass,sdt,sweep);
            }
            if (constrained) collide_links(dim,sweep);
            if (!collide_pairs(dim,order.data(),count,sweep) && !constrained) break;
        }
    }
    for (u32 i = 0; i < physics.masses.count; ++i) physics.masses.data[i].acceleration = {};
}

void physics_step_world(World* world, u32 active, float dt, MassPortalCallback on_cross, void* context) {
    struct Start {
        WorldPos position;
        u32 mass;
    };
    std::vector<Start> tracks;
    for (u32 slot = 0; slot < world->dimensions.count; ++slot) {
        auto& dim = world->dimensions.data[slot];
        bool simulate = dim.physics.contacts_dirty || arena_id_at_slot(&world->dimensions, slot) == active;
        for (u32 n = 0; n < dim.physics.masses.count; ++n) {
            const auto& body = dim.physics.masses.data[n];
            if (body.fixed) continue;
            const float idle_displacement = .04f * dt / std::max(1u, dim.physics.substeps);
            if (!simulate && body.touched_ground && Vector3LengthSqr(body.acceleration) < 1e-9f &&
                Vector3LengthSqr(world_delta_meters(body.pos, body.prev, dim.chunk_size_m)) <
                    idle_displacement * idle_displacement)
                continue;
            simulate = true;
            if (dim.portals.empty()) continue;
            const u32 id = arena_id_at_slot(&dim.physics.masses, n);
            bool constrained = false;
            for (u32 j = 0; j < dim.physics.links.count; ++j) {
                const auto& link = dim.physics.links.data[j];
                if (link.a == id || link.b == id) {
                    constrained = true;
                    break;
                }
            }
            if (!constrained) tracks.push_back({body.pos, id});
        }
        if (simulate) physics_step(&dim, dt);
    }
    for (auto [start, id] : tracks) {
        auto* dim = world_get_dimension(world, start.dimension);
        for (int hop = 0; hop < portal_max_crossings; ++hop) {
            auto* body = arena_get(&dim->physics.masses, id);
            float fraction;
            const auto* gate = body ? portal_first_crossing(dim, start, body->pos, &fraction) : nullptr;
            if (!gate) break;
            auto* next = world_get_dimension(world, gate->destination.center.dimension);
            if (!next) break;
            const auto map = [&](WorldPos p) {
                return portal_map_position(*gate, p, dim->chunk_size_m, next->chunk_size_m);
            };
            if (gate->periodic) {
                // Translate the Verlet pair without resetting ground contact
                // or changing the substep velocity. Keep the complete sweep
                // so an exact corner can cross the perpendicular edge too.
                start = map(start);
                body->pos = map(body->pos);
                body->prev = map(body->prev);
                if (on_cross) on_cross(*gate, id, id, context);
                continue;
            }
            const auto hit = worldpos_offset(
                start, world_delta_meters(body->pos, start, dim->chunk_size_m) * fraction, dim->chunk_size_m);
            PointMass mapped = *body;
            mapped.pos = map(body->pos);
            const auto velocity =
                physics_mass_velocity(body, dim->chunk_size_m, dt / std::max(1u, dim->physics.substeps));
            physics_set_mass_velocity(&mapped, portal_map_vector(*gate, velocity), next->chunk_size_m,
                                      dt / std::max(1u, next->physics.substeps));
            mapped.acceleration = portal_map_vector(*gate, body->acceleration);
            mapped.touched_ground = false;
            u32 new_id = id;
            if (dim == next)
                *body = mapped;
            else {
                new_id = physics_add_point_mass(&next->physics, mapped);
                if (new_id == invalid_id) break;
                arena_remove(&dim->physics.masses, id);
            }
            if (on_cross) on_cross(*gate, id, new_id, context);
            start = map(hit);
            start = worldpos_offset(start, world_delta_meters(mapped.pos, start, next->chunk_size_m) * .001f,
                                    next->chunk_size_m);
            dim = next;
            id = new_id;
        }
    }
}

} // namespace ol
