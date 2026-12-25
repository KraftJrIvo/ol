#include "engine/world.h"

#include "engine/player_controller.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace ol {

static u64 next_paint_revision = 1;
void dimension_touch_paint(Dimension* dim) {dim->paint_revision=++next_paint_revision;}

static void copy_name(char* dst, size_t dst_size, const char* src) {
    if (!dst || dst_size == 0) return;
    std::snprintf(dst, dst_size, "%s", src ? src : "");
}

void world_init(World* world, u32 first_dimension_id) {
    arena_clear(&world->dimensions);
    // A session can load a subset of a world catalogue. Preserve the
    // catalogue IDs used by saved objects and network peers without loading
    // the omitted dimensions' geometry, colliders or renderer resources.
    auto& dims = world->dimensions;
    dims.next_id = std::min(first_dimension_id, max_dimensions);
    dims.slot_of_id.resize(dims.next_id, invalid_id);
    dims.id_of_slot.resize(dims.next_id, invalid_id);
    dims.free_ids.resize(dims.next_id, invalid_id);
}

u32 world_add_dimension(World* world, const char* name, float chunk_size_m, float meter_size_px) {
    const u32 id = arena_reserve(&world->dimensions);
    if (!id_valid(id)) return invalid_id;

    Dimension* dim = arena_get(&world->dimensions, id);
    arena_clear(&dim->chunks);
    dim->chunk_lookup.clear();
    arena_clear(&dim->geometries);
    arena_clear(&dim->meshes);
    arena_clear(&dim->sprites);
    arena_clear(&dim->players);
    dim->painted_pixels.clear();
    dim->portals.clear();
    dim->geometry_overrides.clear();
    dim->build_geometry.fill(invalid_id);
    dim->build_asset_geometry.clear();
    dim->water = {};
    dim->diffuse_fill = 0;
    dim->portal_meshes_immutable = false;
    dim->punctual_lights.clear();
    dim->static_triangles.clear();
    dim->triangle_chunks.clear();
    dim->large_triangles.clear();
    dim->paint_revision = ++next_paint_revision;
    dim->instance_id = dim->paint_revision;
    dim->fixed_lighting_radius_chunks = 0;
    dim->center_entry_lighting = false;
    dim->mesh_topology_revision = 1;
    dim->mesh_bounds_revision = 1;

    copy_name(dim->name, sizeof(dim->name), name);
    dim->chunk_size_m = chunk_size_m;
    dim->meter_size_px = meter_size_px;
    dim->pixels_per_meter = 16.0f;
    dim->render_radius_chunks = 6;
    dim->quality_render_radius_chunks = 3;
    dim->ambient = 0.32f;
    dim->fog_end_m = 0;
    dim->sky_texture_id = invalid_id;
    dim->sky_top = {92, 137, 202, 255};
    dim->sky_bottom = {198, 218, 242, 255};
    dim->fog_color = {182, 204, 222, 255};
    physics_init(&dim->physics);
    return id;
}

Dimension* world_get_dimension(World* world, u32 dimension_id) {
    return arena_get(&world->dimensions, dimension_id);
}

const Dimension* world_get_dimension(const World* world, u32 dimension_id) {
    return arena_get(&world->dimensions, dimension_id);
}

u32 dimension_find_chunk(const Dimension* dim, ChunkCoord coord) {
    if (!dim) return invalid_id;
    const auto found = dim->chunk_lookup.find(coord);
    if (found == dim->chunk_lookup.end() || !arena_has(&dim->chunks, found->second)) {
        return invalid_id;
    }
    return found->second;
}

u32 dimension_get_or_add_chunk(Dimension* dim, ChunkCoord coord) {
    const u32 existing = dimension_find_chunk(dim, coord);
    if (id_valid(existing)) return existing;

    Chunk chunk{};
    chunk.coord = coord;
    const u32 id = arena_acquire(&dim->chunks, chunk);
    if (id_valid(id)) dim->chunk_lookup[coord] = id;
    return id;
}

static void chunk_add_sprite_ref(Chunk* chunk, u32 id) {
    chunk->sprites.push_back(id);
    ++chunk->sprite_count;
}

