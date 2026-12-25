#include "demo/structure_x.h"
#include "demo/demo.h"
#include "demo/structure_x_catalogue.h"
#include "demo/structure_x_puzzles.h"
#include "engine/audio_bank.h"
#include "engine/portal.h"
#include "engine/scene_controls.h"
#include "engine/scene_animation.h"
#include "engine/scene_props.h"
#include "engine/scene_rooms.h"
#include "engine/assets.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <span>
#include <sstream>
#include <string_view>

namespace ol {
namespace {

void sync_room(DemoApp *app, int level);
const SceneControl* control_for(int level, std::string_view path);
void update_items(DemoApp* app, Dimension* dim, int level, float dt);
void install_warp(DemoApp *app);
std::span<const unsigned char> resource(const std::string& name) {
    return embedded_asset("structure_x/" + name);
}
const std::vector<SceneRoomInfo>& rooms() {
    static const auto info = [] {
        std::istringstream input{std::string(structure_x_resource_bytes("rooms.olrooms"))};
        return read_scene_rooms(input);
    }();
    return info;
}
std::array<SceneChannel, 7> channels_for(StructureXState& s) {
    return {{{"sky", &s.sky},
             {"display", &s.display_code},
             {"code", &s.cube_code},
             {"cuts", nullptr, &s.tunnel_open},
             {"displays", nullptr, &s.displays_enabled},
             {"created", nullptr, &s.portal_created},
             {"opened", nullptr, &s.portal_open}}};
}
const std::vector<SceneClip>& motion() {
    static const auto clips=[] {
        std::vector<SceneClip> result;
        std::istringstream stream{std::string(structure_x_resource_bytes("motion.olanim"))};
        if (!read_scene_clips(stream,result)) TraceLog(LOG_ERROR,"Invalid scene animation asset");
        return result;
    }();
    return clips;
}
struct TransportDevice {
    int scene = -1;
    std::string root;
    Vector3 collider_half{};
    float rest_height = 0, portal_height = 0;
    const SceneClip* clip=nullptr;
    const SampledCurve* lift=nullptr;
    std::array<std::array<const SampledCurve*,7>,10> digits{};
    float create=0,open=0,transfer=0,land=0;
    std::array<Vector3,6> destinations{};
    std::array<int,6> codes{};
};
const TransportDevice& device() {
    static const auto result=[] {
        TransportDevice data; data.codes.fill(-1);
        std::string clip_name;
        if (auto routes = structure_x_resource_bytes("routes.olroutes"); !routes.empty()) {
            std::istringstream stream{std::string(routes)};
            std::string op, scene, room;
            int version = 0, code = 0;
            Vector3 dest{};
            if (!(stream >> op >> version) || op != "OLROUTES" || version != 1 ||
                !(stream >> op >> scene >> data.root >> clip_name >> data.collider_half.x >> data.collider_half.y >>
                  data.collider_half.z >> data.rest_height >> data.portal_height) || op != "device")
                return data;
            data.scene = structure_x_scene_index(scene);
            while (stream >> op) {
                if (op != "route" || !(stream >> code >> room >> dest.x >> dest.y >> dest.z)) {
                    data.scene = -1;
                    break;
                }
                const int index = structure_x_scene_index(room);
                if (index < 0 || index >= int(data.codes.size()) || data.codes[index] >= 0) {
                    data.scene = -1;
                    break;
                }
                data.codes[index] = code;
                data.destinations[index] = dest;
            }
            if (std::find(data.codes.begin(),data.codes.end(),-1) != data.codes.end())
                data.scene = -1;
        }
        for(const auto& clip:motion()) if(clip.name==clip_name) {
            data.clip=&clip;data.create=clip.event_time("create_portal");data.open=clip.event_time("open_portal");
            data.transfer=clip.event_time("transfer");data.land=clip.event_time("land");
            for(const auto& curve:clip.curves) {
                if(curve.name=="lift")data.lift=&curve;
                else if(curve.name.size()==7 && curve.name.starts_with("digit") &&
                        curve.name[5]>='0' && curve.name[5]<='9' && curve.name[6]>='a' && curve.name[6]<='g')
                    data.digits[curve.name[5]-'0'][curve.name[6]-'a']=&curve;
            }
        }
        return data;
    }();
    return result;
}
float jump_height(float time) { return device().lift ? device().lift->sample(time) : 0; }
const std::vector<SceneProp>& props() {
    static const auto catalog = [] {
        std::istringstream stream{std::string(structure_x_resource_bytes("props.olprops"))};
        return read_scene_props(stream);
    }();
    return catalog;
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
    struct Gate { bool sphere, enabled; Matrix source, destination; };
    std::vector<Part> parts;
    std::vector<BoxCollider> boxes;
    std::vector<std::array<Vector3, 3>> triangles;
    std::map<std::string, Matrix> transforms;
    std::vector<Gate> gates;
    std::vector<PunctualLight> lights;
    u32 sky = invalid_id;
    Color sky_color = GRAY, fog_color = GRAY;
    float fog_end = 0, ambient = 0, diffuse_fill = 0;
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
    static std::array<RoomAsset, 6> assets;
    auto &a = assets[level];
    if (!a.parts.empty())
        return a;
    const auto file = resource(rooms()[level].key + ".sx");
    if (file.size() < 20 || std::memcmp(file.data(), "SX03", 4) != 0)
        return a;
    Reader r{file.data() + 4, file.size() - 4};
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
    a.sky = r.read<u32>();
    a.sky_color = r.read<Color>();
    a.fog_color = r.read<Color>();
    a.sky_color.a = a.fog_color.a = 255;
    a.fog_end = r.read<float>();
    a.ambient = r.read<float>();
    a.diffuse_fill = r.read<float>();
    const u32 gates = r.read<u32>();
    auto frame = [&] {
        const auto columns = r.read<std::array<Vector3,4>>();
        return from_columns(columns[0],columns[1],columns[2],columns[3]);
    };
    for (u32 i = 0; i < gates && r.valid; ++i) {
        const bool sphere = r.read<u32>() != 0;
        const bool enabled = r.read<u32>() != 0;
        a.gates.push_back({sphere, enabled, frame(), frame()});
    }
    const u32 lights = r.read<u32>();
    for (u32 i=0; i<lights && r.valid; ++i) {
        auto& light=a.lights.emplace_back();
        light.position.local=r.read<Vector3>();
        light.direction=r.read<Vector3>();
        light.intensity=r.read<Vector3>();
        light.range=r.read<float>();
        light.cone_cos=r.read<float>();
    }
    if (!r.valid || r.remaining) {
        TraceLog(LOG_ERROR, "Invalid Structure-X level %s", rooms()[level].key.c_str());
        a = {};
    }
    return a;
}

bool under(std::string_view path, std::string_view root) {
    return path == root || (path.size() > root.size() && path.starts_with(root) && path[root.size()] == '/');
}
int item_for(int scene,std::string_view path) {
    for (int i = 0; i < int(props().size()); ++i)
        if (props()[i].scene == scene && under(path, props()[i].path))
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
u32 item_dimension(const DemoApp* app, int location) {
    return location < 0 ? invalid_id : location < 6 ? app->structure_dimensions[location] : u32(location - 6);
}
Vector3 meters(WorldPos pos, float chunk) {
    WorldPos origin{};
    origin.dimension = pos.dimension;
    return world_delta_meters(pos, origin, chunk);
}
bool control_face(int level, std::string_view path) {
    if (!path.ends_with("/button")) return false;
    const auto* control = control_for(level, path);
    return control && path.substr(control->path.size()) == "/button";
}
void instantiate(Dimension *dim, StructureMeshRef &ref, int level, const DemoApp *app, Vector3 offset) {
    MeshInstance m{};
    std::snprintf(m.name, sizeof(m.name), "SX %s", ref.path.c_str());
    m.geometry = ref.geometry;
    m.origin =
        make_world_pos(item_dimension(app,level), ref.authored_center + offset, dim->chunk_size_m);
    m.color = ref.tint;
    m.texture_id = ref.texture;
    m.ray_only = ref.ray_only;
    // Keep the small control caps and their printed icons legible even
    // when the console is in shadow. The surrounding housing stays lit.
    m.lit = !control_face(level, ref.path);
    // Autoplay tracks change the pose every tick. Keep their actual triangles
    // in the moving shadow set so the room's static lightmaps stay reusable.
    m.dynamic = ref.prop_id >= 0 || (ref.track && ref.clip->autoplay);
    m.draw_edges = false;
    m.bounds_radius = ref.bounds_radius;
    ref.mesh = dimension_add_mesh(dim, m);
}
void add_part(DemoApp *app, Dimension *dim, int level, int source, const Part &p) {
    StructureMeshRef ref{};
    ref.path = p.path;
    ref.device_part = source == device().scene && under(p.path, device().root);
    ref.ray_only = p.path == rooms()[source].water_proxy;
    for (const auto& output : rooms()[source].outputs)
        if (under(p.path,output.path)) ref.output = &output;
    for(const auto& clip:motion()) {
        if(clip.scene!="*" && clip.scene!=rooms()[source].key)continue;
        const auto* track=clip.find_track(p.path);
        if(!track)continue;
        ref.clip=&clip;ref.track=track;
        const auto split=p.path.rfind('/');
        ref.track_frame=split==p.path.npos ? MatrixIdentity():transform(room_asset(source),p.path.substr(0,split));
        const Vector3 pivot=position(transform(room_asset(source),p.path));
        ref.track_frame.m12=pivot.x;ref.track_frame.m13=pivot.y;ref.track_frame.m14=pivot.z;
        ref.inverse_track_frame=MatrixInvert(ref.track_frame);
        break;
    }
    ref.authored_geometry = &p.geometry;
    ref.authored_center = p.center;
    ref.texture = p.texture;
    ref.tint = p.color;
    ref.bounds_radius = p.radius;
    ref.geometry = dimension_add_geometry(dim, p.geometry);
    auto *g = arena_get(&dim->geometries, ref.geometry);
    if (!g) {
        TraceLog(LOG_ERROR, "Structure-X geometry capacity, %s", level < 6 ? rooms()[level].key.c_str() : dim->name);
        return;
    }
    g->lod_geometry = ref.geometry;
    const int item = ref.prop_id = item_for(source,p.path);
    if (item >= 0)
        ref.tint = props()[item].tint;
    if (item < 0 && !ref.device_part)
        instantiate(dim, ref, level, app, {});
    app->structure_x.rooms[level].meshes.push_back(std::move(ref));
}
WorldPos wp(const DemoApp *app, int level, Vector3 pos) {
    const u32 id = item_dimension(app,level);
    const auto* dim = world_get_dimension(&app->world,id);
    return make_world_pos(id, pos, dim->chunk_size_m);
}
Portal authored_portal(const RoomAsset::Gate& src, u32 id, float chunk) {
    auto frame = [&](Matrix m) {
        const Vector3 pos = position(m);
        m.m12 = m.m13 = m.m14 = 0;
        return PortalFrame{make_world_pos(id, pos, chunk), m};
    };
    Portal p{};
    p.source = frame(src.source);
    p.destination = frame(src.destination);
    p.shape = src.sphere ? PortalShape::sphere : PortalShape::flat;
    p.distance_animated = src.sphere;
    p.enabled = src.enabled;
    return p;
}
void scene_portals(DemoApp *app, Dimension *dim, int level, const RoomAsset &asset) {
    auto &room = app->structure_x.rooms[level];
    for (size_t i = 0; i < asset.gates.size() && i < room.portals.size(); ++i) {
        const Portal p = authored_portal(asset.gates[i], item_dimension(app, level), dim->chunk_size_m);
        auto &id = room.portals[i];
        if (id < dim->portals.size())
            dim->portals[id] = p;
        else
            id = dimension_add_portal(dim, p);
    }
}
AudioBank room_audio;
void play(const char* name, float volume = .45f) { room_audio.play(name,volume); }
} // namespace

int structure_x_scene_index(std::string_view tag) {
    for (int i=0; i<int(rooms().size()); ++i)
        if (rooms()[i].key==tag) return i;
    return -1;
}
std::string_view structure_x_resource_bytes(const char* name) {
    const auto file = resource(name);
    return file.empty() ? std::string_view{} : std::string_view(reinterpret_cast<const char*>(file.data()),file.size());
}
const char *structure_x_level_name(int level) { return level >= 0 && level < int(rooms().size()) ? rooms()[level].title.c_str() : "Structure-X"; }
Vector3 structure_x_spawn(int level) { return level >= 0 && level < int(rooms().size()) ? rooms()[level].spawn : Vector3{}; }
void register_structure_x_textures(RenderState *renderer) {
    auto add = [&](u32 id, const std::string& name) {
        const auto data = resource(name + ".png");
        if (!data.empty()) renderer_register_texture(renderer,id,data.data(),static_cast<int>(data.size()));
    };
    for (int i=0; i<10; ++i) add(850+i,"symbol"+std::to_string(i));
    const char* cursors[] = {"crosshair", "hand", "hand_grab", "hand_point", "hand_press"};
    for (int i=0; i<int(std::size(cursors)); ++i) add(860+i,std::string("cursor_")+cursors[i]);
    for (int id=128; id<187; ++id)
        add(id,id>=180 ? "sky"+std::to_string(id-180) : "tex"+std::to_string(id));
}
static void set_room_environment(Dimension *dim, int level) {
    const auto& style = room_asset(level);
    dim->ambient = style.ambient;
    dim->diffuse_fill = style.diffuse_fill;
    dim->sky_top = dim->sky_bottom = style.sky_color;
    dim->sky_texture_id = style.sky;
    dim->fog_color = style.fog_color;
    dim->fog_end_m = style.fog_end;
}
void structure_x_build_lights(DemoApp *app, Dimension *dim, int level) {
    auto& slots=app->structure_x.rooms[level].lights;
    const auto& lights=room_asset(level).lights;
    slots.resize(lights.size(),invalid_id);
    for (size_t i=0; i<lights.size(); ++i) {
        auto light=lights[i];
        light.position=wp(app,level,light.position.local);
        if (slots[i]>=dim->punctual_lights.size()) {
            slots[i]=static_cast<u32>(dim->punctual_lights.size());
            dim->punctual_lights.push_back(light);
        } else {
            dim->punctual_lights[slots[i]]=light;
        }
    }
}
static void room_surfaces(Dimension* dim, u32 id, int level, const RoomAsset& asset) {
    if (auto surface=asset.transforms.find(rooms()[level].water_surface); surface!=asset.transforms.end()) {
        Matrix pose = surface->second;
        const Vector3 source = position(pose);
        dim->water.origin = make_world_pos(id, source, dim->chunk_size_m);
        pose.m12 = pose.m13 = pose.m14 = 0;
        dim->water.basis = pose;
        const Matrix inverse = MatrixInvert(pose);
        for (const auto &part : asset.parts)
            if (part.path == rooms()[level].water_surface) {
                const auto &g = part.geometry;
                for (u32 i = 0; i < g.triangle_count; ++i)
                    for (u16 v : {g.triangles[i].a, g.triangles[i].b, g.triangles[i].c}) {
                        Vector3 p = part.center + g.vertices[v] - source;
                        dim->water.vertices.push_back(Vector3Transform(p, inverse));
                    }
            }
    }
    for (auto b : asset.boxes) {
        b.pos = make_world_pos(id, b.pos.local, dim->chunk_size_m);
        b.axis_aligned = std::fabs(b.rotation.w) > 0.99999f;
        physics_add_box(&dim->physics, b);
    }
    for (const auto &tri : asset.triangles)
        dimension_add_static_triangle(dim, make_world_pos(id, {}, dim->chunk_size_m), tri[0], tri[1], tri[2]);
}
static void room_defaults(StructureXState& sx) {
    const auto channels = channels_for(sx);
    for (const auto& info : rooms())
        for (const auto& [name, value] : info.defaults)
            if (const auto* channel = room_channel(channels, name)) channel->set(value);
}
void structure_x_build(DemoApp *app, Dimension *dim, int level) {
    if (!app || !dim || level < 0 || level >= 6)
        return;
    auto &sx = app->structure_x;
    if (rooms().size() != app->structure_dimensions.size() || props().size() != sx.items.size() ||
        device().scene < 0 || !device().clip ||
        std::any_of(props().begin(), props().end(), [](const SceneProp& p) { return p.scene >= int(rooms().size()); })) {
        TraceLog(LOG_ERROR,"Invalid Structure-X scene catalogue");
        return;
    }
    if (!sx.initialized) {
        sx.initialized = true;
        sx.cube_level = device().scene;
        sx.cube_position = position(transform(room_asset(device().scene), device().root));
        room_defaults(sx);
        for (int i = 0; i < int(props().size()); ++i) {
            auto &item = sx.items[i];
            item.level = props()[i].scene;
            item.position = position(transform(room_asset(item.level), props()[i].path));
        }
    }
    const auto &asset = room_asset(level);
    sx.rooms[level] = {};
    // Entrances straddle the world axes. Reuse one lighting anchor on both
    // sides of these seams while leaving distant exploration free to reanchor.
    dim->center_entry_lighting = true;
    set_room_environment(dim, level);
    for (const auto &part : asset.parts)
        if (part.path != rooms()[level].water_surface)
            add_part(app, dim, level, level, part);
    for (int model_level = 0; model_level < int(rooms().size()); ++model_level)
        if (model_level != level &&
            (model_level == device().scene ||
             std::any_of(props().begin(),props().end(),[&](const SceneProp& p){ return p.scene == model_level; }))) {
            for (const auto &part : room_asset(model_level).parts)
                if (item_for(model_level,part.path) >= 0 || (model_level == device().scene && under(part.path, device().root)))
                    add_part(app, dim, level, model_level, part);
        }
    room_surfaces(dim, item_dimension(app, level), level, asset);
    scene_portals(app, dim, level, asset);
    // The first portal view and first physical visit share one set of props.
    // Gravity can settle them on their authored support while the player approaches.
    update_items(app, dim, level, 0.f);
    sync_room(app, level);
    structure_x_build_lights(app, dim, level);
    if (level == structure_x_puzzle_level())
        structure_x_puzzles_build(app, dim);
    if (level == sx.warp_from)
        install_warp(app);
}
void structure_x_prepare_audio() { room_audio.preload("structure_x"); }
void structure_x_stop_audio() { room_audio.stop(); }
void structure_x_shutdown_audio() { room_audio.shutdown(); }
namespace {
constexpr const char *segments[10] = {"abcdef", "bc",     "abdeg", "abcdg",   "bcfg",
                                      "acdfg",  "acdefg", "abc",   "abcdefg", "abcdfg"};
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
    auto *dim = world_get_dimension(&app->world, item_dimension(app,level));
    if (!dim)
        return;
    const auto channels = channels_for(s);
    if (level < int(rooms().size())) {
        const auto& info = rooms()[level];
        if (const auto* sky = room_channel(channels,info.sky_channel)) {
            if (unsigned(sky->get()) < info.sky_textures.size()) dim->sky_texture_id = info.sky_textures[sky->get()];
        }
        for (const auto& g : info.gates)
            if (g.index < room.portals.size())
                set_portal(dim,room.portals[g.index],room_condition(channels,g.signal) && room_condition(channels,g.condition));
    }
    if (level != s.cube_level || (s.warp_to >= 0 && s.warp_time < device().land)) {
        if (room.cube_collider != invalid_id) {
            physics_remove_box(&dim->physics, room.cube_collider);
            room.cube_collider = invalid_id;
        }
    } else {
        if (const auto *collider = arena_get(&dim->physics.boxes, room.cube_collider)) {
            BoxCollider updated = *collider;
            updated.pos = wp(app, level, s.cube_position);
            physics_update_box(&dim->physics, room.cube_collider, updated);
        } else {
            BoxCollider b{};
            b.pos = wp(app, level, s.cube_position);
            b.half = device().collider_half;
            room.cube_collider = physics_add_box(&dim->physics, b);
        }
    }
    for (auto &ref : room.meshes) {
        const int item = ref.prop_id;
        const bool cube = ref.device_part;
        const int digit = seg_index(ref.path);
        if (item < 0 && !ref.track && !cube && !ref.output)
            continue;
        Vector3 offset{};
        bool show = true;
        Matrix animated=MatrixIdentity();
        float bound_scale=1;
        if (cube) {
            show = level == s.cube_level;
            offset = s.cube_position - position(transform(room_asset(device().scene), device().root));
            if (s.warp_to >= 0 && s.warp_time < device().land) {
                offset.y += jump_height(s.warp_time);
            }
        } else if (item >= 0) {
            const auto &obj = s.items[item];
            show = obj.level == level && !obj.stored;
            const Vector3 root = position(transform(room_asset(props()[item].scene), props()[item].path));
            offset = obj.position + Vector3RotateByQuaternion(ref.authored_center - root, obj.rotation) -
                     ref.authored_center;
        } else if (ref.output && ref.output->kind == RoomOutput::visibility) {
            show = room_condition(channels,ref.output->signal) && room_condition(channels,ref.output->condition);
        }
        if(ref.track && (ref.clip->autoplay || (cube && s.warp_to>=0))) {
            const float time=ref.clip->local_time(ref.clip->autoplay?s.elapsed-room.animation_start:s.warp_time);
            const auto key=ref.track->sample(time);
            animated=scene_pose_delta(key,ref.track_frame,ref.inverse_track_frame);
            offset+=Vector3Transform(ref.authored_center,animated)-ref.authored_center;
            animated.m12=animated.m13=animated.m14=0;
            bound_scale=std::max({std::abs(key.scale.x),std::abs(key.scale.y),std::abs(key.scale.z)});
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
            make_world_pos(item_dimension(app,level), ref.authored_center + offset, dim->chunk_size_m);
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
        if (ref.track) {
            mesh->se3=animated;
            mesh->bounds_radius=ref.bounds_radius*bound_scale;
        }
        if (item >= 0)
            mesh->se3 = QuaternionToMatrix(s.items[item].rotation);
        auto slash = ref.path.rfind('/');
        const bool display = ref.output && ref.output->kind == RoomOutput::display;
        if (((cube && digit >= 0) || display) && slash + 2 == ref.path.size() && ref.path.back() >= 'a' && ref.path.back() <= 'g') {
            const auto* channel = display ? room_channel(channels,ref.output->signal) : nullptr;
            const bool locked = cube && s.warp_to>=0 && s.warp_from!=s.warp_to;
            const int number = display ? (channel ? channel->get() : 0) : locked ? device().codes[s.warp_to] : s.cube_code;
            const int value = (number / (display ? ref.output->place : digit == 0 ? 100 : digit == 1 ? 10 : 1)) % 10;
            const char segment = ref.path.back();
            float brightness = std::strchr(segments[value],segment) ? 1.f : 0.f;
            if (locked)
                if(const auto* curve=device().digits[value][segment-'a']) brightness=curve->sample(s.warp_time);
            if (display && !room_condition(channels,ref.output->condition)) brightness=0;
            const Color tint = cube && s.cube_error_time > 0 ? RED : Color{255,120,0,255};
            mesh->visible = brightness>0.002f;
            mesh->color = {u8(std::lround(tint.r*brightness)),u8(std::lround(tint.g*brightness)),
                           u8(std::lround(tint.b*brightness)),255};
            mesh->lit = false;
        } else if (ref.output && ref.output->kind == RoomOutput::indicator) {
            const bool on = room_condition(channels,ref.output->signal);
            mesh->color = on ? ref.output->tint : BLACK;
            mesh->lit = !on;
        }
    }
}
int cube_target(int code) {
    for (int i = 0; i < 6; ++i)
        if (device().codes[i] == code)
            return i;
    return -1;
}
const SceneControl* control_for(int level, std::string_view path) {
    static const auto controls = [] {
        std::vector<SceneControl> result;
        read_scene_controls(structure_x_resource_bytes("controls.olrules"),result);
        return result;
    }();
    return level < 0 || level >= int(rooms().size()) ? nullptr : find_scene_control(controls, rooms()[level].key, path);
}
const StructureMeshRef *picked_mesh(const StructureRoom &room, const InteractionRay &hit) {
    if (!hit.hit || !id_valid(hit.mesh_id)) return nullptr;
    for (const auto& ref:room.meshes)
        if (ref.mesh==hit.mesh_id) return &ref;
    return nullptr;
}
void remove_mass(DemoApp *app, StructureItem &i) {
    if (i.mass_level >= 0)
        if (auto *previous = world_get_dimension(&app->world, item_dimension(app,i.mass_level)))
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
            b.mass = props()[n].mass;
            b.radius = props()[n].radius;
            b.friction = props()[n].friction;
            b.color = props()[n].tint;
            b.bounce = props()[n].bounce;
            i.mass = physics_add_point_mass(&dim->physics, b);
            i.mass_level = level;
            m = arena_get(&dim->physics.masses, i.mass);
            if (!m)
                continue;
            physics_set_mass_velocity(m, i.velocity, dim->chunk_size_m, substep(dim));
        }
        Vector3 pos = meters(m->pos, dim->chunk_size_m);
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
            i.level = props()[n].scene;
            i.position = position(transform(room_asset(i.level), props()[n].path));
            i.velocity = {};
            remove_mass(app, i);
            ++s.revision;
        }
    }
}
} // namespace

