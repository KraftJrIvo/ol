#include "demo/school_worlds.h"

#include "resources.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstring>
#include <span>

namespace ol {
namespace {

struct Area {
    const char* name;
    const unsigned char* map;
    size_t map_size;
    const unsigned char* atlas;
    int atlas_size;
    Color sky, horizon;
};

const Area areas[] = {
    {"school-flat207", res_school_ultimatetest1_olmap, res_school_ultimatetest1_olmap_len - 1,
        res_school_ultimatetest1_png, static_cast<int>(res_school_ultimatetest1_png_len), {210,198,183,255}, {244,234,218,255}},
    {"school-hub", res_school_hub_olmap, res_school_hub_olmap_len - 1,
        res_school_hub_png, static_cast<int>(res_school_hub_png_len), {149,141,171,255}, {205,188,210,255}},
    {"school-well", res_school_again_olmap, res_school_again_olmap_len - 1,
        res_school_again_png, static_cast<int>(res_school_again_png_len), {219,215,211,255}, {246,241,235,255}},
    {"school-white", res_school_yn_olmap, res_school_yn_olmap_len - 1,
        res_school_yn_png, static_cast<int>(res_school_yn_png_len), {225,225,225,255}, {249,249,249,255}},
    {"school-isle", res_school_isle_olmap, res_school_isle_olmap_len - 1,
        res_school_isle_png, static_cast<int>(res_school_isle_png_len), {144,194,212,255}, {239,222,185,255}},
};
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

PortalFrame door(u32 id, float chunk_size, Vector3 position, Vector2 normal, float width, float height) {
    PortalFrame result{};
    result.center = make_world_pos(id,position,chunk_size);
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
    if (ceiling_light) {
        MaterialLayer panel{};
        panel.has_emission=true;
        panel.emission_color={255,241,215,255};
        panel.emission=.55f;
        material_stack_push(&mesh.materials,panel);
    }
    mesh.draw_edges = false;
    return id_valid(dimension_add_mesh(dim,mesh));
}

} // namespace

int school_world_count() { return static_cast<int>(std::size(areas)); }

const char* school_world_name(int index) {
    return (index >= 0 && index < school_world_count()) ? areas[index].name : "";
}

Vector3 school_world_spawn(int index) {
    // The TLW origin is the 2D player marker. On the Isle the drawn roofs
    // flank that point; enter from the yard to keep both house fronts in view.
    if (index==4) return {-3.6f,.04f,5.0f};
    return {0,.04f,0};
}

float school_world_spawn_yaw(int index) {
    constexpr float yaw[] = {2.55f,-.35f,0,.25f,-.16f};
    return index >= 0 && index < school_world_count() ? yaw[index] : 0;
}

void register_school_textures(RenderState* renderer) {
    for (int i = 0; i < school_world_count(); ++i) {
        renderer_register_texture(renderer, first_texture + i, areas[i].atlas, areas[i].atlas_size);
    }
    Reader art{{res_school_sprites_olart,res_school_sprites_olart_len - 1}};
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
    const Area& area = areas[index];
    if (area.map_size < 15 || std::memcmp(area.map,"OLSC2",5)) return;
    dim->portal_meshes_immutable = true;
    dim->center_entry_lighting = true;
    dim->sky_top = area.sky;
    dim->sky_bottom = dim->fog_color = area.horizon;
    dim->ambient = .50f;
    dim->render_radius_chunks = 8;
    dim->quality_render_radius_chunks = 4;
    Reader in{{area.map + 5, area.map_size - 5}};
    const int meshes = in.integer(2), boxes = in.integer(2), pairs = in.integer(2);
    const int sprites = in.integer(2),lights=in.integer(2);
    for (int i = 0; i < meshes; ++i) {
        if (!read_mesh(in,dim,dimension_id,first_texture + index,i)) return;
    }
    if (in.bytes.size() != static_cast<size_t>(boxes)*24 + static_cast<size_t>(pairs)*48 + static_cast<size_t>(sprites)*23 + static_cast<size_t>(lights)*12) return;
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
        const auto from = door(dimension_id,dim->chunk_size_m,a,na,w,h);
        const auto to = door(dimension_id,dim->chunk_size_m,b,nb,w,h);
        dimension_add_portal(dim,{PortalShape::flat,from,to});
        dimension_add_portal(dim,{PortalShape::flat,to,from});
    }
    constexpr const char* names[]={"mushroom","mushroom_b","mushroom_c","green","green_a","green_small",
        "flower1","flower2","rock_big","rock_small","blue","yellow","clothes","rod","wooden_chair",
        "orange_chair","sacs","colabox","slime_idle","candle","ink arch","ink cactus","ink tuft",
        "ink grass","cola bottles","fence panel","fence gate"};
    for (int n=0;n<sprites;++n) {
        SpriteInstance sprite{};
        sprite.texture_id=in.integer(2);
        const u32 width=in.integer(2),height=in.integer(2);
        sprite.origin=make_world_pos(dimension_id,in.point(),dim->chunk_size_m);
        const float scale=in.real()*dim->pixels_per_meter;
        const u32 orientation=in.integer(1);
        if (sprite.texture_id<400 || sprite.texture_id>=400+std::size(names) || !width || !height || !(scale>0) || orientation>2) return;
        sprite.size={scale,scale};
        sprite.billboard=orientation==0 ? billboard_vertical : billboard_none;
        if (orientation==2) sprite.se3=MatrixRotateY(PI*.5f);
        std::snprintf(sprite.name,sizeof(sprite.name),"%s",names[sprite.texture_id-400]);
        dimension_add_sprite(dim,sprite);
    }
    for (int n=0;n<lights;++n) {
        PunctualLight fixture{};
        fixture.position=make_world_pos(dimension_id,in.point(),dim->chunk_size_m);
        fixture.intensity={6.5f,5.9f,5.f};
        fixture.range=11.f;
        dim->punctual_lights.push_back(fixture);
    }
    if (index==4) {
        PunctualLight daylight{};
        daylight.position=make_world_pos(dimension_id,{-4,16,14},dim->chunk_size_m);
        daylight.intensity={542,495,405};
        daylight.range=72;
        dim->punctual_lights.push_back(daylight);
    }
}

// The two hatches with source scripts in hub/objects target the apartment's
// default spawn and garden tile (3,3). The other four are decorative hatches.
void link_school_worlds(World* world, const u32 ids[5]) {
    auto* flat = world_get_dimension(world,ids[0]);
    auto* hub = world_get_dimension(world,ids[1]);
    if (!flat || !hub) return;
    struct HatchLink { Vector3 hatch, arrival; Vector2 facing; };
    const HatchLink links[] = {
        {{-8.0f,1.12f,-27.2f}, {0,1.12f,-1.6f}, {0,1}},
        {{-6.4f,1.12f,-30.4f}, {-22.4f,1.12f,-24.0f}, {0,1}},
    };
    for (const HatchLink& link : links) {
        const auto from = door(ids[1],hub->chunk_size_m,link.hatch,{0,1},1.32f,2.24f);
        const auto to = door(ids[0],flat->chunk_size_m,link.arrival,link.facing,1.32f,2.24f);
        dimension_add_portal(hub,{PortalShape::flat,from,to});
        dimension_add_portal(flat,{PortalShape::flat,to,from});
    }
}

} // namespace ol