static bool chunk_remove_ref(u32* refs, u32* count, u32 id) {
    if (!refs || !count) return false;
    for (u32 i = 0; i < *count; ++i) {
        if (refs[i] != id) continue;
        const u32 last = *count - 1;
        refs[i] = refs[last];
        refs[last] = invalid_id;
        --(*count);
        return true;
    }
    return false;
}

u32 dimension_add_geometry(Dimension* dim, const MeshGeometry& geometry) {
    return arena_acquire(&dim->geometries, geometry);
}

u32 dimension_add_mesh(Dimension* dim, MeshInstance mesh) {
    if (dim->meshes.count >= max_meshes) return invalid_id;
    canonicalize(&mesh.origin, dim->chunk_size_m);
    for (const auto& patch : dim->geometry_overrides) {
        if (mesh.geometry == patch.original && chunk_equal(mesh.origin.chunk, patch.origin.chunk) &&
            Vector3Equals(mesh.origin.local, patch.origin.local) && std::memcmp(&mesh.se3, &patch.transform, sizeof(Matrix)) == 0)
            mesh.geometry = patch.replacement;
    }
    const u32 chunk_id = dimension_get_or_add_chunk(dim, mesh.origin.chunk);
    Chunk* chunk = arena_get(&dim->chunks, chunk_id);
    if (!chunk) return invalid_id;
    const u32 id = arena_acquire(&dim->meshes, mesh);
    // A loose prop can arrive in a room whose authored geometry is fixed.
    if (mesh.dynamic) dim->portal_meshes_immutable = false;
    // Bound every mesh sphere from the chunk centre, including overhangs.
    // Removing a mesh can only make this bound more conservative.
    const float half = dim->chunk_size_m * 0.5f;
    const float offset = Vector3Length(mesh.origin.local - Vector3{half, half, half});
    chunk->mesh_bounds_radius = std::max(chunk->mesh_bounds_radius, offset + std::max(0.01f, mesh.bounds_radius));
    chunk->meshes.push_back(id);
    ++chunk->mesh_count;
    if (dim->mesh_bounds_revision == dim->mesh_topology_revision) ++dim->mesh_bounds_revision;
    chunk->mesh_revision = ++dim->mesh_topology_revision;
    return id;
}

u32 dimension_add_sprite(Dimension* dim, SpriteInstance sprite) {
    canonicalize(&sprite.origin, dim->chunk_size_m);
    const u32 id = arena_acquire(&dim->sprites, sprite);
    if (!id_valid(id)) return invalid_id;

    const u32 chunk_id = dimension_get_or_add_chunk(dim, sprite.origin.chunk);
    Chunk* chunk = arena_get(&dim->chunks, chunk_id);
    if (chunk) chunk_add_sprite_ref(chunk, id);
    return id;
}

bool dimension_remove_sprite(Dimension* dim,u32 id) {
    const auto* sprite=dim?arena_get(&dim->sprites,id):nullptr;
    if(!sprite)return false;
    auto remove=[&](u32 chunk_id) {
        auto* chunk=arena_get(&dim->chunks,chunk_id);
        if(!chunk || !chunk_remove_ref(chunk->sprites.data(),&chunk->sprite_count,id))return false;
        chunk->sprites.resize(chunk->sprite_count);
        if(!chunk->sprite_count && !chunk->mesh_count) {
            dim->chunk_lookup.erase(chunk->coord);arena_remove(&dim->chunks,chunk_id);
        }
        return true;
    };
    if(!remove(dimension_find_chunk(dim,sprite->origin.chunk))) {
        for(u32 slot=0;slot<dim->chunks.count;++slot)
            if(remove(arena_id_at_slot(&dim->chunks,slot)))break;
    }
    arena_remove(&dim->sprites,id);
    return true;
}
bool dimension_paint_pixel(Dimension* dim, PaintedPixel pixel) {
    if (!dim) return false;
    canonicalize(&pixel.center, dim->chunk_size_m);
    const float same_pixel_epsilon = 0.25f / fmaxf(dim->pixels_per_meter, 1.0f);
    for (u32 i = 0; i < dim->painted_pixels.size(); ++i) {
        PaintedPixel& existing = dim->painted_pixels[i];
        if (id_valid(pixel.sprite_id) || id_valid(existing.sprite_id)) {
            if (existing.sprite_id == pixel.sprite_id && existing.sprite_pixel_x == pixel.sprite_pixel_x &&
                existing.sprite_pixel_y == pixel.sprite_pixel_y) {
                existing = pixel;
                dim->paint_revision = ++next_paint_revision;
                return true;
            }
            continue;
        }
        if (id_valid(pixel.mesh_id) && id_valid(existing.mesh_id) && pixel.mesh_id != existing.mesh_id &&
            arena_has(&dim->meshes, pixel.mesh_id) && arena_has(&dim->meshes, existing.mesh_id)) continue;
        if (Vector3DotProduct(existing.normal, pixel.normal) < 0.99f) continue;
        if (safe_len(world_delta_meters(existing.center, pixel.center, dim->chunk_size_m)) > same_pixel_epsilon) continue;
        existing = pixel;
        dim->paint_revision = ++next_paint_revision;
        return true;
    }
    dim->painted_pixels.push_back(pixel);
    dim->paint_revision = ++next_paint_revision;
    return true;
}

