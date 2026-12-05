#include "demo/hub.h"
#include "demo/demo.h"
#include "demo/school_worlds.h"

#include <cmath>

namespace ol {
namespace {
struct Gate {
    const char* label;
    float angle;
    Color accent;
    PortalShape shape;
};
constexpr Color brass{205, 160, 93, 255}, moss{125, 179, 127, 255}, teal{103, 183, 187, 255};
constexpr Gate gates[]{
    {"Structure-X", 0, brass, PortalShape::flat}, {"Playground", -52, moss, PortalShape::flat},
    {"Hills", -85, moss, PortalShape::sphere},    {"Cave", -118, moss, PortalShape::flat},
    {"Flat 207", 46, teal, PortalShape::flat},    {"Dream Hub", 72, teal, PortalShape::flat},
    {"The Well", 98, teal, PortalShape::sphere},  {"White Room", 124, teal, PortalShape::flat},
    {"Isle", 150, teal, PortalShape::flat}};
constexpr u32 first_sign = 900;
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
              u32 texture = invalid_id, bool sign = false) const {
        MeshInstance mesh{};
        std::snprintf(mesh.name, sizeof(mesh.name), "%s", name);
        mesh.geometry = sign ? lettering : cube;
        mesh.origin = make_world_pos(id, pos, dim->chunk_size_m);
        mesh.se3 = MatrixMultiply(MatrixScale(size.x, size.y, size.z), MatrixRotateY(yaw));
        mesh.bounds_radius = Vector3Length(size) * 0.5f;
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

PortalFrame frame(const Station& station, Vector3 pos, float yaw, Vector3 half) {
    return {make_world_pos(station.id, pos, station.dim->chunk_size_m),
            MatrixMultiply(MatrixScale(half.x, half.y, half.z), MatrixRotateY(yaw))};
}
Vector3 offset(Vector3 origin, float yaw, Vector3 local) {
    return origin + Vector3Transform(local, MatrixRotateY(yaw));
}
void gateway(const Station& s, Vector3 pos, float yaw, Vector3 half, int label, Color accent, PortalShape shape,
             bool large) {
    constexpr Color dark{58, 64, 72, 255};
    const float t = large ? 0.18f : 0.07f;
    if (shape == PortalShape::flat) {
        for (int side : {-1, 1}) {
            s.part("portal jamb", offset(pos, yaw, {side * (half.x + t * 0.5f), 0, 0}),
                   {t, half.y * 2, t * 1.6f}, yaw, dark, true);
            s.part("inlaid portal trim", offset(pos, yaw, {side * (half.x + t * 0.55f), 0, t * 0.84f}),
                   {t * 0.35f, half.y * 2, 0.025f}, yaw, accent);
        }
        s.part("portal lintel", offset(pos, yaw, {0, half.y + t * 0.5f, 0}), {2 * half.x + 2 * t, t, t * 1.6f},
               yaw, dark);
    } else {
        s.part("orb plinth", offset(pos, yaw, {0, -half.y - 0.08f, 0}), {half.x * 1.4f, 0.16f, half.x * 1.4f},
               yaw, dark, true);
    }
    s.part(signs[label], offset(pos, yaw, {0, half.y + (large ? 0.45f : 0.22f), 0.04f}),
           {large ? 3.1f : 1.85f, large ? 0.55f : 0.33f, 1}, yaw, WHITE, false, first_sign + label, true);
}
void build_districts(const Station& hub) {
    const Color bronze{171, 118, 62, 255}, basalt{60, 69, 80, 255}, brick{154, 92, 76, 255};
    // Paired ribs decrease in size toward the Structure-X aperture. Their
    // clear span stays wider than the door, so the actual destination is visible.
    for (int i = 0; i < 3; ++i) {
        const float z = -9.f - 2.f * i, span = 3.9f - .55f * i, height = 5.2f - .5f * i;
        for (int side : {-1, 1}) {
            hub.part("folded bronze arcade", {side * span, height * .5f, z}, {.36f, height, .42f}, 0, basalt,
                     true);
            hub.part("arcade inner lining", {side * (span - .19f), height * .5f, z}, {.055f, height, .36f}, 0,
                     bronze);
        }
        hub.part("arcade soffit", {0, height, z}, {2 * span + .35f, .38f, .46f}, 0, basalt);
        hub.part("bronze soffit lining", {0, height - .21f, z}, {2 * span, .045f, .36f}, 0, bronze);
    }
    for (int gate = 1; gate <= 8; ++gate) {
        const float angle = gates[gate].angle * DEG2RAD, yaw = -angle;
        const Vector3 anchor{14 * std::sin(angle), 0, -14 * std::cos(angle)};
        if (gate <= 3) {
            // Stepped basalt and planted stone terraces echo Hills and Cave.
            for (int side : {-1, 1}) {
                for (int tier = 0; tier < 3; ++tier) {
                    const float h = .40f + .36f * tier;
                    auto at = offset(anchor, yaw, {side * (2.35f + tier * .42f), h * .5f, -1.8f - tier * .65f});
                    hub.part("basalt terrace", at, {1.2f, h, 2.5f}, yaw, basalt, true, render_texture_stone);
                    at.y = h + .06f;
                    hub.part("moss cap", at, {1.22f, .12f, 2.52f}, yaw, {105, 152, 103, 255}, false,
                             render_texture_grass);
                }
            }
        } else {
            // Recessed windows and continuous eaves give each School doorway
            // a street frontage. The five houses follow the curve of the rotunda.
            for (int side : {-1, 1}) {
                hub.part("school station facade", offset(anchor, yaw, {side * 2.45f, 1.8f, -.78f}),
                         {1.88f, 3.6f, .48f}, yaw, brick, true);
                hub.part("school station window", offset(anchor, yaw, {side * 2.45f, 1.92f, -.525f}),
                         {1.30f, 1.35f, .05f}, yaw, {69, 113, 126, 255});
                for (int row : {-1, 0, 1})
                    hub.part("painted sash", offset(anchor, yaw, {side * 2.45f, 1.92f + row * .65f, -.48f}),
                             {1.36f, .07f, .09f}, yaw, {227, 211, 176, 255});
                hub.part("window mullion", offset(anchor, yaw, {side * 2.45f, 1.92f, -.48f}),
                         {.07f, 1.35f, .09f}, yaw, {227, 211, 176, 255});
            }
            hub.part("school station eaves", offset(anchor, yaw, {0, 4.06f, -.78f}), {7, .24f, 1.05f}, yaw,
                     {65, 93, 94, 255});
        }
    }
    // The central stone ring and the radial inlay locate the hub spawn.
    for (int i = 0; i < 16; ++i) {
        const float a = 2 * PI * i / 16;
        hub.part("compass ring", {2.65f * std::sin(a), .018f, -2.65f * std::cos(a)}, {1.07f, .012f, .12f}, -a,
                 {179, 156, 112, 255});
    }
}
} // namespace

void register_hub_signs(RenderState* renderer) {
    const Font font = GetFontDefault();
    for (u32 i = 0; i < std::size(signs); ++i) {
        Image image = GenImageColor(384, 68, {27, 39, 47, 255});
        const float height = 36;
        const auto size = MeasureTextEx(font, signs[i], height, 2);
        ImageDrawTextEx(&image, font, signs[i], {(384 - size.x) * 0.5f, (68 - height) * 0.5f}, height, 2,
                        {240, 231, 201, 255});
        int bytes = 0;
        unsigned char* png = ExportImageToMemory(image, ".png", &bytes);
        if (png) {
            renderer_register_texture(renderer, first_sign + i, png, bytes);
            MemFree(png);
        }
        UnloadImage(image);
    }
}

void build_portal_hub(DemoApp* app, u32 playground_id, float hills_floor) {
    const u32 id = app->hub_dimension;
    auto station = [&](u32 index) {
        auto* dim = world_get_dimension(&app->world, index);
        return Station{dim, index, add_shape(dim, make_box_geometry("portal architecture", {1, 1, 1})),
                       sign_geometry(dim)};
    };
    const Station hub = station(id);
    hub.dim->sky_top = {87, 123, 154, 255};
    hub.dim->sky_bottom = {215, 206, 176, 255};
    hub.dim->ambient = 0.66f;
    hub.part("concourse foundation", {0, -0.4f, 0}, {42, 0.8f, 42}, 0, {172, 175, 165, 255}, true,
             render_texture_stone);
    // Brass inlays lead from the rotunda to each district; the open nave keeps
    // every destination visible while walking between platforms.
    for (int i = 0; i < 9; ++i) {
        const Gate& gate = gates[i];
        const float theta = gate.angle * DEG2RAD, yaw = -theta;
        const Vector3 position{14 * std::sin(theta), 1.55f, -14 * std::cos(theta)};
        const Vector3 half =
            gate.shape == PortalShape::sphere ? Vector3{1.52f, 1.52f, 1.52f} : Vector3{1.35f, 1.55f, 1};
        hub.part("concourse inlay", {position.x * .55f, .009f, position.z * .55f}, {.13f, .015f, 9.0f}, yaw,
                 gate.accent);
        hub.part("station threshold", offset(position, yaw, {0, -1.52f, 1.2f}), {4.65f, .05f, 2.6f}, yaw,
                 {112, 128, 130, 255}, false, render_texture_stone);
        gateway(hub, position, yaw, half, i, gate.accent, gate.shape, true);
        const u32 other_id = i == 0   ? app->structure_dimensions[0]
                             : i == 1 ? playground_id
                             : i == 2 ? app->hills_dimension
                             : i == 3 ? app->cave_dimension
                                      : app->school_dimensions[i - 4];
        const Station dest = station(other_id);
        Vector3 arrival{};
        float out_yaw = 0;
        if (i == 0) {
            arrival = {-1.20f, 1.32f, 0};
            out_yaw = PI * .5f;
        } else if (i == 1) {
            arrival = {-5, 1.55f, 10};
            out_yaw = PI;
        } else if (i == 2) {
            arrival = {4, hills_floor + 1.55f, 12.5f};
            out_yaw = PI;
        } else if (i == 3) {
            arrival = {8, 1.55f, 31};
            out_yaw = PI;
        } else {
            // Keep return gates away from the original TLW player markers and room entrances.
            constexpr Vector3 entries[] = {{-2.1f, 1.25f, 1.55f},
                                           {3.2f, 1.25f, 3.3f},
                                           {2.0f, 1.55f, 1.1f},
                                           {3.2f, 1.25f, -3.2f},
                                           {2.4f, 1.25f, 0}};
            constexpr float outward[] = {PI * .5f, PI, 0, PI, 0};
            arrival = entries[i - 4];
            out_yaw = outward[i - 4];
        }
        const Vector3 other_half = i >= 4 && gate.shape == PortalShape::flat
                                       ? Vector3{.72f, 1.25f, 1}
                                       : (i == 0 ? Vector3{.78f, 1.32f, 1} : half);
        gateway(dest, arrival, out_yaw, other_half, 9, gate.accent, gate.shape, false);
        const auto a = frame(hub, position, yaw, half), b = frame(dest, arrival, out_yaw, other_half);
        dimension_add_portal(hub.dim, {gate.shape, a, b, true});
        dimension_add_portal(dest.dim, {gate.shape, b, a, true});
    }
    for (int i = 0; i < 3; ++i) {
        const int gate_index = i == 0 ? 2 : i == 1 ? 0 : 6;
        const float theta = gates[gate_index].angle * DEG2RAD, yaw = -theta;
        const Vector3 pos{18 * std::sin(theta), 0, -18 * std::cos(theta)};
        const Color accent = gates[gate_index].accent;
        for (int side : {-1, 1}) {
            hub.part("gallery pier", offset(pos, yaw, {side * 3.7f, 2.55f, 0}), {0.7f, 5.1f, 1.2f}, yaw, accent,
                     true, render_texture_stone);
        }
        hub.part("gallery entablature", offset(pos, yaw, {0, 5.1f, 0}), {8.6f, .6f, 1.6f}, yaw,
                 {70, 77, 76, 255});
        hub.part(signs[10 + i], offset(pos, yaw, {0, 5.12f, .815f}), {3.1f, .55f, 1}, yaw, WHITE, false,
                 first_sign + 10 + i, true);
    }
    build_districts(hub);
    for (int side : {-1, 1}) {
        hub.part("concourse parapet", {21.f * side, .4f, 0}, {.45f, .8f, 42}, 0, {97, 112, 118, 255}, true);
        hub.part("concourse parapet", {0, .4f, 21.f * side}, {42, .8f, .45f}, 0, {97, 112, 118, 255}, true);
    }
}
} // namespace ol
