#include "demo/structure_x.h"
#include "demo/demo.h"
#include "demo/structure_x_puzzles.h"
#include "engine/portal.h"
#include "resource_tree.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <sstream>
#include <string_view>

namespace ol {
namespace {

void sync_room(DemoApp *app, int level);
void install_warp(DemoApp *app);
constexpr const char *tags[] = {"lvl0", "test0", "yn0", "liminal0", "neu", "fs0"};
constexpr const char *names[] = {"Starting corridor", "Test chamber",      "Apartment",
                                 "Liminal space",     "Recursive portals", "Symbol puzzles"};
constexpr int codes[] = {0, 1, 2, 3, 10, 900};
constexpr Vector3 destinations[] = {{0, 1.15f, 33}, {3, 1.15f, -3}, {0, 1.15f, 0},
                                    {0, 1.15f, 0},  {0, 1.15f, 0},  {0, 1.15f, 0}};
constexpr const char *item_paths[] = {"good", "evil", "ball1", "ball2", "ball3", "cube"};
constexpr int item_sources[] = {0, 0, 1, 1, 1, 1};
constexpr Color item_colors[] = {WHITE, WHITE, WHITE, {105, 101, 255, 255}, {0, 255, 16, 255}, WHITE};

const ResourceNode *resource(const std::string &name) {
    const std::string path = "structure_x/" + name;
    for (unsigned i = 0; i < g_resource_nodes_count; ++i)
        if (g_resource_nodes[i].data && path == g_resource_nodes[i].path)
            return &g_resource_nodes[i];
    return nullptr;
}
struct Reader {
    const unsigned char *data;
    size_t remaining;
    bool valid = true;
    template <typename T> T read() {
        T value{};
        if (remaining < sizeof(T)) {
            valid = false;
            return value;
        }
        std::memcpy(&value, data, sizeof(T));
        data += sizeof(T);
        remaining -= sizeof(T);
        return value;
    }
    std::string string() {
        auto n = read<u16>();
        if (remaining < n) {
            valid = false;
            return {};
        }
        std::string s(reinterpret_cast<const char *>(data), n);
        data += n;
        remaining -= n;
        return s;
    }
};
struct Part {
    std::string path;
    Color color{};
    u32 texture = invalid_id;
    Vector3 center{};
    float radius = 0;
    MeshGeometry geometry{};
};
struct RoomAsset {
    std::vector<Part> parts;
    std::vector<BoxCollider> boxes;
    std::vector<std::array<Vector3, 3>> triangles;
    std::map<std::string, Matrix> transforms;
};

Matrix from_columns(Vector3 x, Vector3 y, Vector3 z, Vector3 origin = {}) {
    return {x.x, y.x, z.x, origin.x, x.y, y.y, z.y, origin.y, x.z, y.z, z.z, origin.z, 0, 0, 0, 1};
}
Vector3 position(Matrix m) { return {m.m12, m.m13, m.m14}; }
Matrix transform(const RoomAsset &a, const std::string &path) {
    auto it = a.transforms.find(path);
    return it == a.transforms.end() ? MatrixIdentity() : it->second;
}
const RoomAsset &room_asset(int level) {
    static std::array<RoomAsset, 6> rooms;
    auto &a = rooms[level];
    if (!a.parts.empty())
        return a;
    const auto *file = resource(std::string(tags[level]) + ".sx");
    if (!file || *file->len < 21 || std::memcmp(file->data, "SX02", 4) != 0)
        return a;
    Reader r{file->data + 4, static_cast<size_t>(*file->len) - 5};
    const u32 nm = r.read<u32>(), nb = r.read<u32>(), nn = r.read<u32>(), nt = r.read<u32>();
    for (u32 i = 0; i < nm && r.valid; ++i) {
        auto &p = a.parts.emplace_back();
        p.path = r.string();
        p.color = r.read<Color>();
        const u16 texture = r.read<u16>();
        p.texture = texture ? texture : invalid_id;
        auto &g = p.geometry;
        g.vertex_count = r.read<u16>();
        g.triangle_count = r.read<u16>();
        g.has_uvs = true;
        if (g.vertex_count > max_vertices_per_geometry || g.triangle_count > max_triangles_per_geometry ||
            !g.vertex_count) {
            r.valid = false;
            break;
        }
        Vector3 lo{}, hi{};
        for (u32 v = 0; v < g.vertex_count; ++v) {
            g.vertices[v] = r.read<Vector3>();
            lo = v ? Vector3Min(lo, g.vertices[v]) : g.vertices[v];
            hi = v ? Vector3Max(hi, g.vertices[v]) : g.vertices[v];
        }
        p.center = (lo + hi) * 0.5f;
        for (u32 v = 0; v < g.vertex_count; ++v) {
            g.vertices[v] = g.vertices[v] - p.center;
            p.radius = std::max(p.radius, Vector3Length(g.vertices[v]));
        }
        for (u32 t = 0; t < g.triangle_count; ++t) {
            g.triangles[t] = r.read<Triangle>();
            for (int v = 0; v < 3; ++v)
                g.triangle_uvs[t].uv[v] = r.read<Vector2>();
        }
    }
    for (u32 i = 0; i < nb && r.valid; ++i) {
        auto &b = a.boxes.emplace_back();
        b.pos.local = r.read<Vector3>();
        b.half = r.read<Vector3>() * 0.5f;
        b.rotation = r.read<Quaternion>();
        b.axis_aligned = false;
    }
    for (u32 i = 0; i < nn && r.valid; ++i) {
        auto key = r.string();
        auto x = r.read<Vector3>();
        auto y = r.read<Vector3>();
        auto z = r.read<Vector3>();
        auto p = r.read<Vector3>();
        a.transforms.emplace(std::move(key), from_columns(x, y, z, p));
    }
    for (u32 i = 0; i < nt && r.valid; ++i)
        a.triangles.push_back(r.read<std::array<Vector3, 3>>());
    if (!r.valid || r.remaining) {
        TraceLog(LOG_ERROR, "Invalid Structure-X level %s", tags[level]);
        a = {};
    }
    return a;
}

bool under(std::string_view path, std::string_view root) {
    return path == root || (path.size() > root.size() && path.starts_with(root) && path[root.size()] == '/');
}
int item_for(std::string_view path) {
    for (int i = 0; i < 6; ++i)
        if (under(path, item_paths[i]))
            return i;
    return -1;
}
int level_for(const DemoApp *app, u32 id) {
    if (!app)
        return -1;
    for (int n = 0; n < 6; ++n)
        if (app->structure_dimensions[n] == id)
            return n;
    return -1;
}
Vector3 meters(WorldPos pos, float chunk) {
    WorldPos origin{};
    origin.dimension = pos.dimension;
    return world_delta_meters(pos, origin, chunk);
}
void note(StructureXState &sx, const char *text) {
    sx.feedback = text;
    sx.feedback_time = 1.7f;
}
void instantiate(Dimension *dim, StructureMeshRef &ref, int level, const DemoApp *app, Vector3 offset) {
    MeshInstance m{};
    std::snprintf(m.name, sizeof(m.name), "SX %s", ref.path.c_str());
    m.geometry = ref.geometry;
    m.origin =
        make_world_pos(app->structure_dimensions[level], ref.authored_center + offset, dim->chunk_size_m);
    m.color = ref.tint;
    m.texture_id = ref.texture;
    m.ray_only = ref.path == "water_outline";
    m.draw_edges = false;
    m.bounds_radius = ref.bounds_radius;
    ref.mesh = dimension_add_mesh(dim, m);
}
void add_part(DemoApp *app, Dimension *dim, int level, const Part &p) {
    StructureMeshRef ref{};
    ref.path = p.path;
    ref.authored_geometry = &p.geometry;
    ref.authored_center = p.center;
    ref.texture = p.texture;
    ref.tint = p.color;
    ref.bounds_radius = p.radius;
    ref.geometry = dimension_add_geometry(dim, p.geometry);
    auto *g = arena_get(&dim->geometries, ref.geometry);
    if (!g) {
        TraceLog(LOG_ERROR, "Structure-X geometry capacity, %s", tags[level]);
        return;
    }
    g->lod_geometry = ref.geometry;
    const int item = item_for(p.path);
    if (item >= 0)
        ref.tint = item_colors[item];
    if (item < 0 && !under(p.path, "port_cube"))
        instantiate(dim, ref, level, app, {});
    app->structure_x.rooms[level].meshes.push_back(std::move(ref));
}
WorldPos wp(const DemoApp *app, int level, Vector3 pos) {
    return make_world_pos(app->structure_dimensions[level], pos, 16.0f);
}
PortalFrame flat_frame(const DemoApp *app, int level, Matrix m, Vector2 half) {
    const Vector3 pos = position(m);
    m.m12 = m.m13 = m.m14 = 0;
    m.m0 *= half.x;
    m.m1 *= half.x;
    m.m2 *= half.x;
    m.m4 *= half.y;
    m.m5 *= half.y;
    m.m6 *= half.y;
    return {wp(app, level, pos), m};
}
Portal sphere_portal(DemoApp *app, int level, Vector3 a, int dst, Vector3 b, bool enabled) {
    Portal portal{};
    portal.shape = PortalShape::sphere;
    portal.source = {wp(app, level, a), MatrixIdentity()};
    portal.destination = {wp(app, dst, b), portal.source.basis};
    portal.enabled = enabled;
    return portal;
}
void scene_portals(DemoApp *app, Dimension *dim, int level, const RoomAsset &asset) {
    auto &room = app->structure_x.rooms[level];
    auto assign = [&](int index, const Portal &p) {
        auto &id = room.portals[index];
        if (id < dim->portals.size())
            dim->portals[id] = p;
        else
            id = dimension_add_portal(dim, p);
    };
    if (level == 1) {
        for (int i = 0; i < 4; ++i) {
            const int other[] = {1, 0, 3, 2};
            const Matrix a = transform(asset, "spacecut" + std::to_string(i + 1));
            const Matrix b = transform(asset, "spacecut" + std::to_string(other[i] + 1));
            Portal p{};
            p.source = flat_frame(app, level, a, {0.5f, 0.5f});
            p.destination = flat_frame(app, level, b, {0.5f, 0.5f});
            p.enabled = false;
            assign(i, p);
        }
        for (int i = 0; i < 2; ++i) {
            auto path = "portal" + std::to_string(i + 1);
            assign(4 + i, sphere_portal(app, level, position(transform(asset, path)), level,
                                        position(transform(asset, path + "/dest")), i == 1));
        }
    }
    if (level == 4) {
        for (int i = 0; i < 2; ++i) {
            auto a = transform(asset, "sc3_" + std::to_string(i + 1) + "/p");
            auto b = transform(asset, "sc3_" + std::to_string(2 - i) + "/p");
            Portal p{};
            p.source = flat_frame(app, level, a, {0.5f, 0.875f});
            p.destination = flat_frame(app, level, b, {0.5f, 0.875f});
            assign(i, p);
        }
    }
}
std::map<std::string, Sound> sounds;
std::string ambient;
bool own_audio = false;
Sound source_sound(const std::string &name) {
    if (!IsWindowReady())
        return {};
    if (!IsAudioDeviceReady()) {
        InitAudioDevice();
        own_audio = IsAudioDeviceReady();
    }
    if (!IsAudioDeviceReady())
        return {};
    auto [it, inserted] = sounds.try_emplace(name);
    if (inserted)
        if (const auto *res = resource(name + ".wav")) {
            Wave wave = LoadWaveFromMemory(".wav", res->data, static_cast<int>(*res->len));
            if (wave.frameCount) {
                it->second = LoadSoundFromWave(wave);
                UnloadWave(wave);
            }
        }
    return it->second;
}
void play(const char *name, float volume = 0.45f) {
    Sound snd = source_sound(name);
    if (snd.frameCount) {
        SetSoundVolume(snd, volume);
        PlaySound(snd);
    }
}
} // namespace

const char *structure_x_level_name(int level) { return level >= 0 && level < 6 ? names[level] : "Structure-X"; }
Vector3 structure_x_spawn(int level) { return level == 1 ? Vector3{3, 0, -3} : Vector3{}; }
void register_structure_x_textures(RenderState *renderer) {
    register_puzzle_textures(renderer);
    for (int id = 128; id < 187; ++id) {
        std::string name = id >= 180 ? "sky" + std::to_string(id - 180) : "tex" + std::to_string(id);
        if (const auto *f = resource(name + ".png"))
            renderer_register_texture(renderer, id, f->data, static_cast<int>(*f->len));
    }
}
static void set_room_environment(Dimension *dim, int level) {
    dim->ambient = 0.69f;
    dim->sky_top = dim->sky_bottom = dim->fog_color =
        level == 3 ? Color{136, 136, 136, 255} : Color{166, 166, 166, 255};
    dim->sky_texture_id =
        level == 0 || level == 2 ? 181u : (level == 4 ? 139u : (level == 5 ? 181u : invalid_id));
}
void structure_x_build(DemoApp *app, Dimension *dim, int level) {
    if (!app || !dim || level < 0 || level >= 6)
        return;
    auto &sx = app->structure_x;
    if (!sx.initialized) {
        sx.initialized = true;
        for (int i = 0; i < 6; ++i) {
            auto &item = sx.items[i];
            item.level = item_sources[i];
            item.position = position(transform(room_asset(item.level), item_paths[i]));
        }
    }
    const auto &asset = room_asset(level);
    sx.rooms[level] = {};
    set_room_environment(dim, level);
    for (const auto &part : asset.parts)
        if (part.path != "water")
            add_part(app, dim, level, part);
    if (level == 3) {
        Matrix pose = transform(asset, "water");
        const Vector3 source = position(pose);
        dim->water.origin = wp(app, level, source);
        pose.m12 = pose.m13 = pose.m14 = 0;
        dim->water.basis = pose;
        for (const auto &part : asset.parts)
            if (part.path == "water") {
                const auto &g = part.geometry;
                for (u32 i = 0; i < g.triangle_count; ++i)
                    for (u16 v : {g.triangles[i].a, g.triangles[i].b, g.triangles[i].c}) {
                        Vector3 p = part.center + g.vertices[v] - source;
                        dim->water.vertices.push_back(p);
                    }
            }
    }
    for (int model_level = 0; model_level < 2; ++model_level)
        if (model_level != level) {
            for (const auto &part : room_asset(model_level).parts)
                if (item_for(part.path) >= 0 || under(part.path, "port_cube"))
                    add_part(app, dim, level, part);
        }
    for (auto b : asset.boxes) {
        b.pos = wp(app, level, b.pos.local);
        b.axis_aligned = std::fabs(b.rotation.w) > 0.99999f;
        physics_add_box(&dim->physics, b);
    }
    for (const auto &tri : asset.triangles)
        dimension_add_static_triangle(dim, wp(app, level, {}), tri[0], tri[1], tri[2]);
    scene_portals(app, dim, level, asset);
    sync_room(app, level);
    structure_x_build_lights(app, dim, level);
    if (level == 5)
        structure_x_puzzles_build(app, dim);
    if (level == sx.warp_from)
        install_warp(app);
}
void structure_x_stop_audio() {
    for (auto &[key, snd] : sounds)
        if (snd.frameCount)
            StopSound(snd);
    ambient.clear();
}
void structure_x_shutdown_audio() {
    structure_x_stop_audio();
    for (auto &[key, snd] : sounds)
        if (snd.frameCount)
            UnloadSound(snd);
    sounds.clear();
    if (own_audio && IsAudioDeviceReady())
        CloseAudioDevice();
    own_audio = false;
}
namespace {
constexpr const char *segments[10] = {"abcdef", "bc",     "abdeg", "abcdg",   "bcfg",
                                      "acdfg",  "acdefg", "abc",   "abcdefg", "abcdfg"};
constexpr const char *item_names[] = {"Good cube", "Evil cube", "Ball", "Blue ball", "Green ball", "Cube"};
int seg_index(std::string_view path) {
    auto n = path.find("/seg");
    if (n == path.npos)
        n = path.find("/7seg");
    if (n == path.npos)
        return -1;
    n = path.find("seg", n) + 3;
    return n < path.size() && path[n] >= '0' && path[n] <= '2' ? path[n] - '0' : -1;
}
void set_portal(Dimension *dim, u32 id, bool enabled) {
    if (dim && id < dim->portals.size())
        dim->portals[id].enabled = enabled;
}
void sync_room(DemoApp *app, int level) {
    auto &s = app->structure_x;
    auto &room = s.rooms[level];
    if (room.meshes.empty())
        return;
    auto *dim = world_get_dimension(&app->world, app->structure_dimensions[level]);
    if (!dim)
        return;
    if (level == 0)
        dim->sky_texture_id = 180u + s.sky;
    if (level != s.cube_level || (s.warp_to >= 0 && s.warp_time < 1.3f)) {
        if (room.cube_collider != invalid_id) {
            physics_remove_box(&dim->physics, room.cube_collider);
            room.cube_collider = invalid_id;
        }
    } else {
        auto *collider = arena_get(&dim->physics.boxes, room.cube_collider);
        if (collider)
            collider->pos = wp(app, level, s.cube_position);
        else {
            BoxCollider b{};
            b.pos = wp(app, level, s.cube_position);
            b.half = {.25f, .25f, .25f};
            room.cube_collider = physics_add_box(&dim->physics, b);
        }
    }
    if (level == 1) {
        for (int n = 0; n < 4; ++n)
            set_portal(dim, room.portals[n], s.tunnel_open);
        set_portal(dim, room.portals[4], s.portal_created && s.portal_open);
    }
    for (auto &ref : room.meshes) {
        const int item = item_for(ref.path);
        const bool cube = under(ref.path, "port_cube");
        const int digit = seg_index(ref.path);
        if (item < 0 && !cube && digit < 0 && ref.path.find("/LED") == std::string::npos &&
            !under(ref.path, "portal1"))
            continue;
        Vector3 offset{};
        bool show = true;
        if (cube) {
            show = level == s.cube_level;
            offset = s.cube_position - position(transform(room_asset(0), "port_cube"));
            if (s.warp_to >= 0 && s.warp_time < 1.3f) {
                float t = std::clamp((s.warp_time - 0.24f) / 1.06f, 0.f, 1.f);
                offset.y += 5.f * t * (1.f - t);
                if (!t)
                    offset.x += 0.015f * std::sin(160.f * s.warp_time);
            }
        } else if (item >= 0) {
            const auto &obj = s.items[item];
            show = obj.level == level && !obj.stored;
            const Vector3 root = position(transform(room_asset(item_sources[item]), item_paths[item]));
            offset = obj.position + Vector3RotateByQuaternion(ref.authored_center - root, obj.rotation) -
                     ref.authored_center;
        } else if (under(ref.path, "portal1")) {
            show = s.portal_created && !s.portal_open;
        }
        auto *mesh = arena_get(&dim->meshes, ref.mesh);
        if (!show) {
            if (mesh && (cube || item >= 0)) {
                dimension_remove_mesh(dim, ref.mesh);
                ref.mesh = invalid_id;
            } else if (mesh)
                mesh->visible = false;
            continue;
        }
        const WorldPos next =
            make_world_pos(app->structure_dimensions[level], ref.authored_center + offset, dim->chunk_size_m);
        if (mesh && !chunk_equal(next.chunk, mesh->origin.chunk)) {
            dimension_remove_mesh(dim, ref.mesh);
            mesh = nullptr;
        }
        if (!mesh) {
            instantiate(dim, ref, level, app, offset);
            mesh = arena_get(&dim->meshes, ref.mesh);
        }
        if (!mesh)
            continue;
        mesh->origin = next;
        mesh->visible = true;
        if (item >= 0)
            mesh->se3 = QuaternionToMatrix(s.items[item].rotation);
        auto slash = ref.path.rfind('/');
        if (digit >= 0 && slash + 2 == ref.path.size() && ref.path.back() >= 'a' && ref.path.back() <= 'g') {
            int number = cube ? s.cube_code : s.display_code;
            int value = (number / (digit == 0 ? 100 : digit == 1 ? 10 : 1)) % 10;
            const bool on = (cube || s.displays_enabled) && std::strchr(segments[value], ref.path.back());
            mesh->color = on ? Color{255, 120, 0, 255} : Color{40, 28, 23, 255};
            mesh->lit = !on;
        } else if (ref.path.ends_with("/LED")) {
            bool on =
                under(ref.path, "button_for_space_cut")
                    ? s.tunnel_open
                    : (ref.path.find("button_open") != std::string::npos ? s.portal_open : s.portal_created);
            mesh->color =
                on ? (under(ref.path, "button_for_space_cut") ? MAGENTA : GREEN) : Color{48, 45, 45, 255};
            mesh->lit = !on;
        }
    }
}
int cube_target(int code) {
    for (int i = 0; i < 6; ++i)
        if (codes[i] == code)
            return i;
    return -1;
}
std::string action_name(const std::string &path) {
    if (path.find("/btn_arrow2") != path.npos)
        return "Increase digit";
    if (path.find("/btn_arrow") != path.npos)
        return "Decrease digit";
    if (under(path, "port_cube/cube/button"))
        return "Activate PortCube";
    if (under(path, "combiner/CSGBox3D/CSGBox5/button"))
        return "Change sky";
    if (under(path, "button_for_space_cut"))
        return "Switch space cut";
    if (under(path, "button_7seg_test"))
        return "Toggle displays";
    if (under(path, "combiner/button_panel/button_open"))
        return "Open / close portal";
    if (under(path, "combiner/button_panel/button_create"))
        return "Create / remove portal";
    return {};
}
const StructureMeshRef *target(const StructureRoom &room, const Dimension *dim, Ray ray, float *limit,
                               int ignore_item = -1) {
    const StructureMeshRef *closest = nullptr;
    for (const auto &ref : room.meshes) {
        auto *m = arena_get(&dim->meshes, ref.mesh);
        if (!m || !m->visible || m->ray_only)
            continue;
        if (ignore_item >= 0 && item_for(ref.path) == ignore_item)
            continue;
        Vector3 center = meters(m->origin, dim->chunk_size_m);
        Vector3 diff = center - ray.position;
        float d = Vector3DotProduct(ray.direction, diff);
        if (d + ref.bounds_radius < 0 || d - ref.bounds_radius > *limit ||
            Vector3LengthSqr(diff) - d * d > ref.bounds_radius * ref.bounds_radius + 1e-5f)
            continue;
        const auto *g = arena_get(&dim->geometries, ref.geometry);
        if (!g)
            continue;
        Ray local{ray.position - center, ray.direction};
        if (item_for(ref.path) >= 0) {
            const Matrix inverse = MatrixTranspose(m->se3);
            local.position = Vector3Transform(local.position, inverse);
            local.direction = Vector3Transform(local.direction, inverse);
        }
        for (u32 t = 0; t < g->triangle_count; ++t) {
            auto tri = g->triangles[t];
            auto hit =
                GetRayCollisionTriangle(local, g->vertices[tri.a], g->vertices[tri.b], g->vertices[tri.c]);
            if (hit.hit && hit.distance < *limit) {
                *limit = hit.distance;
                closest = &ref;
            }
        }
    }
    return closest;
}
void remove_mass(DemoApp *app, StructureItem &i) {
    if (i.mass_level >= 0)
        if (auto *previous = world_get_dimension(&app->world, app->structure_dimensions[i.mass_level]))
            arena_remove(&previous->physics.masses, i.mass);
    i.mass = invalid_id;
    i.mass_level = -1;
}
float substep(const Dimension *dim) { return (1.f / 60.f) / std::max(1u, dim->physics.substeps); }
void update_items(DemoApp *app, Dimension *dim, int level, float dt) {
    auto &s = app->structure_x;
    for (int n = 0; n < 6; ++n) {
        auto &i = s.items[n];
        if (i.mass_level >= 0 && (i.stored || i.mass_level != i.level))
            remove_mass(app, i);
        if (i.level != level || i.stored)
            continue;
        PointMass *m = arena_get(&dim->physics.masses, i.mass);
        if (!m) {
            PointMass b{};
            b.pos = b.prev = wp(app, level, i.position);
            b.mass = .25f;
            b.radius = n >= 2 && n <= 4 ? .24f : .25f;
            b.color = item_colors[n];
            b.bounce = n >= 2 && n <= 4 ? .42f : .08f;
            i.mass = physics_add_point_mass(&dim->physics, b);
            i.mass_level = level;
            m = arena_get(&dim->physics.masses, i.mass);
            if (!m)
                continue;
            physics_set_mass_velocity(m, i.velocity, dim->chunk_size_m, substep(dim));
        }
        Vector3 pos = meters(m->pos, dim->chunk_size_m);
        WorldPos before = wp(app, level, i.position);
        if (!m->fixed && Vector3DistanceSqr(pos, i.position) > 1e-8f)
            if (auto *p = portal_first_crossing(dim, before, m->pos)) {
                int dest = level_for(app, p->destination.center.dimension);
                if (dest >= 0) {
                    i.position = meters(portal_map_position(*p, m->pos, dim->chunk_size_m, 16), 16);
                    i.velocity =
                        portal_map_vector(*p, physics_mass_velocity(m, dim->chunk_size_m, substep(dim)));
                    const auto rotation =
                        QuaternionNormalize(QuaternionFromMatrix(portal_linear_transform(*p)));
                    i.rotation = QuaternionMultiply(rotation, i.rotation);
                    i.angular_velocity = Vector3RotateByQuaternion(i.angular_velocity, rotation);
                    i.level = dest;
                    remove_mass(app, i);
                    ++s.revision;
                    continue;
                }
            }
        i.velocity = physics_mass_velocity(m, dim->chunk_size_m, substep(dim));
        if (i.grabbed)
            i.angular_velocity = {};
        else {
            if (m->touched_ground) {
                Vector3 roll = Vector3CrossProduct({0, 1, 0}, i.velocity) / m->radius;
                i.angular_velocity = Vector3Lerp(i.angular_velocity, roll, 1.f - std::exp(-9.f * dt));
            }
            const float speed = Vector3Length(i.angular_velocity);
            if (speed > 1e-4f)
                i.rotation = QuaternionNormalize(QuaternionMultiply(
                    QuaternionFromAxisAngle(i.angular_velocity / speed, speed * dt), i.rotation));
        }
        if (Vector3DistanceSqr(pos, i.position) > 1e-6f &&
            int(s.elapsed * 4.f) != int((s.elapsed - 1.f / 60.f) * 4.f))
            ++s.revision;
        i.position = pos;
        if (i.position.y < -50.f) {
            i.level = item_sources[n];
            i.position = position(transform(room_asset(i.level), item_paths[n]));
            i.velocity = {};
            remove_mass(app, i);
            ++s.revision;
        }
    }
}
void move_held(DemoApp *app, Dimension *dim, int level, Ray ray, bool release, bool throwing) {
    auto &s = app->structure_x;
    if (s.held < 0)
        return;
    auto &i = s.items[s.held];
    auto *m = arena_get(&dim->physics.masses, i.mass);
    if (!m || i.level != level)
        return;
    float distance = s.grab_distance + .18f;
    target(s.rooms[level], dim, ray, &distance, s.held);
    Vector3 dest = ray.position + ray.direction * std::max(.35f, std::min(s.grab_distance, distance - .18f));
    Vector3 vel = (dest - i.position) * 24.f;
    if (Vector3LengthSqr(vel) > 144.f)
        vel = Vector3Normalize(vel) * 12.f;
    if (throwing)
        vel += ray.direction * 8.f;
    m->fixed = false;
    m->inv_mass = 1.f / m->mass;
    physics_set_mass_velocity(m, vel, dim->chunk_size_m, substep(dim));
    if (release) {
        const auto action = std::string(throwing ? "item_throw/" : "item_drop/") + std::to_string(s.held);
        demo_request_structure_action(app, level, action);
        i.grabbed = false;
        i.grabber = 0;
        s.held = -1;
        ++s.revision;
    }
}
} // namespace
Matrix structure_x_authored_transform(int level, const char *path) {
    return level >= 0 && level < 6 && path ? transform(room_asset(level), path) : MatrixIdentity();
}
bool structure_x_activate(DemoApp *app, int level, const std::string &path) {
    if (!app || level < 0 || level >= 6 || action_name(path).empty())
        return false;
    if (demo_request_structure_action(app, level, path))
        return true;
    auto &s = app->structure_x;
    const bool cube = under(path, "port_cube");
    if (cube && (s.cube_level != level || s.warp_to >= 0))
        return false;
    if (path.find("/btn_arrow") != path.npos) {
        int digit = seg_index(path);
        if (digit < 0 || (!cube && level != 1))
            return false;
        int &value = cube ? s.cube_code : s.display_code;
        int scale = digit == 0 ? 100 : digit == 1 ? 10 : 1;
        int v = value / scale % 10;
        value += (((v + (path.find("/btn_arrow2") != path.npos ? 1 : 9)) % 10) - v) * scale;
        play("click_beep", .3f);
    } else if (cube) {
        int dest = cube_target(s.cube_code);
        if (dest < 0 || (level == dest && Vector3Distance(s.cube_position, destinations[dest]) <= 10)) {
            play("portcube_error");
            note(s, "PortCube destination unavailable");
            return false;
        }
        s.warp_to = dest;
        s.warp_time = 0;
        s.warp_from = level;
        s.warp_position = s.cube_position;
        s.cube_code = 0;
        play("portcube_shake");
    } else if (level == 0 && under(path, "combiner/CSGBox3D/CSGBox5/button")) {
        s.sky = (s.sky + 1) % 7;
        play("click1");
    } else if (level == 1 && under(path, "button_for_space_cut")) {
        s.tunnel_open = !s.tunnel_open;
        play("click1");
    } else if (level == 1 && under(path, "button_7seg_test")) {
        s.displays_enabled = !s.displays_enabled;
        play("click2");
    } else if (level == 1 && under(path, "combiner/button_panel/button_create")) {
        s.portal_created = !s.portal_created;
        if (!s.portal_created)
            s.portal_open = false;
        play(s.portal_created ? "portal_create" : "portal_destroy");
    } else if (level == 1 && under(path, "combiner/button_panel/button_open")) {
        if (!s.portal_created)
            return false;
        s.portal_open = !s.portal_open;
        play(s.portal_open ? "portal_open" : "portal_close");
    } else
        return false;
    ++s.revision;
    sync_room(app, level);
    return true;
}

namespace {
u64 local_owner(const DemoApp *app) { return app->net.local_peer_id; }
bool owns(const DemoApp *app, int n) {
    const auto &i = app->structure_x.items[n];
    return i.stored && i.owner == local_owner(app);
}
void inventory_open(DemoApp *app, bool open) {
    auto &s = app->structure_x;
    s.inventory = open;
    s.inventory_drag = -1;
    s.last_clicked = -1;
    if (s.held >= 0) {
        s.items[s.held].grabbed = false;
        s.items[s.held].grabber = 0;
    }
    s.held = -1;
    if (open)
        for (int n = 0; n < 6; ++n)
            if (owns(app, n)) {
                s.inventory_selection = n;
                break;
            }
    if (IsWindowReady()) {
        if (open)
            EnableCursor();
        else if (app->mouse_captured)
            DisableCursor();
    }
}
Rectangle inventory_rect() {
    float size = std::min(float(GetScreenWidth()) / 3.f, float(GetScreenHeight() - 50));
    return {GetScreenWidth() - size - 10, 10, size, size};
}
Vector2 inventory_point(const StructureXState &s, int item, Rectangle rect) {
    return {rect.x + rect.width * (.5f + .44f * s.inventory_slots[item].x),
            rect.y + rect.height * (.5f + .44f * s.inventory_slots[item].y)};
}
void draw_inventory(const DemoApp *app) {
    const auto &s = app->structure_x;
    const Rectangle rect = inventory_rect();
    const float scale = rect.width * .165f;
    DrawRectangleRec(rect, {50, 54, 61, 255});
    DrawRectangleRec(
        {rect.x + rect.width * .07f, rect.y + rect.height * .07f, rect.width * .86f, rect.height * .86f},
        {55, 66, 83, 255});
    struct Face {
        float depth;
        std::array<Vector2, 3> points;
        const TriangleUVs *uv;
        u32 texture;
        Color tint;
    };
    std::vector<Face> faces;
    for (int n = 0; n < 6; ++n)
        if (owns(app, n)) {
            Vector2 center = inventory_point(s, n, rect);
            const auto &asset = room_asset(item_sources[n]);
            Vector3 pivot = position(transform(asset, item_paths[n]));
            for (const auto &part : asset.parts)
                if (item_for(part.path) == n) {
                    const auto &g = part.geometry;
                    for (u32 t = 0; t < g.triangle_count; ++t) {
                        auto tri = g.triangles[t];
                        Vector3 points[3]{};
                        int k = 0;
                        for (auto v : {tri.a, tri.b, tri.c})
                            points[k++] = Vector3RotateByQuaternion(part.center - pivot + g.vertices[v],
                                                                    s.items[n].rotation);
                        Vector3 normal =
                            safe_norm(Vector3CrossProduct(points[1] - points[0], points[2] - points[0]));
                        if (normal.y <= 0)
                            continue;
                        float light =
                            .47f +
                            .53f * std::max(0.f, Vector3DotProduct(normal, safe_norm({-.45f, .85f, -.35f})));
                        Color color = item_colors[n];
                        color.r = u8(color.r * light);
                        color.g = u8(color.g * light);
                        color.b = u8(color.b * light);
                        u32 texture = 0;
                        auto it = app->renderer.content_textures.find(part.texture);
                        if (it != app->renderer.content_textures.end())
                            texture = it->second.id;
                        Face face{
                            points[0].y + points[1].y + points[2].y, {}, &g.triangle_uvs[t], texture, color};
                        for (int j = 0; j < 3; ++j)
                            face.points[j] = {center.x + points[j].x * scale, center.y + points[j].z * scale};
                        faces.push_back(face);
                    }
                }
            if (s.inventory_selection == n)
                DrawCircleLines(int(center.x), int(center.y), scale * .37f, {189, 198, 214, 255});
        }
    std::stable_sort(faces.begin(), faces.end(),
                     [](const Face &a, const Face &b) { return a.depth < b.depth; });
    for (const auto &f : faces) {
        rlSetTexture(f.texture ? f.texture : rlGetTextureIdDefault());
        rlBegin(RL_TRIANGLES);
        rlColor4ub(f.tint.r, f.tint.g, f.tint.b, 255);
        for (int j = 0; j < 3; ++j) {
            rlTexCoord2f(f.uv->uv[j].x, f.uv->uv[j].y);
            rlVertex2f(f.points[j].x, f.points[j].y);
        }
        rlEnd();
    }
    rlSetTexture(0);
    DrawText("Drag to move    Double click to take", int(rect.x), int(rect.y + rect.height + 6), 16, RAYWHITE);
}
void update_inventory(DemoApp *app, int level, Ray ray, bool click) {
    if (!IsWindowReady())
        return;
    auto &s = app->structure_x;
    std::vector<int> stored;
    for (int n = 0; n < 6; ++n)
        if (owns(app, n))
            stored.push_back(n);
    if (stored.empty())
        return;
    auto selected = std::find(stored.begin(), stored.end(), s.inventory_selection);
    int row = selected == stored.end() ? 0 : static_cast<int>(selected - stored.begin());
    if (IsKeyPressed(KEY_UP))
        row = (row + static_cast<int>(stored.size()) - 1) % int(stored.size());
    if (IsKeyPressed(KEY_DOWN))
        row = (row + 1) % int(stored.size());
    bool take = IsKeyPressed(KEY_ENTER);
    Rectangle area = inventory_rect();
    Vector2 cursor = GetMousePosition();
    if (click) {
        float nearest = area.width * .07f;
        for (int k = 0; k < int(stored.size()); ++k) {
            float distance = Vector2Distance(inventory_point(s, stored[k], area), cursor);
            if (distance < nearest) {
                nearest = distance;
                row = k;
                s.inventory_drag = stored[k];
            }
        }
        if (s.inventory_drag >= 0) {
            take = s.last_clicked == s.inventory_drag && s.elapsed - s.last_click_time < .45f;
            s.last_clicked = s.inventory_drag;
            s.last_click_time = s.elapsed;
        }
    } else if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT))
        s.inventory_drag = -1;
    if (s.inventory_drag >= 0 && !take) {
        ++s.revision;
        s.inventory_slots[s.inventory_drag] = {
            std::clamp(((cursor.x - area.x) / area.width - .5f) / .44f, -.88f, .88f),
            std::clamp(((cursor.y - area.y) / area.height - .5f) / .44f, -.88f, .88f)};
    }
    s.inventory_selection = stored[row];
    if (!take)
        return;
    float reach = 2.f;
    auto *dim = world_get_dimension(&app->world, app->structure_dimensions[level]);
    target(s.rooms[level], dim, ray, &reach);
    if (reach < 1.5f) {
        note(s, "Make room to take out the item");
        return;
    }
    const auto action = "item_take/" + std::to_string(s.inventory_selection);
    if (demo_request_structure_action(app, level, action)) {
        inventory_open(app, false);
        return;
    }
    auto &i = s.items[s.inventory_selection];
    i.stored = false;
    i.owner = 0;
    i.level = level;
    i.position = ray.position + ray.direction * (reach * .66f);
    i.velocity = {};
    inventory_open(app, false);
    s.held = s.inventory_selection;
    s.grab_distance = reach * .66f;
    i.grabbed = true;
    i.grabber = local_owner(app);
    play("click2");
    ++s.revision;
}
void install_warp(DemoApp *app) {
    auto &s = app->structure_x;
    if (s.warp_from < 0 || s.warp_to < 0 || s.warp_time < 1.3f)
        return;
    auto *dim = world_get_dimension(&app->world, app->structure_dimensions[s.warp_from]);
    if (!dim)
        return;
    auto &room = s.rooms[s.warp_from];
    if (room.meshes.empty())
        return;
    Portal gate{};
    gate.shape = PortalShape::sphere;
    const Vector3 source{s.warp_position.x, 1.15f, s.warp_position.z};
    gate.source.center = wp(app, s.warp_from, source);
    gate.destination.center = wp(app, s.warp_to, destinations[s.warp_to]);
    if (room.cube_portal < dim->portals.size())
        dim->portals[room.cube_portal] = gate;
    else
        room.cube_portal = dimension_add_portal(dim, gate);
}
void update_warp(DemoApp *app, int level, Vector3 feet, float dt) {
    auto &s = app->structure_x;
    if (s.warp_to < 0 || s.warp_from < 0)
        return;
    const float prev = s.warp_time;
    s.warp_time = std::min(2.f, s.warp_time + dt);
    if (prev < .24f && s.warp_time >= .24f)
        play("portcube_spring");
    if (prev < .8f && s.warp_time >= .8f)
        play("portal_create");
    if (prev < 1.3f && s.warp_time >= 1.3f) {
        install_warp(app);
        s.cube_level = s.warp_to;
        s.cube_position = destinations[s.warp_to];
        s.cube_position.y = .25f;
        sync_room(app, s.warp_from);
        if (s.warp_from != s.warp_to)
            sync_room(app, s.warp_to);
        play("portal_open2");
        ++s.revision;
    }
    if (s.warp_time > 1.3f && level == s.warp_to &&
        (s.previous_level == s.warp_from || s.warp_from == s.warp_to) &&
        Vector3DistanceSqr(feet, destinations[level]) < 5.f) {
        auto *prev_dim = world_get_dimension(&app->world, app->structure_dimensions[s.warp_from]);
        set_portal(prev_dim, s.rooms[s.warp_from].cube_portal, false);
        s.warp_to = s.warp_from = -1;
        s.warp_time = 0;
        play("portal_transfer");
        play("portcube_land");
        ++s.revision;
    }
}
void loop_sound(const char *next, float volume) {
    if (!IsWindowReady())
        return;
    if (ambient != next) {
        auto it = sounds.find(ambient);
        if (it != sounds.end() && it->second.frameCount)
            StopSound(it->second);
        ambient = next;
    }
    if (ambient.empty())
        return;
    auto sound = source_sound(ambient);
    if (sound.frameCount) {
        SetSoundVolume(sound, volume);
        if (!IsSoundPlaying(sound))
            PlaySound(sound);
    }
}
void room_sounds(DemoApp *app, Dimension *dim, int level, const PlayerEntity *player, Vector3 feet, float dt) {
    auto &s = app->structure_x;
    const float walked =
        s.previous_level == level ? std::hypot(feet.x - s.previous_feet.x, feet.z - s.previous_feet.z) : 0.f;
    s.step_time += dt;
    if (player->on_ground && ((walked > .002f && s.step_time > (app->input.sprint ? .29f : .45f)) ||
                              (s.previous_level == level && !s.step_grounded))) {
        const bool carpet =
            level == 2 && (std::abs(feet.x) <= 2 && std::abs(feet.y) <= 1 && feet.z >= 0 && feet.z <= 3);
        const bool water = level == 3 && (std::abs(feet.x - 24.125f) <= 3.375f &&
                                          std::abs(feet.y + 8.125f) <= 1 && std::abs(feet.z) <= 4.75f);
        auto step = std::string("steps_") +
                    (carpet  ? "carpet_"
                     : water ? "shallow_water_"
                             : "default_") +
                    std::to_string((++s.step_index) % 6);
        play(step.c_str(), app->input.sprint ? .45f : .28f);
        s.step_time = 0;
    }
    s.step_grounded = player->on_ground;
    float nearest = 25;
    for (const auto &p : dim->portals)
        if (p.enabled && p.shape == PortalShape::sphere)
            nearest = std::min(nearest, Vector3DistanceSqr(feet, meters(p.source.center, dim->chunk_size_m)));
    if (nearest < 25)
        loop_sound("portal_ambient", (1.f - std::sqrt(nearest) / 5.f) * .3f);
    else if (level == 3)
        loop_sound("amb_calm_sea", .02f);
    else
        loop_sound("", 0);
}
} // namespace
bool structure_x_modal(const DemoApp *app) {
    return app && (app->structure_x.inventory || app->structure_x.active_puzzle >= 0 || app->structure_x.dead);
}
void structure_x_update(DemoApp *app, Dimension *dim, float dt) {
    if (!app || !dim || dt <= 0)
        return;
    int level = level_for(app, app->dimension_id);
    if (level < 0)
        return;
    auto *player = arena_get(&dim->players, app->local_player_id);
    if (!player)
        return;
    auto &s = app->structure_x;
    const bool window = IsWindowReady();
    const bool use = window && IsKeyDown(KEY_E);
    const bool left = app->frame_input.mouse_left_down || (window && IsMouseButtonDown(MOUSE_BUTTON_LEFT));
    const bool grab = app->frame_input.mouse_right_down || (window && IsMouseButtonDown(MOUSE_BUTTON_RIGHT));
    const bool tab = window && (IsKeyDown(KEY_TAB) || IsKeyDown(KEY_I));
    const bool pickup = use && !s.use_was_down, click = left && !s.primary_was_down;
    const bool open_inv = tab && !s.inventory_was_down, grabbed = grab && !s.grab_was_down;
    s.use_was_down = use;
    s.primary_was_down = left;
    s.inventory_was_down = tab;
    s.grab_was_down = grab;
    s.elapsed += dt;
    s.feedback_time = std::max(0.f, s.feedback_time - dt);
    s.prompt.clear();
    Vector3 feet = meters(player_feet_pos(dim, player), dim->chunk_size_m);
    Ray ray{feet + Vector3{0, player->eye_height + player->camera_y_offset, 0},
            forward_from_angles(player->yaw, player->pitch)};
    if (s.previous_level != level) {
        if (s.held >= 0 && s.items[s.held].level != level)
            s.held = -1;
        if (s.inventory)
            inventory_open(app, false);
        s.active_puzzle = -1;
    }
    if (feet.y < -50)
        s.dead = true;
    if (s.dead) {
        if (pickup || click || (window && IsKeyPressed(KEY_ENTER))) {
            s.dead = false;
            demo_travel_to(app, app->dimension_id, structure_x_spawn(level), PI, 0);
        }
        return;
    }
    if (level == 3)
        dim->water.time = s.elapsed;
    if (level == 5) {
        const float t = std::fmod(s.elapsed - s.bump_started, 1.f);
        const float extra = (1.f - std::abs(2.f * t - 1.f)) * .756f;
        for (const auto &ref : s.rooms[level].meshes)
            if (ref.path == "bump") {
                if (auto *m = arena_get(&dim->meshes, ref.mesh))
                    m->origin = wp(app, level, ref.authored_center + Vector3{extra, -.057f, 0});
            }
    }
    update_warp(app, level, feet, dt);
    update_items(app, dim, level, dt);
    sync_room(app, level);
    if (s.active_puzzle < 0 && (open_inv || (s.inventory && app->frame_input.escape_pressed)))
        inventory_open(app, !s.inventory);
    if (s.inventory) {
        s.previous_level = level;
        update_inventory(app, level, ray, click);
        return;
    }
    if (level == 5)
        structure_x_puzzles_update(app, dim, ray.position, ray.direction, dt);
    if (s.active_puzzle >= 0) {
        s.previous_level = level;
        return;
    }
    float reach = 2.f;
    const auto *ref = target(s.rooms[level], dim, ray, &reach, s.held);
    int item = ref ? item_for(ref->path) : -1;
    if (s.held >= 0) {
        if (window)
            s.grab_distance = std::clamp(s.grab_distance + GetMouseWheelMove() * .12f, 1.f, 2.f);
        s.prompt = "Release right mouse to drop   Left click to throw";
        move_held(app, dim, level, ray, !grab || click, click);
    } else if (item >= 0) {
        s.prompt = std::string(item_names[item]) + "   E to store   Right mouse to grab";
        if (grabbed && (!s.items[item].grabbed || s.items[item].grabber == local_owner(app))) {
            const auto action = "item_grab/" + std::to_string(item);
            demo_request_structure_action(app, level, action);
            s.items[item].grabbed = true;
            s.items[item].grabber = local_owner(app);
            s.held = item;
            s.grab_distance = std::clamp(reach, 1.f, 2.f);
        } else if (pickup) {
            const auto action = "item_store/" + std::to_string(item);
            if (!demo_request_structure_action(app, level, action))
                structure_x_handle_item(app, level, action, local_owner(app), ray.position, ray.direction);
        }
    } else if (ref) {
        auto action = action_name(ref->path);
        if (!action.empty()) {
            s.prompt = action + "   E / left click";
            if (click || pickup)
                structure_x_activate(app, level, ref->path);
        }
    }
    room_sounds(app, dim, level, player, feet, dt);
    s.previous_feet = feet;
    s.previous_level = level;
}
void structure_x_draw_hud(DemoApp *app) {
    if (!app || !IsWindowReady())
        return;
    auto &s = app->structure_x;
    int w = GetScreenWidth(), h = GetScreenHeight(), level = level_for(app, app->dimension_id);
    if (level < 0)
        return;
    if (s.dead) {
        DrawRectangle(0, 0, w, h, {10, 12, 16, 186});
        const char *msg = "Press Enter to return to the room";
        DrawText(msg, (w - MeasureText(msg, 22)) / 2, h / 2, 22, RAYWHITE);
        return;
    }
    if (s.inventory) {
        draw_inventory(app);
    } else {
        if (level == 5)
            structure_x_puzzles_draw(app);
        if (s.active_puzzle < 0 && !s.prompt.empty()) {
            int len = MeasureText(s.prompt.c_str(), 16);
            DrawRectangle((w - len) / 2 - 6, h / 2 + 22, len + 12, 24, {12, 14, 19, 165});
            DrawText(s.prompt.c_str(), (w - len) / 2, h / 2 + 26, 16, RAYWHITE);
        }
    }
    if (s.feedback_time > 0 && !s.feedback.empty()) {
        int len = MeasureText(s.feedback.c_str(), 18);
        DrawText(s.feedback.c_str(), (w - len) / 2, h - 52, 18, ORANGE);
    }
}