u32 dimension_erase_pixels(Dimension* dim, const PaintedPixel& target, float radius_pixels) {
    if (!dim || radius_pixels <= 0.0f) return 0;
    const float radius_m = radius_pixels / fmaxf(dim->pixels_per_meter, 1.0f);
    u32 removed = 0;
    for (u32 i = 0; i < dim->painted_pixels.size();) {
        const PaintedPixel& pixel = dim->painted_pixels[i];
        bool erase = false;
        if (id_valid(target.sprite_id)) {
            if (pixel.sprite_id == target.sprite_id) {
                const float dx = static_cast<float>(pixel.sprite_pixel_x - target.sprite_pixel_x);
                const float dy = static_cast<float>(pixel.sprite_pixel_y - target.sprite_pixel_y);
                erase = dx * dx + dy * dy <= radius_pixels * radius_pixels;
            }
        } else if (!id_valid(pixel.sprite_id) &&
            (!id_valid(target.mesh_id) || !id_valid(pixel.mesh_id) || pixel.mesh_id == target.mesh_id ||
                !arena_has(&dim->meshes, pixel.mesh_id)) &&
            Vector3DotProduct(pixel.normal, target.normal) > 0.99f) {
            const Vector3 delta = world_delta_meters(pixel.center, target.center, dim->chunk_size_m);
            const float plane_distance = std::fabs(Vector3DotProduct(delta, target.normal));
            const Vector3 planar = delta - target.normal * Vector3DotProduct(delta, target.normal);
            erase = plane_distance < 0.02f && safe_len(planar) <= radius_m;
        }
        if (!erase) {
            ++i;
            continue;
        }
        dim->painted_pixels[i] = dim->painted_pixels.back();
        dim->painted_pixels.pop_back();
        ++removed;
    }
    if (removed > 0) dim->paint_revision = ++next_paint_revision;
    return removed;
}

bool dimension_remove_mesh(Dimension* dim, u32 mesh_id) {
    const MeshInstance* mesh = dim ? arena_get(&dim->meshes, mesh_id) : nullptr;
    if (!mesh) return false;
    u32 chunk_id = dimension_find_chunk(dim, mesh->origin.chunk);
    Chunk* chunk = arena_get(&dim->chunks, chunk_id);
    if (!chunk || !chunk_remove_ref(chunk->meshes.data(), &chunk->mesh_count, mesh_id)) {
        // A caller may have moved the mesh since it was registered.
        chunk = nullptr;
        for (u32 slot = 0; slot < dim->chunks.count; ++slot) {
            Chunk& candidate = dim->chunks.data[slot];
            if (chunk_remove_ref(candidate.meshes.data(), &candidate.mesh_count, mesh_id)) {
                chunk_id = arena_id_at_slot(&dim->chunks, slot);
                chunk = &candidate;
                break;
            }
        }
    }
    if (chunk) {
        chunk->meshes.resize(chunk->mesh_count);
        chunk->mesh_revision = dim->mesh_topology_revision + 1;
    }
    if (chunk && chunk->mesh_count == 0 && chunk->sprite_count == 0) {
        dim->chunk_lookup.erase(chunk->coord);
        arena_remove(&dim->chunks, chunk_id);
    }
    arena_remove(&dim->meshes, mesh_id);
    if (dim->mesh_bounds_revision == dim->mesh_topology_revision) ++dim->mesh_bounds_revision;
    ++dim->mesh_topology_revision;
    return true;
}

