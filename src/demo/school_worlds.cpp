#include "demo/school_worlds.h"

#include "engine/assets.h"
#include "engine/material_uv.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstring>
#include <span>
#include <sstream>
#include <unordered_map>

namespace ol {
namespace {

struct Area {
    std::string name, title;
    std::span<const unsigned char> map, atlas;
    Vector3 spawn{};
    float yaw = 0, diffuse_fill = 0;
    Color sky{}, horizon{};
};
struct Entrance {
    std::string name;
    Vector3 center{};
    Vector2 normal{};
};
struct RoomLink {
    Entrance a,b;
    float width, height;
    float recess_a = 0, recess_b = 0;
};
struct LightRecord {
    std::string area;
    Vector3 position, intensity;
    float range;
};
struct Catalogue {
    std::vector<Area> areas;
    std::vector<RoomLink> links;
    std::vector<LightRecord> lights;
    std::unordered_map<u32,std::string> sprites;
    Vector3 fixture_intensity{};
    float fixture_range = 0;
    float ambient = 0;
    MaterialLayer panel{};
};

const Catalogue& catalogue() {
    static const auto data = [] {
        Catalogue c;
        const auto file = embedded_asset("school/areas.olscene");
        std::istringstream input(std::string(file.begin(),file.end()));
        std::string line;
        while (std::getline(input,line)) {
            std::istringstream row(line);
            std::string kind;
            row >> kind;
            if (kind == "area") {
                Area a;
                std::string asset;
                int r,g,b,x,y,z;
                if (!(row >> a.name >> asset >> a.spawn.x >> a.spawn.y >> a.spawn.z >> a.yaw >>
                      r >> g >> b >> x >> y >> z)) continue;
                a.sky = {u8(r),u8(g),u8(b),255};
                a.horizon = {u8(x),u8(y),u8(z),255};
                if (row >> a.diffuse_fill) std::getline(row >> std::ws,a.title);
                if (a.title.ends_with('\r')) a.title.pop_back();
                if (a.title.empty()) a.title = a.name;
                a.map = embedded_asset("school/"+asset+".olmap");
                a.atlas = embedded_asset("school/"+asset+".png");
                c.areas.push_back(std::move(a));
            } else if (kind == "link") {
                RoomLink l{};
                auto end = [&](Entrance& e) {
                    return bool(row >> e.name >> e.center.x >> e.center.y >> e.center.z >> e.normal.x >> e.normal.y);
                };
                if (end(l.a) && end(l.b) && (row >> l.width >> l.height)) {
                    row >> l.recess_a >> l.recess_b;
                    c.links.push_back(std::move(l));
                }
            } else if (kind == "light") {
                LightRecord l{};
                if (row >> l.area >> l.position.x >> l.position.y >> l.position.z >>
                    l.intensity.x >> l.intensity.y >> l.intensity.z >> l.range) c.lights.push_back(l);
            } else if (kind == "fixture") {
                row >> c.fixture_intensity.x >> c.fixture_intensity.y >> c.fixture_intensity.z >> c.fixture_range;
            } else if (kind == "panel") {
                int r,g,b;
                if (row >> r >> g >> b >> c.panel.emission) {
                    c.panel.emission_color = {u8(r),u8(g),u8(b),255};
                    c.panel.has_emission = true;
                }
            } else if (kind == "ambient") {
                row >> c.ambient;
            } else if (kind == "sprite") {
                u32 id;
                std::string name;
                if (row >> id >> name) c.sprites.emplace(id,std::move(name));
            }
        }
        return c;
    }();
    return data;
}
constexpr u32 first_texture = 32;

// Locally embedded files from tools/school/import_worlds.py. Decode fixed-width
// little-endian records without relying on native struct layout or alignment.
struct Reader {
    std::span<const unsigned char> bytes;
    u32 integer(int width) {
        u32 value = 0;
        for (int i = 0; i < width; ++i) value |= static_cast<u32>(bytes[i]) << (8*i);
        bytes = bytes.subspan(width);
        return value;
    }
    float real() { return std::bit_cast<float>(integer(4)); }
    Vector3 point() { return {real(),real(),real()}; }
};

PortalFrame door(Dimension* dim, u32 id, Vector3 position, Vector2 normal, float width, float height, float recess) {
    PortalFrame result{};
    result.center = make_world_pos(id,position,dim->chunk_size_m);
    if (recess > 0) {
        const Vector3 cut = normal.x != 0 ? Vector3{recess,height*.5f,width*.5f}
                                         : Vector3{width*.5f,height*.5f,recess};
        dimension_cut_wall(dim,result.center,cut);
    }
    result.basis.m0 = normal.y * width * .5f;
    result.basis.m2 = -normal.x * width * .5f;
    result.basis.m5 = height * .5f;
    result.basis.m8 = normal.x * .4f;
    result.basis.m10 = normal.y * .4f;
    return result;
}

bool read_mesh(Reader& in, Dimension* dim, u32 dimension_id, u32 texture, int batch) {
    if (in.bytes.size()<2) return false;
    const u32 faces = in.integer(1);
    const bool ceiling_light = in.integer(1)!=0;
    if (faces == 0 || faces*4 > max_vertices_per_geometry || faces*2 > max_triangles_per_geometry ||
        in.bytes.size() < faces*4*16) return false;
    MeshGeometry geometry{};
    geometry.has_uvs = true;
    geometry.vertex_count = faces * 4;
    geometry.triangle_count = faces * 2;
    std::snprintf(geometry.name, sizeof(geometry.name), "school surfaces %d", batch);
    Vector3 min{}, max{};
    for (u32 q = 0; q < faces; ++q) {
        Vector2 uv[4];
        for (int k = 0; k < 4; ++k) {
            const Vector3 p = in.point();
            geometry.vertices[q*4+k] = p;
            uv[k] = {in.integer(2) / 65535.0f, in.integer(2) / 65535.0f};
            if (q == 0 && k == 0) min = max = p;
            min = Vector3Min(min,p);
            max = Vector3Max(max,p);
        }
        const u16 a = static_cast<u16>(4*q);
        const u16 b = a+1, c = a+2, d = a+3;
        geometry.triangles[2*q] = {a,b,c};
        geometry.triangles[2*q+1] = {a,c,d};
        geometry.triangle_uvs[2*q].uv = {uv[0],uv[1],uv[2]};
        geometry.triangle_uvs[2*q+1].uv = {uv[0],uv[2],uv[3]};
    }
    const Vector3 origin = (min + max) * .5f;
    for (u32 i = 0; i < geometry.vertex_count; ++i) geometry.vertices[i] -= origin;
    const u32 id = dimension_add_geometry(dim,geometry);
    auto* stored = arena_get(&dim->geometries,id);
    if (!stored) return false;
    stored->lod_geometry = id;
    MeshInstance mesh{};
    std::snprintf(mesh.name,sizeof(mesh.name),"%s",geometry.name);
    mesh.origin = make_world_pos(dimension_id,origin,dim->chunk_size_m);
    mesh.bounds_radius = Vector3Length(max-min)*.5f;
    mesh.geometry = id;
    mesh.texture_id = texture;
    if (ceiling_light)
        material_stack_push(&mesh.materials,catalogue().panel);
    mesh.draw_edges = false;
    return id_valid(dimension_add_mesh(dim,mesh));
}

} // namespace

int school_world_count() { return static_cast<int>(catalogue().areas.size()); }

const char* school_world_name(int index) {
    return (index >= 0 && index < school_world_count()) ? catalogue().areas[index].name.c_str() : "";
}

const char* school_world_title(int index) {
    return (index >= 0 && index < school_world_count()) ? catalogue().areas[index].title.c_str() : "";
}

Vector3 school_world_spawn(int index) {
    return index >= 0 && index < school_world_count() ? catalogue().areas[index].spawn : Vector3{};
}

float school_world_spawn_yaw(int index) {
    return index >= 0 && index < school_world_count() ? catalogue().areas[index].yaw : 0;
}

void register_school_textures(RenderState* renderer) {
    for (int i = 0; i < school_world_count(); ++i) {
        const auto atlas = catalogue().areas[i].atlas;
        if (!atlas.empty()) renderer_register_texture(renderer, first_texture + i, atlas.data(), static_cast<int>(atlas.size()));
    }
    Reader art{embedded_asset("school/sprites.olart")};
    if (art.bytes.size()<7 || std::memcmp(art.bytes.data(),"OLSA1",5)) return;
    art.bytes=art.bytes.subspan(5);
    const u32 count=art.integer(2);
    for (u32 i=0;i<count;++i) {
        if (art.bytes.size()<6) return;
        const u32 id=art.integer(2),size=art.integer(4);
        if (size>art.bytes.size()) return;
        renderer_register_texture(renderer,id,art.bytes.data(),static_cast<int>(size));
        art.bytes=art.bytes.subspan(size);
    }
}

void build_school_world(Dimension* dim, u32 dimension_id, int index) {
    if (!dim || index < 0 || index >= school_world_count()) return;
    const Area& area = catalogue().areas[index];
    if (area.map.size() < 15) return;
    const bool has_pair_flags = std::memcmp(area.map.data(),"OLSC4",5) == 0;
    const bool has_recesses = has_pair_flags || std::memcmp(area.map.data(),"OLSC3",5) == 0;
    if (!has_recesses && std::memcmp(area.map.data(),"OLSC2",5)) return;
    dim->portal_meshes_immutable = true;
    dim->center_entry_lighting = true;
    dim->sky_top = area.sky;
    dim->sky_bottom = dim->fog_color = area.horizon;
    dim->ambient = catalogue().ambient;
    dim->diffuse_fill = area.diffuse_fill;
    dim->render_radius_chunks = 8;
    dim->quality_render_radius_chunks = 4;
    Reader in{area.map.subspan(5)};
    const int meshes = in.integer(2), boxes = in.integer(2), pairs = in.integer(2);
    const int sprites = in.integer(2),lights=in.integer(2);
    for (int i = 0; i < meshes; ++i) {
        if (!read_mesh(in,dim,dimension_id,first_texture + index,i)) return;
    }
    const size_t pair_bytes = has_pair_flags ? 57 : has_recesses ? 56 : 48;
    if (in.bytes.size() != static_cast<size_t>(boxes)*24 + pairs*pair_bytes + static_cast<size_t>(sprites)*23 + static_cast<size_t>(lights)*12) return;
    for (int i = 0; i < boxes; ++i) {
        BoxCollider box{};
        box.pos = make_world_pos(dimension_id,in.point(),dim->chunk_size_m);
        box.half = in.point();
        physics_add_box(&dim->physics,box);
    }
    for (int i = 0; i < pairs; ++i) {
        const Vector3 a = in.point();
        const Vector2 na{in.real(),in.real()};
        const Vector3 b = in.point();
        const Vector2 nb{in.real(),in.real()};
        const float w = in.real(), h = in.real();
        const auto from = door(dim,dimension_id,a,na,w,h,has_recesses ? in.real() : 0);
        const auto to = door(dim,dimension_id,b,nb,w,h,has_recesses ? in.real() : 0);
        Portal pair{PortalShape::flat,from,to};
        pair.periodic = has_pair_flags && (in.integer(1) & 1);
        dimension_add_portal(dim,pair);
        std::swap(pair.source,pair.destination);
        dimension_add_portal(dim,pair);
    }
    for (int n=0;n<sprites;++n) {
        SpriteInstance sprite{};
        sprite.texture_id=in.integer(2);
        const u32 width=in.integer(2),height=in.integer(2);
        sprite.origin=make_world_pos(dimension_id,in.point(),dim->chunk_size_m);
        const float metres_per_source_pixel=in.real();
        const u32 orientation=in.integer(1);
        const auto art = catalogue().sprites.find(sprite.texture_id);
        if (art == catalogue().sprites.end() || !width || !height || !(metres_per_source_pixel>0) || orientation>2) return;
        sprite.paint_width=static_cast<u16>(width);
        sprite.paint_height=static_cast<u16>(height);
        const float w=width*metres_per_source_pixel,h=height*metres_per_source_pixel;
        sprite.size={w*dim->pixels_per_meter/std::max(1.f,std::round(w*grid_texels_per_meter)),
                     h*dim->pixels_per_meter/std::max(1.f,std::round(h*grid_texels_per_meter))};
        sprite.billboard=orientation==0 ? billboard_vertical : billboard_none;
        if (orientation==2) sprite.se3=MatrixRotateY(PI*.5f);
        std::snprintf(sprite.name,sizeof(sprite.name),"%s",art->second.c_str());
        dimension_add_sprite(dim,sprite);
    }
    for (int n=0;n<lights;++n) {
        PunctualLight fixture{};
        fixture.position=make_world_pos(dimension_id,in.point(),dim->chunk_size_m);
        fixture.intensity=catalogue().fixture_intensity;
        fixture.range=catalogue().fixture_range;
        dim->punctual_lights.push_back(fixture);
    }
    for (const auto& l : catalogue().lights) {
        if (l.area != area.name) continue;
        PunctualLight light{};
        light.position=make_world_pos(dimension_id,l.position,dim->chunk_size_m);
        light.intensity=l.intensity;
        light.range=l.range;
        dim->punctual_lights.push_back(light);
    }
}

void link_school_worlds(World* world, const u32* ids) {
    const auto resolve = [&](const Entrance& e) {
        for (int i = 0; i < school_world_count(); ++i)
            if (e.name == school_world_name(i)) return ids[i];
        return invalid_id;
    };
    for (const auto& l : catalogue().links) {
        const u32 source = resolve(l.a), destination = resolve(l.b);
        auto* a = world_get_dimension(world,source);
        auto* b = world_get_dimension(world,destination);
        if (!a || !b) continue;
        const auto from = door(a,source,l.a.center,l.a.normal,l.width,l.height,l.recess_a);
        const auto to = door(b,destination,l.b.center,l.b.normal,l.width,l.height,l.recess_b);
        dimension_add_portal(a,{PortalShape::flat,from,to});
        dimension_add_portal(b,{PortalShape::flat,to,from});
    }
}

} // namespace ol
