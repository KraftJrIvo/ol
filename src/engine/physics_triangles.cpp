#include "engine/world.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace ol {
namespace {

double chunk_count(ChunkCoord low, ChunkCoord high) {
    return (1.0 + high.x - low.x) * (1.0 + high.y - low.y) * (1.0 + high.z - low.z);
}

bool inside_face(const StaticTriangle& tri, Vector3 p) {
    return Vector3DotProduct(Vector3CrossProduct(tri.b-tri.a,p-tri.a),tri.normal) >= -1e-6f &&
           Vector3DotProduct(Vector3CrossProduct(tri.c-tri.b,p-tri.b),tri.normal) >= -1e-6f &&
           Vector3DotProduct(Vector3CrossProduct(tri.a-tri.c,p-tri.c),tri.normal) >= -1e-6f;
}

struct ClosestPair {
    Vector3 delta{};
    float squared_distance = std::numeric_limits<float>::max();
    float axis_fraction = 0.0f;

    void consider(Vector3 difference, float t) {
        const float d = Vector3LengthSqr(difference);
        if (d < squared_distance) {
            delta = difference;
            squared_distance = d;
            axis_fraction = t;
        }
    }
};

// The constrained minimum between two line segments, including their endpoints.
void compare_edge(ClosestPair& pair, Vector3 p, Vector3 axis, float aa, Vector3 vertex, Vector3 edge) {
    const Vector3 w = p - vertex;
    const float bb = Vector3DotProduct(axis,edge), cc = Vector3LengthSqr(edge);
    const float dd = Vector3DotProduct(axis,w), ee = Vector3DotProduct(edge,w);
    const float determinant = aa*cc - bb*bb;
    float t = determinant > 1e-8f * aa*cc ? clampf((bb*ee-cc*dd)/determinant,0,1) : 0;
    const float u = clampf((bb*t+ee)/cc,0,1);
    if (aa > 1e-12f) t = clampf((bb*u-dd)/aa,0,1);
    pair.consider(w + axis*t - edge*u,t);
}

ClosestPair closest_pair(const StaticTriangle& tri, Vector3 a, Vector3 b) {
    const Vector3 axis = b-a;
    const float aa = Vector3LengthSqr(axis);
    const float start = Vector3DotProduct(a-tri.a,tri.normal);
    const float end = Vector3DotProduct(b-tri.a,tri.normal);
    ClosestPair pair;
    // The closest point on the infinite plane is an endpoint, or the point
    // where the segment crosses it. The triangle boundary supplies the rest.
    float t = std::abs(start) <= std::abs(end) ? 0.0f : 1.0f;
    if (start*end < 0) t = start/(start-end);
    const Vector3 p = a+axis*t;
    const float plane_distance = start+(end-start)*t;
    const Vector3 foot = p-tri.normal*plane_distance;
    if (inside_face(tri,foot)) {
        pair.consider(tri.normal*plane_distance,t);
        return pair;
    }
    // For a segment parallel to the face, its other endpoint can project
    // inside even when its first endpoint projects outside.
    const float other_t = t <= .5f ? 1.0f : 0.0f;
    const float other_distance = other_t > .5f ? end : start;
    const Vector3 other = a+axis*other_t-tri.normal*other_distance;
    if (inside_face(tri,other)) pair.consider(tri.normal*other_distance,other_t);
    compare_edge(pair,a,axis,aa,tri.a,tri.b-tri.a);
    compare_edge(pair,a,axis,aa,tri.b,tri.c-tri.b);
    compare_edge(pair,a,axis,aa,tri.c,tri.a-tri.c);
    return pair;
}

bool sweep_face(const StaticTriangle& tri, Vector3 a, Vector3 b, Vector3 da, Vector3 db,
                float radius, bool walkable_only, TriangleContact& best) {
    constexpr float epsilon = 0.00002f;
    float t = 0;
    for (int it = 0; it < 24 && t <= best.time; ++it) {
        const Vector3 pa=a+da*t, pb=b+db*t;
        const auto pair = closest_pair(tri,pa,pb);
        const float dist = std::sqrt(pair.squared_distance);
        Vector3 n = tri.normal;
        if (dist > 1e-7f) n = pair.delta/dist;
        else if (Vector3DotProduct((a+b)*.5f-tri.a,n)<0) n=-n;
        const float closing = -std::min(Vector3DotProduct(da,n),Vector3DotProduct(db,n));
        const float gap = dist-radius;
        if (gap <= epsilon) {
            if (walkable_only && (n.y < .35f || std::abs(tri.normal.y) < .35f)) return false;
            if (t==0 && gap >= -epsilon && closing <= epsilon) return false;
            const float penetration=std::max(0.0f,-gap);
            if (t==best.time && penetration < best.penetration) return false;
            best = {t,penetration,pair.axis_fraction,n};
            return true;
        }
        if (closing <= epsilon) return false;
        // A separating plane through the closest points bounds the first
        // possible contact even when the two link endpoints move differently.
        t += gap/closing;
    }
    return false;
}

} // namespace