namespace {
struct Writer {
    std::string data = "SX3";
    void byte(unsigned n) {
        constexpr char digits[] = "0123456789abcdef";
        data.push_back(digits[(n >> 4) & 15]);
        data.push_back(digits[n & 15]);
    }
    void number(u64 n) {
        while (n >= 128) {
            byte((n & 127) | 128);
            n >>= 7;
        }
        byte(static_cast<unsigned>(n));
    }
    void real(float n) {
        u32 bits;
        std::memcpy(&bits, &n, 4);
        for (int i = 0; i < 4; ++i)
            byte(bits >> (8 * i));
    }
    void vector(Vector3 p) {
        real(p.x);
        real(p.y);
        real(p.z);
    }
    void board(const std::vector<int> &cells) {
        number(cells.size());
        for (size_t i = 0; i < cells.size();) {
            size_t end = i + 1;
            while (end < cells.size() && cells[end] == cells[i])
                ++end;
            number(end - i);
            number(static_cast<u32>(cells[i] + 1));
            i = end;
        }
    }
};
struct SavedReader {
    std::string_view data;
    bool valid = true;
    size_t pos = 3;
    int nibble(char c) {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        valid = false;
        return 0;
    }
    unsigned byte() {
        if (data.size() - pos < 2) {
            valid = false;
            return 0;
        }
        const auto a = nibble(data[pos]), b = nibble(data[pos + 1]);
        pos += 2;
        return (a << 4) | b;
    }
    u64 number() {
        u64 result = 0;
        for (int n = 0; n < 10 && valid; ++n) {
            unsigned b = byte();
            if (n == 9 && b > 1) {
                valid = false;
                return 0;
            }
            result |= u64(b & 127) << (n * 7);
            if (b < 128)
                return result;
        }
        valid = false;
        return 0;
    }
    int bounded(int max) {
        auto n = number();
        if (n > static_cast<unsigned>(max)) {
            valid = false;
            return 0;
        }
        return int(n);
    }
    float real() {
        u32 bits = 0;
        for (int n = 0; n < 4; ++n)
            bits |= u32(byte()) << (n * 8);
        float v;
        std::memcpy(&v, &bits, 4);
        if (!std::isfinite(v) || std::fabs(v) > 1e7f)
            valid = false;
        return v;
    }
    Vector3 vector() { return {real(), real(), real()}; }
    std::vector<int> board() {
        int count = bounded(128);
        std::vector<int> out;
        while (valid && static_cast<int>(out.size()) < count) {
            int n = bounded(count - static_cast<int>(out.size()));
            int val = bounded(2000000000) - 1;
            if (!n) {
                valid = false;
                break;
            }
            out.insert(out.end(), n, val);
        }
        return out;
    }
};
bool read_state(StructureXState *s, const std::string &data) {
    if (!s || (data.size() < 3 || !data.starts_with("SX") || data[2] < '1' || data[2] > '3') ||
        data.size() > 32u * 1024u * 1024u)
        return false;
    SavedReader r{data};
    StructureXState p;
    p.cube_level = r.bounded(5);
    p.cube_position = r.vector();
    p.cube_code = r.bounded(999);
    p.display_code = r.bounded(999);
    p.sky = r.bounded(6);
    int flags = r.bounded(15);
    p.tunnel_open = flags & 1;
    p.portal_created = flags & 2;
    p.portal_open = flags & 4;
    p.displays_enabled = flags & 8;
    p.warp_from = r.bounded(6) - 1;
    p.warp_to = r.bounded(6) - 1;
    p.warp_position = r.vector();
    p.warp_time = r.real();
    if ((p.warp_from < 0) != (p.warp_to < 0) || p.warp_time < 0)
        return false;
    for (auto &i : p.items) {
        i.level = r.bounded(5);
        i.position = r.vector();
        i.velocity = r.vector();
        i.stored = r.bounded(1) != 0;
        i.owner = r.number();
        if (data[2] >= '2') {
            i.rotation = {r.real(), r.real(), r.real(), r.real()};
            i.angular_velocity = r.vector();
            if (std::fabs(QuaternionLength(i.rotation) - 1.f) > .01f)
                r.valid = false;
        }
    }
    if (data[2] >= '3')
        for (auto &slot : p.inventory_slots) {
            slot = {r.real(), r.real()};
            if (std::abs(slot.x) > 1.f || std::abs(slot.y) > 1.f)
                r.valid = false;
        }
    constexpr int sizes[] = {16, 128, 64, 64, 20, 25, 25, 25};
    for (size_t n = 0; n < p.puzzle_cells.size() && r.valid; ++n) {
        auto read_board = [&]() {
            auto cells = r.board();
            if (!cells.empty() && static_cast<int>(cells.size()) != sizes[n])
                r.valid = false;
            return cells;
        };
        p.puzzle_cells[n] = read_board();
        for (auto *stack : {&p.puzzle_history[n], &p.puzzle_future[n]}) {
            int count = r.bounded(65536);
            for (int i = 0; i < count && r.valid; ++i)
                stack->push_back(read_board());
        }
    }
    if (!r.valid || r.pos != data.size())
        return false;
    s->cube_level = p.cube_level;
    s->cube_position = p.cube_position;
    s->cube_code = p.cube_code;
    s->display_code = p.display_code;
    s->sky = p.sky;
    s->tunnel_open = p.tunnel_open;
    s->portal_created = p.portal_created;
    s->portal_open = p.portal_open;
    s->displays_enabled = p.displays_enabled;
    s->warp_from = p.warp_from;
    s->warp_to = p.warp_to;
    s->warp_position = p.warp_position;
    s->warp_time = p.warp_time;
    for (int n = 0; n < 6; ++n) {
        auto mass = s->items[n].mass;
        int level = s->items[n].mass_level;
        s->items[n] = p.items[n];
        s->items[n].mass = mass;
        s->items[n].mass_level = level;
    }
    s->inventory_slots = p.inventory_slots;
    s->puzzle_cells = std::move(p.puzzle_cells);
    s->puzzle_history = std::move(p.puzzle_history);
    s->puzzle_future = std::move(p.puzzle_future);
    s->initialized = true;
    ++s->revision;
    return true;
}
} // namespace
static std::string write_state(const StructureXState &s, bool shared) {
    Writer w;
    w.number(s.cube_level);
    w.vector(s.cube_position);
    w.number(s.cube_code);
    w.number(s.display_code);
    w.number(s.sky);
    w.number(s.tunnel_open | (s.portal_created << 1) | (s.portal_open << 2) | (s.displays_enabled << 3));
    w.number(s.warp_from + 1);
    w.number(s.warp_to + 1);
    w.vector(s.warp_position);
    w.real(s.warp_time);
    for (const auto &i : s.items) {
        w.number(std::max(0, i.level));
        w.vector(i.position);
        w.vector(i.velocity);
        w.number(i.stored);
        w.number(i.owner);
        w.real(i.rotation.x);
        w.real(i.rotation.y);
        w.real(i.rotation.z);
        w.real(i.rotation.w);
        w.vector(i.angular_velocity);
    }
    for (const auto slot : s.inventory_slots) {
        w.real(slot.x);
        w.real(slot.y);
    }
    for (size_t n = 0; n < s.puzzle_cells.size(); ++n) {
        w.board(s.puzzle_cells[n]);
        for (auto *stack : {&s.puzzle_history[n], &s.puzzle_future[n]}) {
            if (shared) {
                w.number(!stack->empty());
                if (!stack->empty())
                    w.board(stack->back());
            } else {
                w.number(stack->size());
                for (auto &cells : *stack)
                    w.board(cells);
            }
        }
    }
    return std::move(w.data);
}
std::string structure_x_save(const StructureXState &s) { return write_state(s, false); }
bool structure_x_load(StructureXState *s, const std::string &data) { return read_state(s, data); }
std::string structure_x_save_shared(const StructureXState &s) {
    Writer w;
    w.data.clear();
    for (const auto &i : s.items) {
        w.number(i.grabbed);
        if (i.grabbed)
            w.number(i.grabber);
    }
    return write_state(s, true) + "." + w.data;
}
// Reinstantiate the authored room at its existing handles. Hub gateways, paint
// references, players and objects in other dimensions keep their identities.
static void rebuild_room_instances(DemoApp *app, Dimension *dim, int level) {
    auto &s = app->structure_x;
    auto &room = s.rooms[level];
    for (auto &ref : room.meshes) {
        if (auto *geometry = arena_get(&dim->geometries, ref.geometry)) {
            *geometry = *ref.authored_geometry;
            geometry->lod_geometry = ref.geometry;
        }
        const bool had_mesh = arena_has(&dim->meshes, ref.mesh);
        if (had_mesh) {
            dimension_remove_mesh(dim, ref.mesh);
            ref.mesh = invalid_id;
        }
        if (had_mesh || (item_for(ref.path) < 0 && !under(ref.path, "port_cube")))
            instantiate(dim, ref, level, app, {});
    }
    set_room_environment(dim, level);
    scene_portals(app, dim, level, room_asset(level));
    structure_x_build_lights(app, dim, level);
    sync_room(app, level);
    if (level == 5) {
        s.bump_started = s.elapsed;
        for (auto &drawn : s.drawn_puzzle_cells) drawn.clear();
    }
    if (app->dimension_id == app->structure_dimensions[level]) {
        structure_x_stop_audio();
        if (level == 3)
            loop_sound("amb_calm_sea", .02f);
    }
}
bool structure_x_reload_room(DemoApp *app, int level) {
    if (!app || level < 0 || level >= 6 || app->dimension_id != app->structure_dimensions[level])
        return false;
    auto *dim = world_get_dimension(&app->world, app->dimension_id);
    if (!dim || app->structure_x.rooms[level].meshes.empty())
        return false;
    auto &s = app->structure_x;
    if (s.warp_to >= 0) {
        note(s, "Finish the PortCube transfer before reloading");
        return false;
    }
    if (demo_request_structure_action(app, level, "room_refresh")) {
        s.pending_reload = level;
        note(s, "Requesting room state from host");
        return true;
    }
    if (level == 0)
        s.sky = 1;
    if (level == 1) {
        s.tunnel_open = false;
        s.portal_created = false;
        s.portal_open = false;
        s.displays_enabled = true;
        s.display_code = 0;
    }
    if (level == 5) {
        for (auto &cells : s.puzzle_cells)
            cells.clear();
        for (auto &stack : s.puzzle_history)
            stack.clear();
        for (auto &stack : s.puzzle_future)
            stack.clear();
        structure_x_puzzles_init(&s);
        s.active_puzzle = -1;
        s.puzzle_rule = 0;
        s.puzzle_cursor = 0;
    }
    if (s.cube_level == level) {
        s.cube_code = 0;
        s.cube_position = destinations[level];
        s.cube_position.y = .25f;
    }
    for (int n = 0; n < 6; ++n) {
        auto &item = s.items[n];
        if (item_sources[n] != level || item.level != level || item.stored || item.grabbed)
            continue;
        remove_mass(app, item);
        item = StructureItem{};
        item.level = level;
        item.position = position(transform(room_asset(level), item_paths[n]));
    }
    rebuild_room_instances(app, dim, level);
    ++s.revision;
    note(s, "Room reloaded");
    return true;
}
bool structure_x_load_shared(DemoApp *app, const std::string &data) {
    auto split = data.find('.');
    if (!app || split == data.npos)
        return false;
    SavedReader reader{std::string_view(data).substr(split + 1), true, 0};
    std::array<bool, 6> held{};
    std::array<u64, 6> peers{};
    for (int n = 0; n < 6; ++n) {
        held[n] = reader.bounded(1) != 0;
        if (held[n])
            peers[n] = reader.number();
    }
    const auto slots = app->structure_x.inventory_slots;
    if (!reader.valid || reader.pos != reader.data.size() ||
        !read_state(&app->structure_x, data.substr(0, split)))
        return false;
    auto &s = app->structure_x;
    s.inventory_slots = slots;
    for (int n = 0; n < 6; ++n) {
        auto &i = s.items[n];
        i.grabbed = held[n];
        i.grabber = peers[n];
        if (n == s.held && i.grabbed && i.grabber == local_owner(app) && !i.stored)
            continue;
        if (n == s.held)
            s.held = -1;
        remove_mass(app, i);
    }
    for (int n = 0; n < 6; ++n) {
        sync_room(app, n);
        auto *d = world_get_dimension(&app->world, app->structure_dimensions[n]);
        if (d)
            set_portal(d, s.rooms[n].cube_portal, false);
    }
    if (s.pending_reload >= 0) {
        const int level = s.pending_reload;
        s.pending_reload = -1;
        if (app->dimension_id == app->structure_dimensions[level]) {
            auto *dim = world_get_dimension(&app->world, app->dimension_id);
            if (dim)
                rebuild_room_instances(app, dim, level);
            note(s, "Room refreshed from host");
        }
    }
    install_warp(app);
    return true;
}

