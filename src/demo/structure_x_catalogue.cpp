#include "demo/structure_x_catalogue.h"
#include "demo/structure_x.h"
#include "demo/structure_x_puzzles.h"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace ol {
namespace {

// A static replica needs neither separate handles nor a draw call for each
// animated segment. Merge equal materials up to the engine batch limits.
void append_part(BuildAsset& asset, const StructureXPartView& source, Vector3 center) {
    const auto& g = *source.geometry;
    // Emissive materials replace the bitmap with a solid light colour.
    // Keep printed graphics (e.g. the launch icon) on their textured path.
    const float emission = id_valid(source.texture) ? 0.f : source.emission;
    auto found = std::find_if(asset.parts.begin(), asset.parts.end(), [&](const BuildAssetPart& p) {
        return p.texture == source.texture && ColorIsEqual(p.color, source.color) &&
               p.emission == emission && p.geometry.vertex_count + g.vertex_count <= max_vertices_per_geometry &&
               p.geometry.triangle_count + g.triangle_count <= max_triangles_per_geometry;
    });
    if (found == asset.parts.end()) {
        auto& p = asset.parts.emplace_back();
        p.color = source.color;
        p.texture = source.texture;
        p.emission = emission;
        p.geometry.has_uvs = g.has_uvs;
        found = asset.parts.end() - 1;
    }
    auto& dst = found->geometry;
    const u32 base = dst.vertex_count;
    const Vector3 offset = source.center - center;
    for (u32 i = 0; i < g.vertex_count; ++i)
        dst.vertices[dst.vertex_count++] = g.vertices[i] + offset;
    for (u32 i = 0; i < g.triangle_count; ++i) {
        const auto t = g.triangles[i];
        dst.triangle_uvs[dst.triangle_count] = g.triangle_uvs[i];
        dst.triangles[dst.triangle_count++] = {u16(t.a + base), u16(t.b + base), u16(t.c + base)};
    }
}

void assembly(BuildAsset& asset, std::istream& row) {
    std::string room;
    if (!(row >> room)) return;
    std::vector<std::string> roots;
    for (std::string path; row >> path;) roots.push_back(path);
    if (roots.empty()) return;
    const auto parts = structure_x_parts(structure_x_scene_index(room), roots);
    if (parts.empty()) return;
    Vector3 lo = parts.front().center, hi = lo;
    for (const auto& p : parts)
        for (u32 v = 0; v < p.geometry->vertex_count; ++v) {
            const auto pos = p.center + p.geometry->vertices[v];
            lo = Vector3Min(lo, pos);
            hi = Vector3Max(hi, pos);
        }
    // An authored rug is planar. Give it a selectable, one-texel footprint.
    asset.size = Vector3Max(hi - lo, {.0625f, .0625f, .0625f});
    for (const auto& part : parts) append_part(asset, part, (lo + hi) * .5f);
}

void panel(BuildAsset& asset, std::istream& row, bool sign) {
    u32 texture;
    asset.size.z = .0625f;
    if (!(row >> texture >> asset.size.x >> asset.size.y)) return;
    const auto size = asset.size;
    if (sign) {
        auto& backing = asset.parts.emplace_back();
        backing.geometry = make_box_geometry("sign back", {size.x, size.y, size.z - .004f});
        backing.color = {27, 26, 35, 255};
    }
    auto& p = asset.parts.emplace_back();
    p.texture = texture;
    p.geometry = structure_x_puzzle_piece(0);
    p.transform = MatrixScale(size.x, size.y, size.z);
    if (sign) {
        // Keep just the front and back quads. The glyph must read correctly
        // from both sides, regardless of the wall the sign is mounted on.
        p.geometry.triangle_count = 4;
        p.geometry.edge_count = 0;
        for (int i = 0; i < 2; ++i)
            for (auto& uv : p.geometry.triangle_uvs[i].uv) uv.x = 1 - uv.x;
    }
}
} // namespace

void structure_x_catalogue(BuildLibrary& library) {
    std::istringstream input{std::string(structure_x_resource_bytes("catalogue.olassets"))};
    std::string line, format;
    int version;
    if (!(input >> format >> version) || format != "OLASSETS" || version != 1) return;
    const auto first = library.size();
    while (std::getline(input, line)) {
        std::istringstream row(line);
        std::string kind, name;
        if (!(row >> kind) || kind.starts_with('#')) continue;
        row >> std::quoted(name);
        if (library.size() == first &&
            std::any_of(library.begin(), library.end(), [&](const auto& a) { return a.name == name; }))
            return;
        auto& asset = library.emplace_back();
        asset.name = name;
        if (kind == "mesh") {
            assembly(asset, row);
        } else if (kind == "piece") {
            u32 shape;
            if (row >> shape && shape < 3) {
                asset.size = {.5f, .5f, .5f};
                auto& p = asset.parts.emplace_back();
                p.geometry = structure_x_puzzle_piece(shape);
                p.texture = 857;
                p.transform = MatrixScale(.5f, .5f, .5f);
            }
        } else if (kind == "sign" || kind == "tile") {
            panel(asset, row, kind == "sign");
        }
        // Preserve the slot if an author removes a source node. Never let a
        // saved build silently place the next asset in the list instead.
        if (asset.parts.empty() || asset.parts.size() > 48)
            TraceLog(LOG_ERROR, "Invalid Structure-X catalogue entry: %s", line.c_str());
    }
}
} // namespace ol