u32 dimension_add_player(Dimension* dim, const char* name, Color color, WorldPos feet_pos, bool local) {
    canonicalize(&feet_pos, dim->chunk_size_m);

    PointMass bottom{};
    bottom.pos = worldpos_offset(feet_pos, {0.0f, player_radius_m, 0.0f}, dim->chunk_size_m);
    bottom.prev = bottom.pos;
    bottom.radius = player_radius_m;
    bottom.mass = 1.0f;
    bottom.inv_mass = 1.0f;
    bottom.friction = 0.85f;
    bottom.fixed = true;
    bottom.collideable = false;
    bottom.color = color;

    PointMass top = bottom;
    top.pos = worldpos_offset(feet_pos, {0.0f, player_stand_height_m - player_radius_m, 0.0f}, dim->chunk_size_m);
    top.prev = top.pos;

    const u32 bottom_id = physics_add_point_mass(&dim->physics, bottom);
    const u32 top_id = physics_add_point_mass(&dim->physics, top);

    Link body{};
    body.a = bottom_id;
    body.b = top_id;
    body.rest_length = player_stand_height_m - 2.0f * player_radius_m;
    body.stiffness = 1.0f;
    body.axis_lock = true;
    body.axis_lock_anchor_a = true;
    body.axis = {0.0f, 1.0f, 0.0f};
    body.collideable = false;
    body.radius = bottom.radius;
    body.color = color;
    const u32 link_id = physics_add_link(&dim->physics, body);

    PlayerEntity player{};
    copy_name(player.name, sizeof(player.name), name);
    player.color = color;
    player.bottom_mass = bottom_id;
    player.top_mass = top_id;
    player.body_link = link_id;
    player.body_radius = player_radius_m;
    player.current_height = player_stand_height_m;
    player.eye_height = player_stand_eye_m;
    player.local = local;
    return arena_acquire(&dim->players, player);
}

MeshGeometry make_box_geometry(const char* name, Vector3 size) {
    MeshGeometry g{};
    copy_name(g.name, sizeof(g.name), name);
    const Vector3 h = size * 0.5f;
    g.vertex_count = 8;
    g.vertices[0] = {-h.x, -h.y, -h.z};
    g.vertices[1] = { h.x, -h.y, -h.z};
    g.vertices[2] = { h.x,  h.y, -h.z};
    g.vertices[3] = {-h.x,  h.y, -h.z};
    g.vertices[4] = {-h.x, -h.y,  h.z};
    g.vertices[5] = { h.x, -h.y,  h.z};
    g.vertices[6] = { h.x,  h.y,  h.z};
    g.vertices[7] = {-h.x,  h.y,  h.z};

    const Triangle tris[] = {
        {0, 2, 1}, {0, 3, 2},
        {4, 5, 6}, {4, 6, 7},
        {0, 1, 5}, {0, 5, 4},
        {3, 6, 2}, {3, 7, 6},
        {1, 2, 6}, {1, 6, 5},
        {0, 4, 7}, {0, 7, 3},
    };
    g.triangle_count = static_cast<u32>(sizeof(tris) / sizeof(tris[0]));
    for (u32 i = 0; i < g.triangle_count; ++i) g.triangles[i] = tris[i];

    const Edge edges[] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},
        {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    g.edge_count = static_cast<u32>(sizeof(edges) / sizeof(edges[0]));
    for (u32 i = 0; i < g.edge_count; ++i) g.edges[i] = edges[i];
    return g;
}