void structure_x_cross_held(DemoApp *app, const Portal &gate) {
    if (!app)
        return;
    auto &s = app->structure_x;
    if (s.held < 0)
        return;
    const int source = level_for(app, gate.source.center.dimension),
              dest = level_for(app, gate.destination.center.dimension);
    if (source < 0 || dest < 0) {
        s.held = -1;
        return;
    }
    auto &i = s.items[s.held];
    if (i.level != source)
        return;
    auto *dim = world_get_dimension(&app->world, gate.source.center.dimension);
    auto *mass = dim ? arena_get(&dim->physics.masses, i.mass) : nullptr;
    WorldPos at = mass ? mass->pos : wp(app, source, i.position);
    if (source == dest && Vector3LengthSqr(world_delta_meters(at, gate.destination.center, 16)) <
                              Vector3LengthSqr(world_delta_meters(at, gate.source.center, 16)))
        return;
    i.position = meters(portal_map_position(gate, at, 16, 16), 16);
    i.velocity = portal_map_vector(gate, mass ? physics_mass_velocity(mass, 16, substep(dim)) : i.velocity);
    const auto rotation = QuaternionNormalize(QuaternionFromMatrix(portal_linear_transform(gate)));
    i.rotation = QuaternionMultiply(rotation, i.rotation);
    i.angular_velocity = {};
    i.level = dest;
    remove_mass(app, i);
    sync_room(app, source);
    sync_room(app, dest);
    ++s.revision;
}