std::vector<StructureXPartView> structure_x_parts(int level, std::span<const std::string> roots) {
    std::vector<StructureXPartView> result;
    if (level < 0 || level >= int(rooms().size())) return result;
    const auto& info = rooms()[level];
    StructureXState initial;
    room_defaults(initial);
    const auto channels = channels_for(initial);
    for (const auto& part : room_asset(level).parts) {
        if (part.path == info.water_surface || part.path == info.water_proxy) continue;
        if (!roots.empty() && std::none_of(roots.begin(), roots.end(), [&](const auto& path) { return under(part.path, path); }))
            continue;
        const int prop = item_for(level, part.path);
        Color color = prop >= 0 ? props()[prop].tint : part.color;
        float emission = control_face(level, part.path) ? .7f : 0.f;
        bool visible = true;
        for (const auto& out : info.outputs) {
            if (!under(part.path, out.path)) continue;
            if (out.kind == RoomOutput::indicator) {
                const bool on = !roots.empty() || room_condition(channels, out.signal);
                color = on ? out.tint : BLACK;
                emission = on ? 1.f : 0.f;
            } else if (out.kind == RoomOutput::visibility && roots.empty()) {
                visible = room_condition(channels, out.signal) && room_condition(channels, out.condition);
            }
        }
        if (!visible) continue;
        if (seg_index(part.path) >= 0 && part.path.rfind('/') + 2 == part.path.size()) {
            if (!std::strchr(segments[0], part.path.back())) continue;
            color = {255, 120, 0, 255};
            emission = 1;
        }
        result.push_back({&part.geometry, part.path.c_str(), part.center, color, part.texture, emission, part.radius});
    }
    return result;
}

