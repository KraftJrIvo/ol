#pragma once

#include "engine/world.h"
#include <string>
#include <string_view>

namespace ol {
struct BuildAssetPart {
    MeshGeometry geometry;
    Matrix transform=MatrixIdentity();
    Vector3 offset{};
    u32 texture=invalid_id;
    Color color=WHITE;
    float emission=0;
};
struct BuildAsset {
    std::string name;
    Vector3 size{1,1,1};
    std::vector<BuildAssetPart> parts;
};
using BuildLibrary=std::vector<BuildAsset>;

// Documents use stable object IDs. Mesh, collider and sprite handles belong
// to a particular realization of the document, never to the network protocol.
enum class BuildKind : u32 {
    erase, block, slab, wall, door_wall, room, stairs, ramp, column, arch,
    house, tree, bridge, lamp, mirror, sprite, water, orb, collider,
    portal, sphere, loop, spawn, sky, area, button, gate, source, asset, light, hatch, count
};

struct BuildObject {
    BuildKind kind = BuildKind::block;
    u32 dimension = 0;
    Vector3 center{}, size{1,1,1};
    float yaw = 0;
    Color color{210,209,197,255};
    u32 texture = invalid_id;
    bool solid = true, outline = true;
    float intensity = 4;
    u32 count = 6;
    u32 destination = invalid_id;
    Vector3 exit{};
    float exit_yaw = 180;
    u32 channel = 0;
    std::string name;
};

struct BuildChange {
    u32 id = 0;        // Zero allocates a new stable ID on the host.
    u32 expected = 0;  // Last accepted revision for this object.
    BuildObject object{};
};

struct BuildRecord {
    BuildObject object{};
    u32 version = 0;
    std::vector<u32> meshes, boxes;
    u32 sprite = invalid_id;
    SpriteInstance original_sprite{};
    // Retain local strokes while a delete is undoable.
    std::vector<PaintedPixel> removed_paint;
    u32 triangle_start = 0, triangle_count = 0;
    MeshInstance original{};
    u32 source_box = invalid_id;
    BoxCollider original_box{};
};

struct BuildScene {
    const BuildLibrary* library=nullptr;
    // Optional application-supplied area builders, also used during replay.
    using Populate=bool(*)(void* owner,u32 dimension,u32 index);
    Populate populate=nullptr;
    void* owner=nullptr;
    u32 template_count=0;
    std::array<u32,max_dimensions> templates{};
    std::vector<BuildRecord> records;
    std::vector<std::string> journal;
    std::array<bool,32> channels{};
    std::array<u32,max_dimensions> spawns{};
    std::array<u32,max_dimensions> skies{};
    struct Environment {
        Color top{}, horizon{}, fog{};
        float fill = 0, distance = 0;
        u32 texture = invalid_id;
    };
    std::array<Environment,max_dimensions> original_sky{};
    std::array<u32,max_dimensions> water_owner{};
    std::string error;
};

const char* build_name(BuildKind kind);
BuildObject build_brush(BuildKind kind);
std::string build_encode(const BuildChange& change);
bool build_decode(std::string_view text, BuildChange& change);
bool build_apply(World& world, BuildScene& scene, BuildChange& change);
bool build_replay(World& world, BuildScene& scene, std::string_view data);
const BuildRecord* build_record(const BuildScene& scene, u32 id);
bool build_portal(BuildKind kind);
bool build_switch(const BuildObject& o);
Matrix build_orientation(const BuildObject& object,bool exit=false);
bool build_source_brush(const Dimension& dim,u32 mesh_id,BuildObject& out);
u32 build_pick(const BuildScene& scene, u32 dimension, u32 mesh, u32 sprite);
bool build_spawn(const BuildScene& scene, u32 dimension, Vector3& point);
void build_start_floor(Dimension& dim, u32 id);
} // namespace ol