bool structure_x_handle_item(DemoApp *app, int level, const std::string &action, u64 peer, Vector3 eye,
                             Vector3 forward) {
    if (!app || level < 0 || level >= 6 || !action.starts_with("item_") || action.size() < 3)
        return false;
    const size_t slash = action.find('/');
    if (slash == action.npos || slash + 2 != action.size() || action.back() < '0' || action.back() > '5')
        return false;
    const int n = action.back() - '0';
    auto verb = action.substr(0, slash);
    auto &s = app->structure_x;
    auto &i = s.items[n];
    auto *dim = world_get_dimension(&app->world, app->structure_dimensions[level]);
    if (!dim)
        return false;
    const Ray ray{eye, safe_norm(forward)};
    float reach = 2.f;
    if (verb == "item_take") {
        if (!i.stored || i.owner != peer)
            return false;
        target(s.rooms[level], dim, ray, &reach);
        if (reach < 1.5f)
            return false;
        i.stored = false;
        i.owner = 0;
        i.level = level;
        i.position = eye + ray.direction * (reach * .66f);
        i.velocity = {};
    } else if (verb == "item_store" || verb == "item_grab") {
        if (i.level != level || i.stored || (i.grabbed && i.grabber != peer))
            return false;
        const auto *hit = target(s.rooms[level], dim, ray, &reach);
        if (!hit || item_for(hit->path) != n)
            return false;
        if (verb == "item_grab") {
            i.grabbed = true;
            i.grabber = peer;
        } else {
            i.stored = true;
            i.owner = peer;
            i.grabbed = false;
            i.grabber = 0;
            remove_mass(app, i);
            play("click4");
        }
    } else if (verb == "item_drop" || verb == "item_throw") {
        if (!i.grabbed || i.grabber != peer || i.stored)
            return false;
        target(s.rooms[level], dim, ray, &reach, n);
        remove_mass(app, i);
        i.level = level;
        i.position = eye + ray.direction * std::clamp(reach - .25f, .35f, 1.35f);
        i.velocity = verb == "item_throw" ? ray.direction * 8.f : Vector3{};
        i.grabbed = false;
        i.grabber = 0;
    } else
        return false;
    sync_room(app, level);
    ++s.revision;
    return true;
}