void structure_x_build_template(Dimension* dim, u32 id, int level) {
    if (!dim || level < 0 || level >= int(rooms().size())) return;
    const auto& asset = room_asset(level);
    dim->center_entry_lighting = true;
    set_room_environment(dim, level);
    room_surfaces(dim, id, level, asset);
    auto pos = [&](Vector3 p) { return make_world_pos(id, p, dim->chunk_size_m); };
    // Never attach template objects to the session's item, puzzle or
    // transport state. The source batch order also defines stable mesh IDs.
    for (const auto& part : structure_x_parts(level, {})) {
        MeshInstance mesh;
        std::snprintf(mesh.name, sizeof(mesh.name), "SX %s", part.name);
        mesh.origin = pos(part.center);
        mesh.geometry = dimension_add_geometry(dim, *part.geometry);
        if (auto* g = arena_get(&dim->geometries, mesh.geometry)) g->lod_geometry = mesh.geometry;
        mesh.color = part.color;
        mesh.texture_id = part.texture;
        mesh.lit = part.emission == 0;
        mesh.draw_edges = false;
        mesh.bounds_radius = part.radius;
        dimension_add_mesh(dim, mesh);
    }
    auto fixed_prop = [&](const std::string& path, Vector3 half) {
        BoxCollider box{};
        box.pos = pos(position(transform(asset, path)));
        box.half = half;
        physics_add_box(&dim->physics, box);
    };
    if (device().scene == level) fixed_prop(device().root, device().collider_half);
    for (const auto& p : props())
        if (p.scene == level) fixed_prop(p.path, {p.radius, p.radius, p.radius});
    for (auto light : asset.lights) {
        light.position = pos(light.position.local);
        dim->punctual_lights.push_back(light);
    }
    for (const auto& gate : asset.gates)
        if (gate.enabled) dimension_add_portal(dim, authored_portal(gate, id, dim->chunk_size_m));
    if (level == structure_x_puzzle_level()) structure_x_puzzle_template(dim, id);
}

