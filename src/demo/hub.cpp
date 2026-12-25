#include "demo/hub.h"
#include "demo/demo.h"
#include "engine/assets.h"

#include <cmath>
#include <cstring>
#include <iomanip>
#include <vector>
#include <sstream>

namespace ol {
namespace {
constexpr Color brass{205, 160, 93, 255};
struct Gate {
    std::string destination, district, mounting;
    int sign = 0;
    float angle = 0, yaw = 0, depth = 0;
    Color accent{};
    PortalShape shape{};
    Vector3 half{}, arrival{};
};
const std::vector<Gate>& gates() {
    static const auto routes = [] {
        std::vector<Gate> result;
        const auto bytes = embedded_asset("hub/arrivals.olscene");
        std::istringstream input(std::string(bytes.begin(),bytes.end()));
        std::string line;
        while (std::getline(input,line)) {
            if (line.empty() || line.front() == '#') continue;
            std::istringstream row(line);
            Gate g;
            std::string shape;
            int red, green, blue;
            if (!(row >> g.sign >> std::quoted(g.destination) >> g.district >> g.angle >> shape >>
                  red >> green >> blue >> g.half.x >> g.half.y >> g.half.z >>
                  g.arrival.x >> g.arrival.y >> g.arrival.z >> g.yaw >> g.mounting >> g.depth) ||
                g.sign < 0 || g.sign >= 9 || (shape != "sphere" && shape != "door")) {
                TraceLog(LOG_ERROR, "Invalid Hub route: %s", line.c_str());
                continue;
            }
            g.accent = {u8(red),u8(green),u8(blue),255};
            g.shape = shape == "sphere" ? PortalShape::sphere : PortalShape::flat;
            result.push_back(std::move(g));
        }
        return result;
    }();
    return routes;
}

constexpr u32 first_sign = 900;
constexpr u32 floor_material = 914, window_material = 915, valley_panorama = 916;
constexpr float station_jamb = .18f;
constexpr const char* signs[]{"Structure-X", "Playground",  "Hills",      "Cave", "Flat 207",
                              "Dream Hub",   "The Well",    "White Room", "Isle", "Hub",
                              "OL",          "Structure-X", "School"};

u32 add_shape(Dimension* dim, MeshGeometry geometry) {
    const u32 id = dimension_add_geometry(dim, geometry);
    if (auto* g = arena_get(&dim->geometries, id))
        g->lod_geometry = id;
    return id;
}

u32 sign_geometry(Dimension* dim) {
    MeshGeometry g{};
    std::snprintf(g.name, sizeof(g.name), "station lettering");
    g.vertex_count = 4;
    g.vertices[0] = {-0.5f, -0.5f, 0};
    g.vertices[1] = {0.5f, -0.5f, 0};
    g.vertices[2] = {0.5f, 0.5f, 0};
    g.vertices[3] = {-0.5f, 0.5f, 0};
    g.has_uvs = true;
    g.triangle_count = 2;
    g.triangles[0] = {0, 1, 2};
    g.triangles[1] = {0, 2, 3};
    g.triangle_uvs[0].uv = {Vector2{0, 1}, Vector2{1, 1}, Vector2{1, 0}};
    g.triangle_uvs[1].uv = {Vector2{0, 1}, Vector2{1, 0}, Vector2{0, 0}};
    return add_shape(dim, g);
}

struct Station {
    Dimension* dim;
    u32 id, cube, lettering;
    void part(const char* name, Vector3 pos, Vector3 size, float yaw, Color color, bool solid = false,
              u32 texture = invalid_id, bool sign = false, u32 geometry = invalid_id) const {
        MeshInstance mesh{};
        std::snprintf(mesh.name, sizeof(mesh.name), "%s", name);
        mesh.geometry = id_valid(geometry) ? geometry : (sign ? lettering : cube);
        mesh.origin = make_world_pos(id, pos, dim->chunk_size_m);
        mesh.se3 = MatrixMultiply(MatrixScale(size.x, size.y, size.z), MatrixRotateY(yaw));
        mesh.bounds_radius = Vector3Length(size) * 0.5f;
        if (id_valid(geometry)) {
            const auto* g = arena_get(&dim->geometries, geometry);
            mesh.bounds_radius = 0;
            for (u32 i = 0; i < g->vertex_count; ++i)
                mesh.bounds_radius =
                    std::max(mesh.bounds_radius, Vector3Length(Vector3Transform(g->vertices[i], mesh.se3)));
        }
        mesh.draw_edges = false;
        mesh.lit = !sign;
        mesh.texture_id = texture;
        mesh.color = color;
        dimension_add_mesh(dim, mesh);
        if (solid) {
            BoxCollider box{};
            box.pos = mesh.origin;
            box.half = size * 0.5f;
            box.rotation = QuaternionFromAxisAngle({0, 1, 0}, yaw);
            box.axis_aligned = std::fabs(yaw) < 0.001f;
            physics_add_box(&dim->physics, box);
        }
    }
};

u32 foundation_geometry(Dimension* dim) {
    auto g = make_box_geometry("concourse paving", {1, 1, 1});
    g.has_uvs = true;
    for (u32 i = 0; i < g.triangle_count; ++i) {
        const auto t = g.triangles[i];
        const u16 vertices[] = {t.a, t.b, t.c};
        for (int v = 0; v < 3; ++v) {
            const Vector3 p = g.vertices[vertices[v]];
            g.triangle_uvs[i].uv[v] = {p.x + .5f, p.z + .5f};
        }
    }
    return add_shape(dim, g);
}

// Elliptical masonry arch with separate inner and outer mouldings. Both the
// flat ends and the columns terminate at the spring line.
u32 arch_band(Dimension* dim, float rx, float ry, float thickness, float depth) {
    MeshGeometry g{};
    std::snprintf(g.name, sizeof(g.name), "arcade vault");
    constexpr int spans = 16;
    auto quad = [&](int a, int b, int c, int d) {
        g.triangles[g.triangle_count++] = {u16(a), u16(b), u16(c)};
        g.triangles[g.triangle_count++] = {u16(a), u16(c), u16(d)};
    };
    for (int i = 0; i <= spans; ++i) {
        const float a = PI * i / spans;
        for (float z : {depth * .5f, -depth * .5f}) {
            g.vertices[g.vertex_count++] = {rx * std::cos(a), ry * std::sin(a), z};
            g.vertices[g.vertex_count++] = {(rx + thickness) * std::cos(a), (ry + thickness) * std::sin(a), z};
        }
        if (!i)
            continue;
        const int k = 4 * (i - 1);
        quad(k, k + 1, k + 5, k + 4);     // front
        quad(k + 2, k + 6, k + 7, k + 3); // back
        quad(k, k + 4, k + 6, k + 2);     // intrados
        quad(k + 1, k + 3, k + 7, k + 5); // extrados
    }
    quad(0, 2, 3, 1);
    quad(4 * spans, 4 * spans + 1, 4 * spans + 3, 4 * spans + 2);
    return add_shape(dim, g);
}

PortalFrame frame(const Station& station, Vector3 pos, float yaw, Vector3 half) {
    return {make_world_pos(station.id, pos, station.dim->chunk_size_m),
            MatrixMultiply(MatrixScale(half.x, half.y, half.z), MatrixRotateY(yaw))};
}
Vector3 offset(Vector3 origin, float yaw, Vector3 local) {
    return origin + Vector3Transform(local, MatrixRotateY(yaw));
}
void gateway(const Station& s, Vector3 pos, float yaw, Vector3 half, int label, Color accent, PortalShape shape,
             bool large, bool canopy = false) {
    constexpr Color stone{85, 99, 100, 255};
    constexpr float sign_aspect = 9.f / 48.f;
    const float t = large ? station_jamb : .07f;
    const auto local = [&](Vector3 p) { return offset(pos, yaw, p); };
    if (shape == PortalShape::flat) {
        for (int side : {-1, 1}) {
            s.part("portal jamb", local({side * (half.x + t * .5f), 0, 0}), {t, 2 * half.y, t * 1.6f}, yaw,
                   stone, true);
            s.part("bronze door stop", local({side * (half.x + t * .5f), 0, t * .8f + .015f}),
                   {t * .48f, 2 * half.y, .03f}, yaw, accent);
        }
        const float beam = large ? .40f : .16f;
        // At small destination doors, hang the sign under the existing header
        // to stay inside the authored ceiling rather than drawing through it.
        const float y = large ? half.y + beam * .5f : half.y - beam * .5f;
        const float z = large ? 0 : t * 1.6f;
        s.part("door head", local({0, y, z}), {2 * half.x + (large ? 2 * t : 0), beam, t * 1.6f}, yaw, stone);
        const float width = large ? std::min(2.08f, 2 * (half.x + t) - .04f) : .84f;
        s.part(signs[label], local({0, y, z + t * .8f + .003f}),
               {width, width * sign_aspect, 1}, yaw, WHITE, false, first_sign + label, true);
    } else if (canopy) {
        // A street bay has glazed windows on both sides. Hang its plate from
        // the canopy instead of placing a marker post through the windowsill.
        const float y = 3.27f - half.y;
        s.part("enamel suspension", local({0, y + .20f, .16f}), {.12f, .06f, .08f}, yaw, accent);
        s.part("orb marker enamel", local({0, y, .16f}), {1.82f, .34f, .08f}, yaw, stone);
        s.part(signs[label], local({0, y, .203f}), {1.76f, 1.76f * sign_aspect, 1}, yaw, WHITE,
               false, first_sign + label, true);
    } else {
        // Mount sphere signs beside the aperture. Its silhouette and the route
        // through the center stay clear from either direction.
        const float width = large ? 1.50f : .81f, height = width * sign_aspect;
        const float x = half.x + width * .5f + .1f;
        const float floor = -half.y;
        const float stand = large ? 1.43f : 1.12f;
        s.part("orb marker post", local({x, floor + stand * .5f, .1f}), {.09f, stand, .09f}, yaw, stone);
        s.part("orb marker enamel", local({x, floor + stand + height * .5f, .1f}), {width, height, .08f}, yaw,
               stone);
        s.part(signs[label], local({x, floor + stand + height * .5f, .143f}), {width, height, 1}, yaw, WHITE,
               false, first_sign + label, true);
    }
}

void build_districts(const Station& hub) {
    constexpr Color limestone{199, 182, 151, 255}, basalt{80, 95, 98, 255};
    constexpr Color bronze{187, 139, 84, 255}, copper{82, 130, 120, 255};
    for (int i = 0; i < 3; ++i) {
        const float z = -8.6f - i * 2.05f, radius = 3.32f - .41f * i;
        const float spring = 2.85f, rise = 2.52f - .28f * i, depth = .58f;
        for (int side : {-1, 1}) {
            const float x = side * (radius + .19f);
            hub.part("arcade plinth", {x, .16f, z}, {.58f, .32f, .78f}, 0, limestone, true);
            hub.part("arcade pier", {x, (spring + .32f) * .5f, z}, {.38f, spring - .32f, depth}, 0, basalt,
                     true, render_texture_stone);
            hub.part("pier brass fillet", {x, (spring + .32f) * .5f, z + depth * .5f + .013f},
                     {.055f, spring - .32f, .026f}, 0, bronze);
        }
        hub.part("vault voussoirs", {0, spring, z}, {1, 1, 1}, 0, basalt, false, render_texture_stone, false,
                 arch_band(hub.dim, radius + .075f, rise + .075f, .305f, depth));
        hub.part("vault brass reveal", {0, spring, z}, {1, 1, 1}, 0, bronze, false, invalid_id, false,
                 arch_band(hub.dim, radius, rise, .075f, depth));
    }

    // The textured window replaces the missing front of this shell. Both
    // surfaces meet the jamb; there are no overlapping planes behind the glass.
    auto shell = make_box_geometry("station side and back walls", {1, 1, 1});
    for (u32 i = 2; i + 2 < shell.triangle_count; ++i)
        shell.triangles[i] = shell.triangles[i + 2];
    shell.triangle_count -= 2;
    const auto wall_shell = add_shape(hub.dim, shell);
    for (const Gate& gate : gates()) {
        if (gate.district == "arcade") continue;
        const float angle = gate.angle * DEG2RAD, yaw = -angle;
        const Vector3 anchor{14 * std::sin(angle), 0, -14 * std::cos(angle)};
        auto at = [&](float x, float y, float z) { return offset(anchor, yaw, {x, y, z}); };
        if (gate.district == "terraces") {
            for (int side : {-1, 1}) {
                const float x = side * 2.48f;
                hub.part("terrace footing", at(x, .10f, -1.7f), {1.36f, .20f, 2.42f}, yaw, basalt, true);
                hub.part("basalt garden wall", at(x, .47f, -1.7f), {1.26f, .54f, 2.32f}, yaw, limestone, true,
                         render_texture_stone);
                hub.part("planter rim", at(x, .79f, -1.7f), {1.34f, .10f, 2.4f}, yaw, basalt);
                hub.part("raised moss bed", at(x, .875f, -1.7f), {1.14f, .07f, 2.2f}, yaw, {162, 184, 130, 255},
                         false, render_texture_grass);
            }
        } else {
            // Each wing is 1.50 m wide. The bays taper around the curve and
            // leave a pedestrian alley between adjacent buildings.
            for (int side : {-1, 1}) {
                const float x = side * 2.28f;
                hub.part("school arcade masonry", at(x, 1.65f, -.51f), {1.5f, 3.3f, 1.02f}, yaw,
                         {180, 120, 89, 255}, true, render_texture_stone, false, wall_shell);
                hub.part("glazed station bay", at(x, 1.65f, 0), {1.5f, 3.3f, 1}, yaw, WHITE, false,
                         window_material, false, hub.lettering);
                hub.part("station window sill", at(x, .96f, .065f), {1.36f, .055f, .13f}, yaw, limestone);
            }
            if (gate.shape == PortalShape::flat) {
                const float reveal = gate.half.x + station_jamb;
                for (int side : {-1, 1})
                    hub.part("stone door reveal", at(side * (1.53f + reveal) * .5f, 1.65f, -.51f),
                             {1.53f - reveal, 3.30f, 1.02f}, yaw, limestone, true);
                hub.part("transom", at(0, 3.10f, -.51f), {2 * reveal, .40f, 1.02f}, yaw, limestone);
                hub.part("station cornice", at(0, 3.40f, -.51f), {6.06f, .20f, 1.02f}, yaw, limestone);
            } else {
                for (int side : {-1, 1})
                    hub.part("station cornice", at(side * 2.28f, 3.40f, -.51f), {1.5f, .20f, 1.02f}, yaw,
                             limestone);
            }
            hub.part("canopy fascia", at(0, 3.62f, -.46f), {6.10f, .24f, 1.62f}, yaw, copper);
            hub.part("canopy coping", at(0, 3.785f, -.46f), {6.18f, .09f, 1.68f}, yaw, limestone);
        }
    }
}
} // namespace

void register_hub_signs(RenderState* renderer) {
    auto add = [&](u32 id, const char* path) {
        const auto bytes = embedded_asset(path);
        if (!bytes.empty()) renderer_register_texture(renderer,id,bytes.data(),static_cast<int>(bytes.size()));
    };
    for (u32 i = 0; i < std::size(signs); ++i) {
        char name[48];
        std::snprintf(name, sizeof(name), "hub/sign_%u.png", i);
        add(first_sign + i, name);
    }
    add(floor_material, "hub/concourse.png");
    add(window_material, "hub/station_window.png");
    add(valley_panorama, "hub/valley.png");
}

namespace {
Station station(Dimension* dim, u32 id) {
    return {dim, id, add_shape(dim, make_box_geometry("portal architecture", {1, 1, 1})), sign_geometry(dim)};
}

// The architecture is reusable without the routes. An editor-created hub
// must never cut doors into, or place return gates in, the existing areas.
void build_concourse(const Station& hub, World* routes, float hills_floor) {
    hub.dim->portal_meshes_immutable = routes != nullptr;
    hub.dim->sky_top = {149, 183, 192, 255};
    hub.dim->sky_bottom = {221, 216, 191, 255};
    hub.dim->sky_texture_id = valley_panorama;
    hub.dim->ambient = 0.66f;
    hub.part("concourse foundation", {0, -.40f, 0}, {42, .80f, 42}, 0, WHITE, true, floor_material, false,
             foundation_geometry(hub.dim));
    for (const Gate& gate : gates()) {
        const float theta = gate.angle * DEG2RAD, yaw = -theta;
        const Vector3 half = gate.half;
        const Vector3 position{14 * std::sin(theta), half.y, -14 * std::cos(theta)};
        gateway(hub, position, yaw, half, gate.sign, gate.accent, gate.shape, true, gate.district == "street");
        if (!routes) continue;
        u32 destination = invalid_id;
        for (u32 slot = 0; slot < routes->dimensions.count; ++slot)
            if (routes->dimensions.data[slot].name == gate.destination) {
                destination = arena_id_at_slot(&routes->dimensions,slot);
                break;
            }
        if (destination == invalid_id) {
            TraceLog(LOG_ERROR, "Missing Hub destination %s", gate.destination.c_str());
            continue;
        }
        const Station dest = station(world_get_dimension(routes, destination), destination);
        Vector3 arrival = gate.arrival;
        const float out_yaw = gate.yaw * DEG2RAD;
        if (gate.mounting == "terrain") arrival.y += hills_floor;
        if (gate.depth > 0) {
            const auto center = make_world_pos(destination,arrival,dest.dim->chunk_size_m);
            const bool along_x = std::abs(std::sin(out_yaw)) > .5f;
            const Vector3 cut = along_x ? Vector3{gate.depth,half.y,half.x} : Vector3{half.x,half.y,gate.depth};
            dimension_cut_wall(dest.dim,center,cut);
            if (gate.mounting == "wall") {
                const auto plaque = [&](float depth) { return offset(arrival,out_yaw,{half.x+.34f,.20f,depth}); };
                dest.part("station plaque",plaque(.015f),{.56f,.22f,.03f},out_yaw,{60,72,71,255});
                dest.part(signs[9],plaque(.033f),{.52f,.12f,1},out_yaw,WHITE,false,first_sign+9,true);
            }
        } else if (gate.mounting != "existing") {
            gateway(dest,arrival,out_yaw,half,9,gate.accent,gate.shape,false);
        }
        const auto a = frame(hub, position, yaw, half), b = frame(dest, arrival, out_yaw, half);
        dimension_add_portal(hub.dim, {gate.shape, a, b, true});
        dimension_add_portal(dest.dim, {gate.shape, b, a, true});
    }
    build_districts(hub);
    // Signs sit between approaches, leaving all nine straight walking routes clear.
    constexpr float district_angles[] = {-68, 29, 59};
    for (int i = 0; i < 3; ++i) {
        const float a = district_angles[i] * DEG2RAD;
        const Vector3 point{9.72f * std::sin(a), 0, -9.72f * std::cos(a)};
        auto at = [&](float x, float y, float z) { return offset(point, -a, {x, y, z}); };
        for (int side : {-1, 1})
            hub.part("wayfinding post", at(side * .67f, .58f, 0), {.06f, 1.16f, .08f}, -a, brass);
        hub.part("wayfinding panel", at(0, 1.33f, 0), {1.98f, .34f, .10f}, -a, {57, 76, 74, 255});
        hub.part(signs[10 + i], at(0, 1.33f, .053f), {1.98f, .34f, 1}, -a, WHITE, false, first_sign + 10 + i,
                 true);
    }
    for (int side : {-1, 1}) {
        hub.part("concourse parapet", {20.8f * side, .4f, 0}, {.4f, .8f, 42}, 0, {131, 143, 136, 255}, true);
        hub.part("concourse parapet", {0, .4f, 20.8f * side}, {41.2f, .8f, .4f}, 0, {131, 143, 136, 255}, true);
        hub.part("parapet coping", {20.8f * side, .855f, 0}, {.48f, .11f, 42.08f}, 0, {202, 190, 155, 255});
        hub.part("parapet coping", {0, .855f, 20.8f * side}, {41.12f, .11f, .48f}, 0, {202, 190, 155, 255});
    }
    // The complete 42 m plaza fits inside a single cascade volume. Collect
    // every mesh's chunk, including the foundation below the spawn plane.
    float radius_squared = 0;
    for (u32 i = 0; i < hub.dim->chunks.count; ++i) {
        const auto& chunk = hub.dim->chunks.data[i];
        if (!chunk.mesh_count) continue;
        const auto c = chunk.coord;
        radius_squared = std::max(radius_squared, static_cast<float>(c.x * c.x + c.y * c.y + c.z * c.z));
    }
    hub.dim->fixed_lighting_radius_chunks = std::ceil(std::sqrt(radius_squared));
}
} // namespace

void build_hub_template(Dimension* dim, u32 id) {
    build_concourse(station(dim, id), nullptr, 0);
}

void build_portal_hub(DemoApp* app, float hills_floor) {
    const u32 id = app->hub_dimension;
    build_concourse(station(world_get_dimension(&app->world, id), id), &app->world, hills_floor);
}
} // namespace ol