void dimension_add_static_triangle(Dimension* dim, WorldPos origin, Vector3 a, Vector3 b, Vector3 c) {
    if (!dim || !id_valid(origin.dimension)) return;
    const Vector3 cross = Vector3CrossProduct(b-a,c-a);
    const float area = Vector3Length(cross);
    if (!(area > 1e-7f) || !std::isfinite(area)) return;
    const auto low = Vector3Min(a,Vector3Min(b,c)), high=Vector3Max(a,Vector3Max(b,c));
    const u32 index=static_cast<u32>(dim->static_triangles.size());
    dim->static_triangles.push_back({origin,a,b,c,cross/area,low,high});
    physics_wake_contacts(&dim->physics);
    const auto lo=worldpos_offset(origin,low,dim->chunk_size_m).chunk;
    const auto hi=worldpos_offset(origin,high,dim->chunk_size_m).chunk;
    if (chunk_count(lo,hi)>512) {
        dim->large_triangles.push_back(index);
        return;
    }
    for (i64 z=lo.z;z<=hi.z;++z) for (i64 y=lo.y;y<=hi.y;++y) for (i64 x=lo.x;x<=hi.x;++x)
        dim->triangle_chunks[{static_cast<i32>(x),static_cast<i32>(y),static_cast<i32>(z)}].push_back(index);
}

bool physics_sweep_static_triangles(const Dimension* dim, WorldPos origin, Vector3 a, Vector3 b,
    Vector3 move_a, Vector3 move_b, float radius, TriangleContact* contact, bool walkable_only) {
    if (!dim || dim->static_triangles.empty() || !contact) return false;
    *contact = {};
    const Vector3 margin{radius+.001f,radius+.001f,radius+.001f};
    const auto low=Vector3Min(Vector3Min(a,b),Vector3Min(a+move_a,b+move_b))-margin;
    const auto high=Vector3Max(Vector3Max(a,b),Vector3Max(a+move_a,b+move_b))+margin;
    const auto lo=worldpos_offset(origin,low,dim->chunk_size_m).chunk;
    const auto hi=worldpos_offset(origin,high,dim->chunk_size_m).chunk;
    bool hit=false;
    const auto check = [&](u32 index) {
        const auto& tri=dim->static_triangles[index];
        const Vector3 offset=world_delta_meters(origin,tri.origin,dim->chunk_size_m);
        const auto l=offset+low, h=offset+high;
        if (l.x>tri.bounds_max.x || h.x<tri.bounds_min.x || l.y>tri.bounds_max.y || h.y<tri.bounds_min.y ||
            l.z>tri.bounds_max.z || h.z<tri.bounds_min.z) return;
        if (sweep_face(tri,offset+a,offset+b,move_a,move_b,radius,walkable_only,*contact)) hit=true;
    };
    if (chunk_count(lo,hi)>512) {
        for (u32 index=0;index<dim->static_triangles.size();++index) check(index);
    } else {
        for (u32 index:dim->large_triangles) check(index);
        for (i64 z=lo.z;z<=hi.z;++z) for (i64 y=lo.y;y<=hi.y;++y) for (i64 x=lo.x;x<=hi.x;++x) {
            const auto it=dim->triangle_chunks.find({static_cast<i32>(x),static_cast<i32>(y),static_cast<i32>(z)});
            if (it!=dim->triangle_chunks.end()) for (u32 index:it->second) check(index);
        }
    }
    return hit;
}

} // namespace ol