int structure_x_item_location(const DemoApp* app, u32 dimension_id) {
    const int room = level_for(app, dimension_id);
    return room >= 0 ? room : dimension_id < max_dimensions ? 6 + int(dimension_id) : -1;
}
void structure_x_mass_crossed(const Portal& gate, u32 old_id, u32 new_id, void* context) {
    auto* app = static_cast<DemoApp*>(context);
    auto& state = app->structure_x;
    const int from = structure_x_item_location(app, gate.source.center.dimension);
    const int to = structure_x_item_location(app, gate.destination.center.dimension);
    auto* dim = world_get_dimension(&app->world, gate.destination.center.dimension);
    for (auto& item : state.items) {
        if (item.mass_level != from || item.mass != old_id) continue;
        const auto* body = arena_get(&dim->physics.masses, new_id);
        item.position = meters(body->pos, dim->chunk_size_m);
        item.velocity = physics_mass_velocity(body, dim->chunk_size_m, substep(dim));
        const auto q = QuaternionNormalize(QuaternionFromMatrix(portal_linear_transform(gate)));
        item.rotation = QuaternionMultiply(q, item.rotation);
        item.angular_velocity = Vector3RotateByQuaternion(item.angular_velocity, q);
        item.mass_level = item.level = to;
        item.mass = new_id;
        sync_room(app, from);
        ++state.revision;
        break;
    }
}
void structure_x_tick_items(DemoApp* app, float dt) {
    if (!app->structure_x.initialized) return;
    std::array<bool, 6 + max_dimensions> active{};
    const int current = structure_x_item_location(app, app->dimension_id);
    for (const auto& item : app->structure_x.items) {
        if (item.level >= 0 && !item.stored &&
            (item.level == current || item.grabbed ||
             (item.level >= 6 && app->structure_x.rooms[item.level].meshes.empty()) ||
             Vector3LengthSqr(item.velocity) > .0016f || Vector3LengthSqr(item.angular_velocity) > 1e-8f))
            active[item.level] = true;
        if (item.mass_level >= 0) {
            auto* dim = world_get_dimension(&app->world, item_dimension(app, item.mass_level));
            auto* body = dim ? arena_get(&dim->physics.masses, item.mass) : nullptr;
            if (item.stored || item.level != item.mass_level ||
                (body && (!body->touched_ground ||
                          Vector3DistanceSqr(meters(body->pos,dim->chunk_size_m),item.position) > 1e-8f)))
                active[item.mass_level] = true;
        }
    }
    for (int loc = 0; loc < int(active.size()); ++loc) {
        if (!active[loc]) continue;
        auto* dim = world_get_dimension(&app->world, item_dimension(app, loc));
        if (!dim) continue;
        if (loc >= 6 && app->structure_x.rooms[loc].meshes.empty()) {
            for (int src = 0; src < int(rooms().size()); ++src)
                if (std::any_of(props().begin(), props().end(),
                                [&](const SceneProp& p) { return p.scene == src; }))
                    for (const auto& part : room_asset(src).parts)
                        if (item_for(src, part.path) >= 0) add_part(app, dim, loc, src, part);
        }
        update_items(app, dim, loc, dt);
        sync_room(app, loc);
    }
}
static bool steer_item(DemoApp* app, int item_index, WorldPos eye, Vector3 direction, float grip_distance,
                       bool throwing, const PlayerEntity* observer) {
    auto& i = app->structure_x.items[item_index];
    auto* item_dim = world_get_dimension(&app->world, item_dimension(app, i.level));
    auto* m = item_dim ? arena_get(&item_dim->physics.masses, i.mass) : nullptr;
    if (!m) return false;
    std::vector<const MeshInstance*> own_meshes;
    for (const auto& ref : app->structure_x.rooms[i.level].meshes)
        if (ref.prop_id == item_index && ref.mesh != invalid_id)
            own_meshes.push_back(arena_get(&item_dim->meshes, ref.mesh));
    const auto include = [](const MeshInstance& mesh, void* user) {
        const auto& ignored = *static_cast<const std::vector<const MeshInstance*>*>(user);
        return std::find(ignored.begin(), ignored.end(), &mesh) == ignored.end();
    };
    const auto hit =
        demo_interaction_ray(app, eye, direction, grip_distance + .3f, observer, include, &own_meshes);
    const float reach =
        hit.hit ? std::clamp(hit.source_distance - m->radius, .1f, grip_distance) : grip_distance;
    PortalRaySegment segments[portal_max_crossings + 1];
    const int count = portal_ray_segments(&app->world, eye, direction, grip_distance + 1.f, segments);
    // Map the grip into the body's current segment, even if the hand and
    // body are on opposite sides of a doorway or of a same-room space cut.
    const PortalRaySegment* best = nullptr;
    float nearest = 1e30f;
    for (int n = 0; n < count; ++n) {
        const auto& segment = segments[n];
        if (segment.origin.dimension != m->pos.dimension) continue;
        const Vector3 rel = world_delta_meters(m->pos, segment.origin, item_dim->chunk_size_m);
        const auto close =
            segment.direction * std::clamp(Vector3DotProduct(rel, segment.direction), 0.f, segment.length);
        const float d = Vector3DistanceSqr(rel, close);
        if (d < nearest) {
            nearest = d;
            best = &segment;
        }
    }
    Vector3 vel{};
    if (best) {
        const auto dest = worldpos_offset(
            best->origin, best->direction * ((reach - best->travelled) * best->scale), item_dim->chunk_size_m);
        vel = world_delta_meters(dest, m->pos, item_dim->chunk_size_m) * 24.f;
    } else {
        // The hand turned away from the opening and can no longer reach the body.
        return false;
    }
    if (Vector3LengthSqr(vel) > 144.f) vel = Vector3Normalize(vel) * 12.f;
    if (throwing) vel += best->direction * 8.f;
    m->fixed = false;
    m->inv_mass = 1.f / m->mass;
    physics_set_mass_velocity(m, vel, item_dim->chunk_size_m, substep(item_dim));
    return true;
}
void structure_x_move_held(DemoApp* app, Dimension* dim, int, Ray ray, bool release, bool throwing) {
    auto& s = app->structure_x;
    if (s.held < 0) return;
    auto& i = s.items[s.held];
    const auto eye = make_world_pos(app->dimension_id, ray.position, dim->chunk_size_m);
    const auto* player = arena_get(&dim->players, app->local_player_id);
    i.grip_distance = s.grab_distance;
    if (i.mass == invalid_id) {
        auto* item_dim = world_get_dimension(&app->world, item_dimension(app, i.level));
        if (item_dim) update_items(app, item_dim, i.level, 0);
    }
    if (!steer_item(app, s.held, eye, ray.direction, i.grip_distance, throwing, player)) {
        release = true;
        throwing = false;
    }
    if (release) {
        const auto action = std::string(throwing ? "item_throw/" : "item_drop/") + std::to_string(s.held);
        demo_request_structure_action(app, i.level, action);
        i.grabbed = false;
        i.grabber = 0;
        s.held = -1;
        ++s.revision;
    }
}
Matrix structure_x_authored_transform(int level, const char *path) {
    return level >= 0 && level < 6 && path ? transform(room_asset(level), path) : MatrixIdentity();
}
bool structure_x_activate(DemoApp *app, int level, const std::string &path) {
    const auto* control = control_for(level, path);
    if (!app || !control) return false;
    auto& s = app->structure_x;
    const bool cube = control->channel == "code" || control->channel == "launch";
    if (cube && (s.cube_level != level || s.warp_to >= 0)) return false;
    if (demo_request_structure_action(app, level, path)) return true;
    if (control->channel == "launch") {
        const int dest = cube_target(s.cube_code);
        if (!device().clip || !device().lift || dest < 0 || (level == dest && Vector3Distance(s.cube_position, device().destinations[dest]) <= 10)) {
            s.cube_error_time = .65f;
            play("portcube_error");
            return false;
        }
        s.warp_entered=false;
        s.warp_to = dest;
        s.warp_time = 0;
        s.warp_from = level;
        s.warp_position = s.cube_position;
        s.cube_code = 0;
        play("portcube_spring");
    } else {
        const auto channels = channels_for(s);
        std::string_view sound;
        if (!apply_scene_control(*control, channels, sound)) return false;
        if (sound != "-") play(sound.data(), sound == "click_beep" ? .3f : 1.f);
    }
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
            const auto &asset = room_asset(props()[n].scene);
            Vector3 pivot = position(transform(asset, props()[n].path));
            for (const auto &part : asset.parts)
                if (item_for(props()[n].scene,part.path) == n) {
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
                        Color color = props()[n].tint;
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
}
void update_inventory(DemoApp *app, int level, Ray ray, bool click) {
    auto &s = app->structure_x;
    std::vector<int> stored;
    for (int n = 0; n < 6; ++n)
        if (owns(app, n))
            stored.push_back(n);
    if (stored.empty())
        return;
    auto selected = std::find(stored.begin(), stored.end(), s.inventory_selection);
    int row = selected == stored.end() ? 0 : static_cast<int>(selected - stored.begin());
    if (app->actions.up)
        row = (row + static_cast<int>(stored.size()) - 1) % int(stored.size());
    if (app->actions.down)
        row = (row + 1) % int(stored.size());
    bool take = app->actions.enter;
    // Keyboard actions belong to the fixed step. Only pointer picking and drag
    // coordinates depend on the window.
    const bool window = IsWindowReady();
    const Rectangle area = window ? inventory_rect() : Rectangle{};
    const Vector2 cursor = window ? GetMousePosition() : Vector2{};
    if (window && click) {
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
    } else if (!window || !IsMouseButtonDown(MOUSE_BUTTON_LEFT))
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
    const auto eye=wp(app,level,ray.position);
    const auto hit=demo_interaction_ray(app,eye,ray.direction,2.f);
    if (hit.source_distance<1.5f) return;
    const auto action = "item_take/" + std::to_string(s.inventory_selection);
    if (demo_request_structure_action(app, level, action)) {
        inventory_open(app, false);
        return;
    }
    if (!structure_x_handle_item(app,level,action,local_owner(app),eye,ray.direction,&hit)) return;
    auto &i = s.items[s.inventory_selection];
    inventory_open(app, false);
    s.held = s.inventory_selection;
    s.grab_distance = i.grip_distance;
    i.grabbed = true;
    i.grabber = local_owner(app);
    play("click2");
    ++s.revision;
}
void show_forming_portal(DemoApp* app) {
    auto& s=app->structure_x;
    if(s.warp_from<0 || s.warp_to<0)return;
    auto* dim=world_get_dimension(&app->world,app->structure_dimensions[s.warp_from]);
    if(!dim)return;
    auto& room=s.rooms[s.warp_from];
    if(s.warp_time<device().create || s.warp_time>=device().open) {
        if(room.forming_portal!=invalid_id)dimension_remove_mesh(dim,room.forming_portal);
        room.forming_portal=invalid_id;return;
    }
    if(room.forming_geometry==invalid_id) {
        room.forming_geometry=dimension_add_geometry(dim,make_sphere_geometry());
        if(auto* g=arena_get(&dim->geometries,room.forming_geometry))g->lod_geometry=room.forming_geometry;
    }
    const float appearance=std::clamp((s.warp_time-device().create)/(device().open-device().create),0.f,1.f);
    // Ease in at creation and settle at the dormant iris diameter before
    // handing the silhouette over to the live portal.
    const float diameter=.16f*appearance*appearance*(3.f-2.f*appearance);
    auto* mesh=arena_get(&dim->meshes,room.forming_portal);
    if(!mesh) {
        MeshInstance seed{};seed.geometry=room.forming_geometry;seed.color=BLACK;seed.lit=seed.draw_edges=false;
        seed.origin=wp(app,s.warp_from,{s.warp_position.x,device().portal_height,s.warp_position.z});
        room.forming_portal=dimension_add_mesh(dim,seed);mesh=arena_get(&dim->meshes,room.forming_portal);
    }
    if(mesh) {mesh->se3=MatrixScale(diameter,diameter,diameter);mesh->bounds_radius=diameter*.5f;}
}
static void animate_warp_iris(Portal& gate, float time) {
    // Use the creation interval for the two eased transitions. The aperture
    // stays open while the cube is in flight, then follows the viewer again.
    const auto& clip = device();
    const float duration = std::max(.001f, clip.open - clip.create);
    const auto ease = [&](float start) {
        const float t = std::clamp((time - start) / duration, 0.f, 1.f);
        return t*t*(3.f - 2.f*t);
    };
    gate.iris_max = ease(clip.open);
    gate.iris_min = gate.iris_max * (1.f - ease(clip.land));
}
void install_warp(DemoApp *app) {
    auto &s = app->structure_x;
    show_forming_portal(app);
    if (s.warp_from < 0 || s.warp_to < 0 || s.warp_time < device().open || s.warp_entered)
        return;
    auto *dim = world_get_dimension(&app->world, app->structure_dimensions[s.warp_from]);
    if (!dim)
        return;
    auto &room = s.rooms[s.warp_from];
    if (room.meshes.empty())
        return;
    Portal gate{};
    gate.shape = PortalShape::sphere;
    gate.distance_animated = true;
    animate_warp_iris(gate, s.warp_time);
    const Vector3 source{s.warp_position.x, device().portal_height, s.warp_position.z};
    gate.source.center = wp(app, s.warp_from, source);
    gate.destination.center = wp(app, s.warp_to, device().destinations[s.warp_to]);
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
    if(prev < device().open && s.warp_time>=device().create)show_forming_portal(app);
    if (prev < device().create && s.warp_time >= device().create)
        play("portal_create");
    if (prev < device().open && s.warp_time >= device().open) {
        install_warp(app);
        play("portal_open2");
        ++s.revision;
    } else if (!s.warp_entered && prev >= device().open && prev < s.warp_time) {
        auto* source = world_get_dimension(&app->world, app->structure_dimensions[s.warp_from]);
        const auto gate = s.rooms[s.warp_from].cube_portal;
        if (source && gate < source->portals.size())
            animate_warp_iris(source->portals[gate], s.warp_time);
    }
    // Godot's Area3D transfers the body on a fixed physics frame during descent.
    constexpr float tick_roundoff = 1e-5f;
    if (prev + tick_roundoff < device().transfer && s.warp_time + tick_roundoff >= device().transfer) {
        s.cube_level = s.warp_to;
        s.cube_position = device().destinations[s.warp_to];
        s.cube_position.y = device().rest_height;
        sync_room(app, s.warp_from);
        if (s.warp_from != s.warp_to)
            sync_room(app, s.warp_to);
        ++s.revision;
    }
    if (prev < device().land) {
        if (s.cube_level != level) sync_room(app, s.cube_level);
        if (s.warp_time >= device().land) play("portcube_land");
    }
    if (!s.warp_entered && s.warp_time >= device().open && level == s.warp_to &&
        (s.previous_level == s.warp_from || s.warp_from == s.warp_to) &&
        Vector3DistanceSqr(feet, device().destinations[level]) < 5.f) {
        s.warp_entered=true;
        set_portal(world_get_dimension(&app->world,app->structure_dimensions[s.warp_from]),s.rooms[s.warp_from].cube_portal,false);
        play("portal_transfer");++s.revision;
    }
    if(s.warp_entered && s.warp_time>=device().land) {
        s.warp_to=s.warp_from=-1;s.warp_time=0;s.warp_entered=false;++s.revision;
    }
}
const std::string& footstep_bank(int level, Vector3 feet) {
    const auto& info = rooms()[level];
    for (const auto& zone : info.zones) {
        const auto local = Vector3Transform(feet, MatrixInvert(transform(room_asset(level), zone.node)));
        if (std::abs(local.x) <= zone.half.x && std::abs(local.y) <= zone.half.y &&
            std::abs(local.z) <= zone.half.z)
            return zone.bank;
    }
    return info.step_bank;
}
void room_sounds(DemoApp* app, Dimension* dim, int level, const PlayerEntity* player, Vector3 feet, float dt) {
    auto& s = app->structure_x;
    const float walked =
        s.previous_level == level ? std::hypot(feet.x - s.previous_feet.x, feet.z - s.previous_feet.z) : 0.f;
    s.step_time += dt;
    if (player->on_ground && ((walked > .002f && s.step_time > (app->input.sprint ? .29f : .45f)) ||
                              (s.previous_level == level && !s.step_grounded))) {
        const auto step =
            "steps_" + std::string(footstep_bank(level, feet)) + "_" + std::to_string((++s.step_index) % 6);
        play(step.c_str(), app->input.sprint ? .45f : .28f);
        s.step_time = 0;
    }
    s.step_grounded = player->on_ground;
    float nearest = 25;
    for (const auto& p : dim->portals)
        if (p.enabled && p.shape == PortalShape::sphere)
            nearest = std::min(nearest, Vector3DistanceSqr(feet, meters(p.source.center, dim->chunk_size_m)));
    if (nearest < 25)
        room_audio.loop("portal_ambient", (1.f - std::sqrt(nearest) / 5.f) * .3f);
    else
        room_audio.loop(rooms()[level].ambient_loop.c_str(), rooms()[level].ambient_volume);
}
} // namespace
const char* structure_x_step_bank(int level, Vector3 feet) {
    return level >= 0 && level < int(rooms().size()) ? footstep_bank(level, feet).c_str() : "";
}
bool structure_x_modal(const DemoApp *app) {
    return app && (app->structure_x.inventory || app->structure_x.dead);
}
void structure_x_update(DemoApp *app, Dimension *dim, float dt) {
    if (!app || !app->structure_x.initialized || !dim || dt <= 0)
        return;
    int level = level_for(app, app->dimension_id);
    auto *player = arena_get(&dim->players, app->local_player_id);
    if (!player)
        return;
    auto &s = app->structure_x;
    const bool window = IsWindowReady() && !app->paused;
    const bool use = window && IsKeyDown(KEY_E);
    const bool left = !app->paused && app->frame_input.mouse_left_down;
    const bool grab = !app->paused && app->frame_input.mouse_right_down;
    const bool tab = window && (IsKeyDown(KEY_TAB) || IsKeyDown(KEY_I));
    const bool pickup = app->actions.use || (use && !s.use_was_down);
    const bool click = app->actions.primary || (left && !s.primary_was_down);
    const bool open_inv = app->actions.inventory || (tab && !s.inventory_was_down);
    const bool grabbed = app->actions.grab || (grab && !s.grab_was_down);
    s.use_was_down = use;
    s.primary_was_down = left;
    s.inventory_was_down = tab;
    s.grab_was_down = grab;
    s.elapsed += dt;
    s.cube_error_time = std::max(0.f, s.cube_error_time - dt);
    s.press_time = std::max(0.f, s.press_time - dt);
    s.pointer = StructureXState::Pointer::crosshair;
    Vector3 feet = meters(player_feet_pos(dim, player), dim->chunk_size_m);
    Ray ray{feet + Vector3{0, demo_camera_eye_height(app, player), 0},
            forward_from_angles(player->yaw, player->pitch)};
    if (s.previous_level != level && s.inventory)
        inventory_open(app, false);
    if (level >= 0) {
        if (feet.y < -50) s.dead = true;
        if (s.dead) {
            if (pickup || click || app->actions.enter)
                demo_respawn_player(app);
            return;
        }
        if (!dim->water.vertices.empty()) dim->water.time = s.elapsed;
        update_warp(app, level, feet, dt);
        sync_room(app, level);
    }
    if (level >= 0 && (open_inv || (s.inventory && app->actions.cancel)))
        inventory_open(app, !s.inventory);
    if (s.inventory) {
        s.previous_level = level;
        update_inventory(app, level, ray, click);
        return;
    }
    const WorldPos origin=worldpos_offset(player_feet_pos(dim,player),
        {0,demo_camera_eye_height(app,player),0},dim->chunk_size_m);
    constexpr float reach=2.f;
    if(level<0 && s.held<0) {
        // A distant portal cannot put a nearby interactive object under the reticle.
        // Walking in a terrain-only world needs no per-mesh picking pass.
        PortalRaySegment segments[portal_max_crossings+1];
        int count=portal_ray_segments(&app->world,origin,ray.direction,reach,segments);
        bool candidate=false;
        for(int i=0;i<count && !candidate;++i) {
            const int location=structure_x_item_location(app,segments[i].origin.dimension);
            candidate=location>=0 && (location<6 || std::any_of(s.items.begin(),s.items.end(),
                [location](const auto& object){return object.level==location && !object.stored;}));
        }
        if(!candidate) { s.previous_level=level; s.hovered_puzzle=-1; return; }
    }
    const auto hit=demo_interaction_ray(app,origin,ray.direction,reach,player);
    const int target_level = structure_x_item_location(app, hit.origin.dimension);
    const StructureMeshRef *ref = nullptr;
    s.hovered_puzzle = -1;
    auto *target_dim = world_get_dimension(&app->world, hit.origin.dimension);
    if (target_level >= 0 && target_dim) {
        ref=picked_mesh(s.rooms[target_level],hit);
        if (target_level == structure_x_puzzle_level())
            structure_x_puzzles_update(app, target_dim, hit, click || pickup);
    }
    const int item = ref ? ref->prop_id : -1;
    if (s.held >= 0) {
        s.pointer = StructureXState::Pointer::grab;
        if (window)
            s.grab_distance = std::clamp(s.grab_distance + app->actions.wheel * .12f, 1.f, 2.f);
        structure_x_move_held(app, dim, level, ray, !grab || click, click);
    } else if (item >= 0) {
        s.pointer = StructureXState::Pointer::hand;
        if (grabbed && (!s.items[item].grabbed || s.items[item].grabber == local_owner(app))) {
            const auto action = "item_grab/" + std::to_string(item);
            if (demo_request_structure_action(app,target_level,action)) {
                s.items[item].grabbed=true;
                s.items[item].grabber=local_owner(app);
                s.items[item].grip_distance=std::clamp(hit.source_distance,1.f,2.f);
            } else if (!structure_x_handle_item(app,target_level,action,local_owner(app),origin,ray.direction,&hit)) {
                return;
            }
            s.held=item;
            s.grab_distance=s.items[item].grip_distance;
        } else if (pickup) {
            const auto action = "item_store/" + std::to_string(item);
            if (!demo_request_structure_action(app, target_level, action))
                structure_x_handle_item(app, target_level, action, local_owner(app), origin, ray.direction, &hit);
        }
    } else if ((ref && control_for(target_level, ref->path) != nullptr) || s.hovered_puzzle >= 0) {
        if (click || pickup) {
            s.press_time = 10.f / 60.f;
            if (ref) structure_x_activate(app, target_level, ref->path);
        }
        s.pointer = s.press_time > 0 || left || use ? StructureXState::Pointer::press : StructureXState::Pointer::point;
    }
    if (level >= 0)
        room_sounds(app, dim, level, player, feet, dt);
    s.previous_feet = feet;
    s.previous_level = level;
}
bool structure_x_uses_pointer(const DemoApp *app) {
    return app && app->linked_worlds && (app->structure_x.pointer != StructureXState::Pointer::crosshair ||
           structure_x_modal(app));
}
void structure_x_draw_hud(DemoApp *app) {
    if (!app || !IsWindowReady()) return;
    auto &s = app->structure_x;
    if (s.dead) return;
    if (s.inventory) { draw_inventory(app); return; }
    const auto cursor = renderer_texture(&app->renderer, 860 + static_cast<int>(s.pointer));
    if (cursor.id)
        DrawTexture(cursor, (GetScreenWidth()-cursor.width)/2, (GetScreenHeight()-cursor.height)/2, WHITE);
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
    int flags = r.bounded(31);
    p.warp_entered=(flags&16)!=0;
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
        i.level = r.bounded(5 + max_dimensions);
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
    for (size_t n = 0; n < p.puzzle_cells.size() && r.valid; ++n) {
        auto read_board = [&]() {
            auto cells = r.board();
            if (!cells.empty() && cells.size() != structure_x_puzzle_cell_count(n))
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
    s->warp_entered=p.warp_entered;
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
    w.number(unsigned(s.tunnel_open) | (unsigned(s.portal_created) << 1) | (unsigned(s.portal_open) << 2) |
             (unsigned(s.displays_enabled) << 3) | (unsigned(s.warp_entered) << 4));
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
        if (had_mesh || (ref.prop_id < 0 && !ref.device_part))
            instantiate(dim, ref, level, app, {});
    }
    set_room_environment(dim, level);
    scene_portals(app, dim, level, room_asset(level));
    structure_x_build_lights(app, dim, level);
    sync_room(app, level);
    room.animation_start=s.elapsed;
    if (level == structure_x_puzzle_level()) {
        for (auto &drawn : s.drawn_puzzle_cells) drawn.clear();
    }
    if (app->dimension_id == app->structure_dimensions[level]) {
        structure_x_stop_audio();
        room_audio.loop(rooms()[level].ambient_loop.c_str(),rooms()[level].ambient_volume);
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

        return false;
    }
    if (demo_request_structure_action(app, level, "room_refresh")) {
        s.pending_reload = level;

        return true;
    }
    const auto channels=channels_for(s);
    for (const auto& [name,value] : rooms()[level].defaults)
        if (const auto* channel=room_channel(channels,name)) channel->set(value);
    if (level == structure_x_puzzle_level()) {
        for (auto &cells : s.puzzle_cells)
            cells.clear();
        for (auto &stack : s.puzzle_history)
            stack.clear();
        for (auto &stack : s.puzzle_future)
            stack.clear();
        structure_x_puzzles_init(&s);
        s.puzzle_rule = 0;
        s.puzzle_cursor = 0;
    }
    if (s.cube_level == level) {
        s.cube_code = 0;
        s.cube_position = device().destinations[level];
        s.cube_position.y = device().rest_height;
    }
    for (int n = 0; n < 6; ++n) {
        auto &item = s.items[n];
        if (props()[n].scene != level || item.level != level || item.stored || item.grabbed)
            continue;
        remove_mass(app, item);
        item = StructureItem{};
        item.level = level;
        item.position = position(transform(room_asset(level), props()[n].path));
    }
    rebuild_room_instances(app, dim, level);
    ++s.revision;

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
    // A previous snapshot may have left a visible prop outside its authored
    // family. Its old renderable must disappear when stored or moved elsewhere.
    for (int loc = 6; loc < int(s.rooms.size()); ++loc)
        if (!s.rooms[loc].meshes.empty()) sync_room(app,loc);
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

        }
    }
    install_warp(app);
    return true;
}