MeshGeometry make_sphere_geometry() {
    MeshGeometry g{};
    int rings = 5, sides = 12;
    for (int j = 0; j <= rings; ++j)
        for (int i = 0; i < sides; ++i) {
            const float a = PI * j / rings, b = 2 * PI * i / sides;
            g.vertices[g.vertex_count++] = {.5f * std::sin(a) * std::cos(b), .5f * std::cos(a),
                                            .5f * std::sin(a) * std::sin(b)};
        }
    for (int j = 0; j < rings; ++j)
        for (int i = 0; i < sides; ++i) {
            const u16 a = j * sides + i, b = j * sides + (i + 1) % sides, c = a + sides, d = b + sides;
            if (j > 0)
                g.triangles[g.triangle_count++] = {a, b, c};
            if (j + 1 < rings)
                g.triangles[g.triangle_count++] = {c, b, d};
        }
    return g;
}
MeshGeometry make_wedge_geometry(const char* name, Vector3 size) {
    MeshGeometry g{};
    copy_name(g.name, sizeof(g.name), name);
    const Vector3 h = size * 0.5f;
    g.vertex_count = 6;
    g.vertices[0] = {-h.x, -h.y, -h.z};
    g.vertices[1] = { h.x, -h.y, -h.z};
    g.vertices[2] = {-h.x, -h.y,  h.z};
    g.vertices[3] = { h.x, -h.y,  h.z};
    g.vertices[4] = {-h.x,  h.y,  h.z};
    g.vertices[5] = { h.x,  h.y,  h.z};

    const Triangle tris[] = {
        {0, 1, 3}, {0, 3, 2},
        {2, 3, 5}, {2, 5, 4},
        {0, 2, 4},
        {1, 5, 3},
        {0, 4, 5}, {0, 5, 1},
    };
    g.triangle_count = static_cast<u32>(sizeof(tris) / sizeof(tris[0]));
    for (u32 i = 0; i < g.triangle_count; ++i) g.triangles[i] = tris[i];

    const Edge edges[] = {
        {0, 1}, {1, 3}, {3, 2}, {2, 0},
        {2, 4}, {3, 5}, {4, 5}, {0, 4}, {1, 5},
    };
    g.edge_count = static_cast<u32>(sizeof(edges) / sizeof(edges[0]));
    for (u32 i = 0; i < g.edge_count; ++i) g.edges[i] = edges[i];
    return g;
}

void material_stack_push(MaterialStack* stack, MaterialLayer layer) {
    if (stack->count < max_material_layers) {
        stack->layers[stack->count++] = layer;
    }
}

Color resolve_mesh_color(const MeshInstance* mesh) {
    Color color = mesh->color;
    for (u32 i = 0; i < mesh->materials.count; ++i) {
        if (mesh->materials.layers[i].has_color) {
            color = mesh->materials.layers[i].color;
        }
    }
    return color;
}

Vector3 resolve_mesh_emission(const MeshInstance* mesh) {
    Vector3 emission{};
    if (!mesh) return emission;
    for (u32 i = 0; i < mesh->materials.count; ++i) {
        const MaterialLayer& layer = mesh->materials.layers[i];
        if (!layer.has_emission) continue;
        const float strength = fmaxf(0.0f, layer.emission);
        emission = {
            std::pow(static_cast<float>(layer.emission_color.r) / 255.0f, 2.2f) * strength,
            std::pow(static_cast<float>(layer.emission_color.g) / 255.0f, 2.2f) * strength,
            std::pow(static_cast<float>(layer.emission_color.b) / 255.0f, 2.2f) * strength
        };
    }
    return emission;
}

float resolve_mesh_reflectivity(const MeshInstance* mesh) {
    float reflectivity = 0.0f;
    if (!mesh) return reflectivity;
    for (u32 i = 0; i < mesh->materials.count; ++i) {
        const MaterialLayer& layer = mesh->materials.layers[i];
        if (layer.has_reflectivity) reflectivity = clampf(layer.reflectivity, 0.0f, 1.0f);
    }
    return reflectivity;
}

WorldPos player_feet_pos(const Dimension* dim, const PlayerEntity* player) {
    const PointMass* bottom = arena_get(&dim->physics.masses, player->bottom_mass);
    if (!bottom) return {};
    return worldpos_offset(bottom->pos, {0.0f, -bottom->radius, 0.0f}, dim->chunk_size_m);
}

WorldPos player_eye_pos(const Dimension* dim, const PlayerEntity* player) {
    WorldPos feet = player_feet_pos(dim, player);
    if (!id_valid(feet.dimension)) return {};
    return worldpos_offset(feet, {0.0f, player->eye_height, 0.0f}, dim->chunk_size_m);
}

} // namespace ol