bool structure_x_validate_action(DemoApp *app, int level, const std::string &path, Vector3 eye,
                                 Vector3 forward) {
    if (!app || level < 0 || level >= 6 || action_name(path).empty())
        return false;
    auto *dim = world_get_dimension(&app->world, app->structure_dimensions[level]);
    if (!dim)
        return false;
    float reach = 2.08f;
    const auto *ref = target(app->structure_x.rooms[level], dim, {eye, safe_norm(forward)}, &reach);
    return ref && ref->path == path;
}
void structure_x_release_peer(DemoApp *app, u64 peer) {
    for (auto &item : app->structure_x.items)
        if (item.grabbed && item.grabber == peer) {
            item.grabbed = false;
            item.grabber = 0;
            ++app->structure_x.revision;
        }
}
void structure_x_service_remote(DemoApp *app, float dt) {
    if (!app || !app->linked_worlds)
        return;
    auto &s = app->structure_x;
    if (s.warp_from >= 0 && level_for(app, app->dimension_id) < 0)
        update_warp(app, -1, {}, dt);
}
void structure_x_peer_arrived(DemoApp *app, int from, int to, Vector3 feet) {
    if (!app || from < 0 || to < 0)
        return;
    auto &s = app->structure_x;
    if (s.warp_from != from || s.warp_to != to || s.warp_time < 1.3f ||
        Vector3DistanceSqr(feet, destinations[to]) >= 5.f)
        return;
    set_portal(world_get_dimension(&app->world, app->structure_dimensions[from]), s.rooms[from].cube_portal,
               false);
    s.warp_to = s.warp_from = -1;
    s.warp_time = 0;
    ++s.revision;
}
} // namespace ol