bool structure_x_handle_item(DemoApp *app, int level, const std::string &action, u64 peer, WorldPos eye,
                             Vector3 forward, const InteractionRay* selection) {
    if (!app || level < 0 || level >= 6 + int(max_dimensions) || !action.starts_with("item_") || action.size() < 3)
        return false;
    const size_t slash = action.find('/');
    if (slash == action.npos || slash + 2 != action.size() || action.back() < '0' || action.back() > '5')
        return false;
    const int n = action.back() - '0';
    auto verb = action.substr(0, slash);
    auto &s = app->structure_x;
    auto &i = s.items[n];
    auto *dim = world_get_dimension(&app->world, item_dimension(app,level));
    if (!dim)
        return false;
    auto* source=world_get_dimension(&app->world,eye.dimension);
    if (!source) return false;
    const PlayerEntity* observer=nullptr;
    for (u32 slot=0; slot<max_players; ++slot)
        if (app->remote_peer_ids[slot]==peer && app->remote_dimension_ids[slot]==eye.dimension)
            observer=arena_get(&source->players,app->remote_player_ids[slot]);
    InteractionRay queried{};
    if (!selection && (verb=="item_take" || verb=="item_grab" || verb=="item_store")) {
        queried=demo_interaction_ray(app,eye,forward,2.f,observer);
        selection=&queried;
    }
    if (verb == "item_take") {
        if (!i.stored || i.owner != peer || eye.dimension!=item_dimension(app,level) ||
            selection->source_distance<1.5f)
            return false;
        const float grip_distance=std::min(2.f,selection->source_distance)*.66f;
        PortalRaySegment segments[portal_max_crossings+1];
        const int count=portal_ray_segments(&app->world,eye,forward,grip_distance,segments);
        if (!count) return false;
        const auto& hand=segments[count-1];
        level=structure_x_item_location(app,hand.origin.dimension);
        if (level<0) return false;
        dim=world_get_dimension(&app->world,hand.origin.dimension);
        i.stored = false;
        i.owner = 0;
        i.level = level;
        i.position = meters(hand.origin,dim->chunk_size_m)+hand.direction*hand.length;
        i.grip_distance=grip_distance;
        i.velocity = {};
    } else if (verb == "item_store" || verb == "item_grab") {
        if (i.level != level || i.stored || (i.grabbed && i.grabber != peer) ||
            selection->origin.dimension!=item_dimension(app,level))
            return false;
        const auto *picked=picked_mesh(s.rooms[level],*selection);
        if (!picked || picked->prop_id!=n)
            return false;
        if (verb == "item_grab") {
            i.grabbed = true;
            i.grabber = peer;
            i.grip_distance = std::clamp(selection->source_distance,1.f,2.f);
            if (i.mass == invalid_id) update_items(app,dim,level,0);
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
        steer_item(app,n,eye,safe_norm(forward),i.grip_distance,verb == "item_throw",observer);
        i.grabbed = false;
        i.grabber = 0;
    } else
        return false;
    sync_room(app, level);
    ++s.revision;
    return true;
}

void structure_x_release_peer(DemoApp *app, u64 peer) {
    for (auto &item : app->structure_x.items)
        if (item.grabbed && item.grabber == peer) {
            item.grabbed = false;
            item.grabber = 0;
            ++app->structure_x.revision;
        }
}
void structure_x_service_remote(DemoApp* app, float dt) {
    if (!app || !app->structure_x.initialized) return;
    auto& s = app->structure_x;
    for (int n = 0; n < int(s.items.size()); ++n) {
        auto& item = s.items[n];
        if (!item.grabbed || item.grabber == local_owner(app)) continue;
        for (u32 slot = 0; slot < max_players; ++slot) {
            if (app->remote_peer_ids[slot] != item.grabber) continue;
            auto* dim = world_get_dimension(&app->world, app->remote_dimension_ids[slot]);
            auto* player = dim ? arena_get(&dim->players, app->remote_player_ids[slot]) : nullptr;
            if (player)
                steer_item(app, n, worldpos_offset(player_eye_pos(dim,player),{0,player->camera_y_offset,0},dim->chunk_size_m), forward_from_angles(player->yaw, player->pitch),
                           item.grip_distance, false, player);
            break;
        }
    }
    if (s.warp_from >= 0 && level_for(app, app->dimension_id) < 0) update_warp(app, -1, {}, dt);
}
void structure_x_peer_arrived(DemoApp *app, int from, int to, Vector3 feet) {
    if (!app || from < 0 || to < 0)
        return;
    auto &s = app->structure_x;
    if (s.warp_from != from || s.warp_to != to || s.warp_time < device().open ||
        Vector3DistanceSqr(feet, device().destinations[to]) >= 5.f)
        return;
    set_portal(world_get_dimension(&app->world, app->structure_dimensions[from]), s.rooms[from].cube_portal,
               false);
    s.warp_entered=true;
    if(s.warp_time>=device().land) {
        s.warp_to=s.warp_from=-1;s.warp_time=0;s.warp_entered=false;
    }
    ++s.revision;
}
} // namespace ol
