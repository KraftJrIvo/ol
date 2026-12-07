#include "engine/world.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ol {
namespace {
struct Vertex {
    Vector3 position; // Relative to the aperture, in world axes.
    Vector2 uv;
};
using Face = std::array<Vertex, 3>;
using Polygon = std::vector<Vertex>;

float component(Vector3 v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }
void set(Vector3& v, int axis, float value) {
    if (axis == 0) v.x = value;
    else if (axis == 1) v.y = value;
    else v.z = value;
}
Vertex between(Vertex a, Vertex b, float t) {
    return {Vector3Lerp(a.position, b.position, t), Vector2Lerp(a.uv, b.uv, t)};
}

// Keep the pieces outside the box. UVs travel with each generated vertex.
bool subtract(const Face& face, Vector3 half, std::vector<Face>& result) {
    for (int axis = 0; axis < 3; ++axis) {
        const float h = component(half, axis);
        const float a = component(face[0].position, axis), b = component(face[1].position, axis),
                    c = component(face[2].position, axis);
        if (std::min({a,b,c}) >= h - 1e-5f || std::max({a,b,c}) <= -h + 1e-5f) {
            result.push_back(face);
            return false;
        }
    }
    const size_t start = result.size();
    Polygon inside(face.begin(), face.end());
    for (int plane = 0; plane < 6 && inside.size() >= 3; ++plane) {
        const int axis = plane / 2;
        const float sign = plane % 2 ? -1.f : 1.f;
        Polygon next, outside;
        Vertex a = inside.back();
        auto distance = [&](Vertex v) { return sign * component(v.position, axis) - component(half, axis); };
        float da = distance(a);
        for (Vertex b : inside) {
            const float db = distance(b);
            if ((da > 0) != (db > 0)) {
                const Vertex v = between(a, b, da / (da - db));
                next.push_back(v);
                outside.push_back(v);
            }
            (db > 0 ? outside : next).push_back(b);
            a = b;
            da = db;
        }
        for (size_t i = 2; i < outside.size(); ++i)
            result.push_back({outside[0], outside[i-1], outside[i]});
        inside = std::move(next);
    }
    if (inside.size() >= 3) {
        for (size_t i = 2; i < inside.size(); ++i) {
            if (Vector3LengthSqr(Vector3CrossProduct(inside[i-1].position - inside[0].position,
                                                     inside[i].position - inside[0].position)) > 1e-13f) return true;
        }
    }
    result.resize(start);
    result.push_back(face);
    return false;
}

u16 vertex(MeshGeometry& g, Vector3 p) {
    for (u16 i = 0; i < g.vertex_count; ++i)
        if (Vector3Equals(g.vertices[i], p)) return i;
    const u16 index = static_cast<u16>(g.vertex_count++);
    g.vertices[index] = p;
    return index;
}

void cut_mesh(Dimension* dim, MeshInstance& mesh, WorldPos center, Vector3 half) {
    const Vector3 origin = world_delta_meters(mesh.origin, center, dim->chunk_size_m);
    if (Vector3Length(origin) > mesh.bounds_radius + Vector3Length(half)) return;
    const MeshGeometry* source = arena_get(&dim->geometries, mesh.geometry);
    if (!source) return;
    const Matrix basis = matrix_no_translation(mesh.se3), inverse = MatrixInvert(basis);
    const auto world = [&](u16 i) { return origin + Vector3Transform(source->vertices[i], basis); };
    std::vector<Face> faces;
    bool changed = false;
    for (u32 i = 0; i < source->triangle_count; ++i) {
        const auto t = source->triangles[i];
        const auto& uv = source->triangle_uvs[i].uv;
        changed |= subtract({Vertex{world(t.a),uv[0]}, Vertex{world(t.b),uv[1]}, Vertex{world(t.c),uv[2]}}, half, faces);
    }
    if (!changed) return;
    std::vector<MeshGeometry> parts(1);
    for (const Face& f : faces) {
        if (Vector3LengthSqr(Vector3CrossProduct(f[1].position-f[0].position,f[2].position-f[0].position)) < 1e-13f) continue;
        if (parts.back().vertex_count + 3 > max_vertices_per_geometry || parts.back().triangle_count >= max_triangles_per_geometry)
            parts.emplace_back();
        auto& g = parts.back();
        auto index = [&](int i) { return vertex(g, Vector3Transform(f[i].position - origin, inverse)); };
        g.triangles[g.triangle_count] = {index(0),index(1),index(2)};
        g.triangle_uvs[g.triangle_count++].uv = {f[0].uv,f[1].uv,f[2].uv};
    }
    // Clip original contour segments too. Newly cut faces keep the wall's
    // material and don't acquire the triangulation lines of the boolean cut.
    auto edge = [&](Vector3 a, Vector3 b, Edge e) {
        if (Vector3DistanceSqr(a,b) < 1e-12f) return;
        if (parts.back().vertex_count+2 > max_vertices_per_geometry || parts.back().edge_count == max_edges_per_geometry)
            parts.emplace_back();
        auto& g = parts.back();
        e.a = vertex(g,Vector3Transform(a-origin,inverse));
        e.b = vertex(g,Vector3Transform(b-origin,inverse));
        g.edges[g.edge_count++] = e;
    };
    for (u32 i = 0; i < source->edge_count; ++i) {
        const Edge e = source->edges[i];
        const Vector3 a = world(e.a), b = world(e.b);
        float lo = 0, hi = 1;
        for (int axis = 0; axis < 3; ++axis) {
            const float h = component(half, axis), start = component(a, axis), step = component(b-a, axis);
            if (std::abs(step) < 1e-8f) { if (std::abs(start) >= h) hi = -1; continue; }
            const float x = (-h-start)/step, y = (h-start)/step;
            lo = std::max(lo,std::min(x,y));
            hi = std::min(hi,std::max(x,y));
        }
        if (hi <= lo) edge(a,b,e);
        else {
            edge(a,Vector3Lerp(a,b,lo),e);
            edge(Vector3Lerp(a,b,hi),b,e);
        }
    }
    const MeshInstance original = mesh;
    for (size_t i = 0; i < parts.size(); ++i) {
        auto& part = parts[i];
        part.has_uvs = source->has_uvs;
        const u32 id = dimension_add_geometry(dim,part);
        auto* stored = arena_get(&dim->geometries,id);
        if (!stored) return;
        stored->lod_geometry = id;
        if (i == 0) {
            dim->geometry_overrides.push_back({original.geometry,id,mesh.origin,mesh.se3});
            mesh.geometry = id;
            ++dim->mesh_topology_revision;
        } else {
            MeshInstance extra = original;
            extra.geometry = id;
            dimension_add_mesh(dim,extra);
        }
    }
}

void cut_boxes(Dimension* dim, WorldPos center, Vector3 half) {
    auto& boxes = dim->physics.boxes;
    std::vector<u32> ids;
    for (u32 i = 0; i < boxes.count; ++i) ids.push_back(arena_id_at_slot(&boxes,i));
    for (u32 id : ids) {
        const BoxCollider box = *arena_get(&boxes,id);
        if (!box.fixed || !box.axis_aligned) continue;
        Vector3 mid = world_delta_meters(box.pos,center,dim->chunk_size_m);
        Vector3 low = mid-box.half, high = mid+box.half;
        const Vector3 bottom = Vector3Max(low,half * -1.f), top = Vector3Min(high,half);
        if (top.x-bottom.x < .0001f || top.y-bottom.y < .0001f || top.z-bottom.z < .0001f) continue;
        physics_remove_box(&dim->physics,id);
        auto slab = [&](Vector3 a, Vector3 b) {
            const Vector3 size = b-a;
            if (std::min({size.x,size.y,size.z}) < .0001f) return;
            BoxCollider piece = box;
            piece.pos = worldpos_offset(center,(a+b)*.5f,dim->chunk_size_m);
            piece.half = size*.5f;
            physics_add_box(&dim->physics,piece);
        };
        for (int axis = 0; axis < 3; ++axis) {
            Vector3 a = high, b = low;
            set(a,axis,component(bottom,axis));
            set(b,axis,component(top,axis));
            slab(low,a);
            slab(b,high);
            set(low,axis,component(bottom,axis));
            set(high,axis,component(top,axis));
        }
    }
}
}

void dimension_cut_wall(Dimension* dim, WorldPos center, Vector3 half) {
    if (!dim || std::min({half.x,half.y,half.z}) <= 0) return;
    const u32 count = dim->meshes.count;
    for (u32 i = 0; i < count; ++i) cut_mesh(dim,dim->meshes.data[i],center,half);
    cut_boxes(dim,center,half);
    if (dim->static_triangles.empty()) return;
    std::vector<StaticTriangle> original = std::move(dim->static_triangles);
    dim->static_triangles.clear();
    dim->large_triangles.clear();
    dim->triangle_chunks.clear();
    std::vector<Face> faces;
    for (const auto& t : original) {
        const Vector3 offset = world_delta_meters(t.origin,center,dim->chunk_size_m);
        faces.clear();
        if (!subtract({Vertex{t.a+offset,{}},Vertex{t.b+offset,{}},Vertex{t.c+offset,{}}},half,faces)) {
            dimension_add_static_triangle(dim,t.origin,t.a,t.b,t.c);
            continue;
        }
        for (const auto& f : faces) dimension_add_static_triangle(dim,t.origin,f[0].position-offset,f[1].position-offset,f[2].position-offset);
    }
}
}
