// Fast forward lighting. Keep one small shadow atlas per recently visited
// coordinate frame. A camera turn, paint stroke or light color change never
// requires rebuilding shadows. Portal previews use the landing frame's atlas.
constexpr int fast_sky_size = 768;
constexpr int fast_lamp_size = 160;
constexpr int fast_lamp_shadows = 4;
constexpr float fast_sky_width = 96.f;
constexpr float fast_sky_depth = 128.f;
static const Vector3 fast_sun = safe_norm({0.4375f, 1.f, 0.25f});

struct FastLight {
    Vector3 center;
    Vector4 axis;
    Vector3 intensity;
    float range, radius_sq, score;
};

struct FastAtlas {
    u64 age = 0, instance = 0, topology = 0, casters = 0, sky_key = 0;
    WorldPos anchor{};
    GLuint sky = 0, lamps = 0;
    std::array<u64, fast_lamp_shadows> lamp_keys{};
    std::vector<FastLight> emissive;
};

struct FastLightingCache {
    // Two recursive portal chains and the main view, plus one spare for
    // a crossing. Avoid thrashing the oldest map in a seven-view frame.
    std::array<FastAtlas, 2*portal_max_crossings+2> atlases{};
    FastAtlas* active = nullptr;
    u64 clock = 0, uploaded_casters = 0;
    Shader depth{};
    GLuint framebuffer = 0, vao = 0, vertices = 0;
    GLuint empty_sky = 0, empty_lamps = 0;
    RenderTexture2D mirror{};
    Vector4 mirror_plane{};
    bool mirror_active = false;
    std::vector<u32> ids;
    std::vector<const MeshInstance*> gate_blockers;
    std::vector<Vector3> triangles;
    std::vector<FastLight> lights;
    Vector3 sky_top{}, sky_bottom{};
    std::array<Vector4, 4> gates{};
    std::array<Vector3, 4> gate_energy{};
    int gate_count = 0, shadow_count = 0;
};

static void shutdown_fast_lighting(RenderState* renderer) {
    FastLightingCache* cache = renderer->fast_cache;
    if (!cache) return;
    for (auto& atlas : cache->atlases) {
        glDeleteTextures(1, &atlas.sky);
        glDeleteTextures(1, &atlas.lamps);
    }
    glDeleteBuffers(1, &cache->vertices);
    glDeleteTextures(1, &cache->empty_sky);
    glDeleteTextures(1, &cache->empty_lamps);
    if (cache->mirror.id) UnloadRenderTexture(cache->mirror);
    glDeleteVertexArrays(1, &cache->vao);
    glDeleteFramebuffers(1, &cache->framebuffer);
    if (cache->depth.id) UnloadShader(cache->depth);
    delete cache;
    renderer->fast_cache = nullptr;
}

static void init_fast_depth(FastLightingCache& cache) {
    cache.depth = LoadShaderFromMemory(
        "#version 430\nlayout(location=0) in vec3 vertexPosition; uniform mat4 mvp;"
        "void main() { gl_Position = mvp * vec4(vertexPosition, 1.0); }",
        "#version 430\nvoid main() {}");
    glGenFramebuffers(1, &cache.framebuffer);
    glGenVertexArrays(1, &cache.vao);
    glGenBuffers(1, &cache.vertices);
    glBindVertexArray(cache.vao);
    glBindBuffer(GL_ARRAY_BUFFER, cache.vertices);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vector3), nullptr);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

static GLuint fast_depth_texture(GLenum target, int size, int cubes = 1) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(target, texture);
    if (target == GL_TEXTURE_2D)
        glTexStorage2D(target, 1, GL_DEPTH_COMPONENT24, size, size);
    else
        glTexStorage3D(target, 1, GL_DEPTH_COMPONENT24, size, size, 6 * cubes);
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(target, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexParameteri(target, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(target, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glBindTexture(target, 0);
    return texture;
}

static FastLightingCache& fast_cache(RenderState* renderer) {
    if (!renderer->fast_cache) {
        renderer->fast_cache = new FastLightingCache{};
        // Drivers validate all active shadow samplers, even when an unlit
        // branch or an empty light list guarantees the texels are unused.
        glActiveTexture(GL_TEXTURE14);
        renderer->fast_cache->empty_sky = fast_depth_texture(GL_TEXTURE_2D, 1);
        glActiveTexture(GL_TEXTURE15);
        renderer->fast_cache->empty_lamps = fast_depth_texture(GL_TEXTURE_CUBE_MAP_ARRAY, 1);
        glActiveTexture(GL_TEXTURE0);
    }
    return *renderer->fast_cache;
}

static void bind_raster_shadow_maps(RenderState* renderer, bool fast) {
    const auto& cache = fast_cache(renderer);
    const auto* atlas = fast ? cache.active : nullptr;
    glActiveTexture(GL_TEXTURE14);
    glBindTexture(GL_TEXTURE_2D, atlas && atlas->sky ? atlas->sky : cache.empty_sky);
    glActiveTexture(GL_TEXTURE15);
    glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY, atlas && atlas->lamps ? atlas->lamps : cache.empty_lamps);
    glActiveTexture(GL_TEXTURE0);
}

static FastAtlas& fast_select_atlas(FastLightingCache& cache, const Dimension* dim, WorldPos anchor) {
    auto* chosen = &cache.atlases[0];
    for (auto& atlas : cache.atlases) {
        if (atlas.instance == dim->instance_id && ChunkCoordEqual{}(atlas.anchor.chunk, anchor.chunk)) {
            chosen = &atlas;
            break;
        }
        if (atlas.age < chosen->age) chosen = &atlas;
    }
    if (!chosen->age || chosen->instance != dim->instance_id || !ChunkCoordEqual{}(chosen->anchor.chunk, anchor.chunk)) {
        chosen->instance = dim->instance_id;
        chosen->anchor = anchor;
        chosen->topology = chosen->sky_key = 0;
        chosen->lamp_keys.fill(0);
    }
    chosen->age = ++cache.clock;
    cache.active = chosen;
    return *chosen;
}

// Mesh lights use a single finite source per object. Its projected area
// averaged over a sphere is one quarter of the surface area of a convex body.
// This avoids both per-triangle light loops and seams between cube faces.
static void fast_mesh_light(FastAtlas& atlas, const Dimension* dim, const MeshInstance& mesh, Vector3 emission) {
    const auto* geometry = arena_get(&dim->geometries, mesh.geometry);
    if (!geometry) return;
    const Matrix basis = matrix_no_translation(mesh.se3);
    Vector3 center{};
    float area = 0;
    for (u32 i = 0; i < geometry->triangle_count; ++i) {
        const Triangle tri = geometry->triangles[i];
        const Vector3 a = Vector3Transform(geometry->vertices[tri.a], basis);
        const Vector3 b = Vector3Transform(geometry->vertices[tri.b], basis);
        const Vector3 c = Vector3Transform(geometry->vertices[tri.c], basis);
        const float weight = 0.5f * safe_len(Vector3CrossProduct(b-a, c-a));
        center = center + (a+b+c) * weight;
        area += weight;
    }
    if (area < 0.000001f) return;
    center = world_delta_meters(mesh.origin, atlas.anchor, dim->chunk_size_m) + center * (1.f / (3.f*area));
    atlas.emissive.push_back({center, {0,-1,0,-1}, emission * (6.f*area/PI),
                              48.f, std::max(0.04f, area/12.f), 0});
}

static void fast_gather_meshes(FastLightingCache& cache, const Dimension* dim, FastAtlas& atlas) {
    cache.ids.clear();
    const float radius = clampf(80.f / dim->chunk_size_m, 2.f, 8.f);
    for_each_radiance_chunk(dim, atlas.anchor.chunk, radius, [&](const Chunk& chunk) {
        for (u32 i = 0; i < chunk.mesh_count; ++i)
            cache.ids.push_back(chunk.meshes[i]);
    });
    std::sort(cache.ids.begin(), cache.ids.end());
    cache.ids.erase(std::unique(cache.ids.begin(), cache.ids.end()), cache.ids.end());
    atlas.emissive.clear();
    atlas.casters = radiance_hash_world_pos(dim->instance_id, atlas.anchor);
    size_t count = 0;
    for (u32 id : cache.ids) {
        const auto* mesh = arena_get(&dim->meshes, id);
        if (!mesh || !mesh->visible || mesh->ray_only) continue;
        const auto emission = resolve_mesh_emission(mesh);
        if (Vector3LengthSqr(emission) > 1.e-8f) {
            fast_mesh_light(atlas, dim, *mesh, emission);
            continue;
        }
        cache.ids[count++] = id;
        atlas.casters = radiance_hash_add(atlas.casters, paint_mesh_signature(*mesh, id));
    }
    cache.ids.resize(count);
    atlas.topology = dim->mesh_topology_revision;
}

static void fast_build_casters(FastLightingCache& cache, const Dimension* dim, const FastAtlas& atlas) {
    cache.triangles.clear();
    Vector3 vertices[max_vertices_per_geometry];
    for (u32 id : cache.ids) {
        const auto* mesh = arena_get(&dim->meshes, id);
        const auto* geometry = arena_get(&dim->geometries, mesh->geometry);
        if (!geometry) continue;
        const Matrix basis = matrix_no_translation(mesh->se3);
        const Vector3 origin = world_delta_meters(mesh->origin, atlas.anchor, dim->chunk_size_m);
        for (u32 i = 0; i < geometry->vertex_count; ++i)
            vertices[i] = Vector3Transform(geometry->vertices[i], basis) + origin;
        for (u32 i = 0; i < geometry->triangle_count; ++i) {
            const Triangle tri = geometry->triangles[i];
            cache.triangles.push_back(vertices[tri.a]);
            cache.triangles.push_back(vertices[tri.b]);
            cache.triangles.push_back(vertices[tri.c]);
        }
    }
}

static void fast_update_shadows(RenderState* renderer, const Dimension* dim, bool meshes_ready) {
    auto& cache = *renderer->fast_cache;
    auto& atlas = *cache.active;
    const bool use_sky = Vector3LengthSqr(cache.sky_top) + Vector3LengthSqr(cache.sky_bottom) > 0.00001f;
    const bool update_sky = use_sky && atlas.sky_key != atlas.casters;
    std::array<u64, fast_lamp_shadows> next_keys{};
    bool dirty = update_sky;
    for (int i = 0; i < cache.shadow_count; ++i) {
        const auto& light = cache.lights[i];
        u64 hash = atlas.casters;
        for (float v : {light.center.x, light.center.y, light.center.z, light.range})
            hash = radiance_hash_float(hash, v);
        dirty |= hash != atlas.lamp_keys[i];
        next_keys[i] = hash;
    }
    if (!dirty) return;
    // A moving light changes its projection, not the caster vertices.
    const bool upload = cache.uploaded_casters != atlas.casters;
    if (upload) {
        if (!meshes_ready) fast_gather_meshes(cache, dim, atlas);
        fast_build_casters(cache, dim, atlas);
    }
    rlDrawRenderBatchActive();
    GLint viewport[4]{}, draw_fbo = 0;
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fbo);
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, cache.framebuffer);
    glDrawBuffer(GL_NONE);
    glBindVertexArray(cache.vao);
    if (upload) {
        glBindBuffer(GL_ARRAY_BUFFER, cache.vertices);
        glBufferData(GL_ARRAY_BUFFER, cache.triangles.size()*sizeof(Vector3), cache.triangles.data(), GL_STREAM_DRAW);
        cache.uploaded_casters = atlas.casters;
    }
    glUseProgram(cache.depth.id);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 2.f);
    auto draw = [&](Matrix mvp) {
        if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
        glClear(GL_DEPTH_BUFFER_BIT);
        glUniformMatrix4fv(cache.depth.locs[SHADER_LOC_MATRIX_MVP], 1, GL_FALSE, MatrixToFloat(mvp));
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(cache.triangles.size()));
        ++renderer->debug_fast_shadow_passes;
        return true;
    };
    if (update_sky) {
        if (!atlas.sky) atlas.sky = fast_depth_texture(GL_TEXTURE_2D, fast_sky_size);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, atlas.sky, 0);
        glViewport(0, 0, fast_sky_size, fast_sky_size);
        // Shear onto XZ. A 16 m chunk spans exactly 128 texels so stepping
        // into the next chunk does not slide the shadow grid over the floor.
        Matrix m{};
        m.m0 = m.m9 = 2.f / fast_sky_width;
        m.m4 = -m.m0 * fast_sun.x / fast_sun.y;
        m.m5 = -m.m9 * fast_sun.z / fast_sun.y;
        m.m6 = -2.f / fast_sky_depth;
        m.m15 = 1.f;
        atlas.sky_key = draw(m) ? atlas.casters : 0;
    }
    if (cache.shadow_count && !atlas.lamps)
        atlas.lamps = fast_depth_texture(GL_TEXTURE_CUBE_MAP_ARRAY, fast_lamp_size, fast_lamp_shadows);
    glViewport(0, 0, fast_lamp_size, fast_lamp_size);
    constexpr Vector3 dirs[] = {{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}};
    for (int i = 0; i < cache.shadow_count; ++i) {
        if (atlas.lamp_keys[i] == next_keys[i]) continue;
        const auto& light = cache.lights[i];
        const Matrix projection = MatrixPerspective(PI/2, 1, 0.04, light.range);
        bool success = true;
        for (int face = 0; face < 6; ++face) {
            const Vector3 up = dirs[face].y == 0 ? Vector3{0,-1,0} : Vector3{0,0,dirs[face].y};
            const Matrix view = MatrixLookAt(light.center, light.center+dirs[face], up);
            glFramebufferTextureLayer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, atlas.lamps, 0, 6*i+face);
            success &= draw(MatrixMultiply(view, projection));
        }
        atlas.lamp_keys[i] = success ? next_keys[i] : 0;
        if (!success) cache.shadow_count = i;
    }
    glUseProgram(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glEnable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw_fbo);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
}

// One visibility query per source at the center of the exit, independent
// of the number of pixels receiving the transferred light.
static bool fast_exit_blocked(const FastLightingCache& cache, const Dimension* exit, WorldPos center, Vector3 delta) {
    const float length = safe_len(delta);
    if (length <= 0.04f) return false;
    const Vector3 dir = delta * (1.f / length);
    for (const auto* mesh : cache.gate_blockers) {
        const Vector3 p = world_delta_meters(mesh->origin, center, exit->chunk_size_m);
        const Vector3 nearest = dir * clampf(Vector3DotProduct(dir,p), 0.f, length);
        if (Vector3LengthSqr(nearest-p) > mesh->bounds_radius * mesh->bounds_radius) continue;
        const auto* shape = arena_get(&exit->geometries, mesh->geometry);
        if (!shape) continue;
        const Matrix m = matrix_no_translation(mesh->se3);
        for (u32 i = 0; i < shape->triangle_count; ++i) {
            const auto tri = shape->triangles[i];
            const Vector3 a = Vector3Transform(shape->vertices[tri.a],m);
            const Vector3 b = Vector3Transform(shape->vertices[tri.b],m);
            const Vector3 c = Vector3Transform(shape->vertices[tri.c],m);
            if (ray_intersects_scene_triangle(-p, dir, {a,b,c,b-a,c-a}, length)) return true;
        }
    }
    return false;
}

// Low-frequency, one-hop transfer. A nearby aperture is a finite diffuse
// source whose color comes from the exit sky, spotlights and mesh emitters.
// Compute this independently of camera culling so light from a doorway
// behind the observer cannot disappear when they turn around.
static void fast_portal_fill(FastLightingCache& cache, const Dimension* dim, const CameraView& view, const World* world) {
    cache.gate_count = 0;
    std::array<float, 4> scores{};
    for (const auto& gate : dim->portals) {
        if (!gate.enabled || gate.periodic || gate.source.center.dimension != view.anchor.dimension ||
            !portal_valid(gate)) continue;
        const auto* exit = gate.destination.center.dimension == view.anchor.dimension ? dim :
            world ? world_get_dimension(world, gate.destination.center.dimension) : nullptr;
        if (!exit) continue;
        const Matrix& basis = gate.source.basis;
        const float area = std::min(16.f, safe_len(Vector3CrossProduct(
            {basis.m0,basis.m1,basis.m2}, {basis.m4,basis.m5,basis.m6})));
        const Vector3 p = world_delta_meters(gate.source.center, view.anchor, dim->chunk_size_m);
        const Vector3 to_gate = p - Vector3{0,view.eye_height,0};
        const float d2 = Vector3LengthSqr(to_gate);
        const float fade = clampf((400.f-d2)/144.f, 0.f, 1.f);
        if (fade <= 0.f || area < 0.001f) continue;
        const float open = gate.distance_animated ?
            portal_iris_light(gate, safe_len(Vector3Transform(to_gate, MatrixInvert(basis)))) : 1.f;
        if (open <= 0.f) continue;
        Vector3 energy = (linear_color(exit->sky_top)+linear_color(exit->sky_bottom)) * 0.16f;
        const float fill = exit->ambient * 0.08f + exit->diffuse_fill;
        energy = energy + Vector3{fill,fill,fill};
        cache.gate_blockers.clear();
        std::array<Vector3,4> directions{}, colors{};
        std::array<float,4> power{};
        auto consider = [&](Vector3 delta, Vector3 color) {
            const float brightness = Vector3LengthSqr(color);
            const auto least = std::min_element(power.begin(),power.end());
            if (brightness <= *least) return;
            const auto index = least-power.begin();
            *least = brightness;
            directions[index] = delta;
            colors[index] = color;
        };
        for (const auto& lamp : exit->punctual_lights) {
            const auto delta = world_delta_meters(gate.destination.center, lamp.position, exit->chunk_size_m);
            const float sq = Vector3LengthSqr(delta);
            if (lamp.range <= 0.f || sq >= lamp.range * lamp.range) continue;
            const float cone = lamp.cone_cos < 0.f ? 1.f : clampf(
                (Vector3DotProduct(safe_norm(delta),lamp.direction)-lamp.cone_cos) /
                std::max(0.001f, 1.f-lamp.cone_cos), 0.f, 1.f);
            const float edge = 1.f - sq / (lamp.range*lamp.range);
            consider(delta * -1.f, lamp.intensity * (0.35f * cone * edge / (sq + area)));
        }
        for_each_radiance_chunk(exit, gate.destination.center.chunk, 1.75f, [&](const Chunk& chunk) {
            for (u32 i = 0; i < chunk.mesh_count; ++i) {
                const auto* mesh = arena_get(&exit->meshes, chunk.meshes[i]);
                if (!mesh || !mesh->visible || mesh->ray_only) continue;
                const Vector3 rgb = resolve_mesh_emission(mesh);
                if (Vector3LengthSqr(rgb) < 1.e-8f) {
                    cache.gate_blockers.push_back(mesh);
                    continue;
                }
                const auto delta = world_delta_meters(mesh->origin, gate.destination.center, exit->chunk_size_m);
                const float r2 = mesh->bounds_radius * mesh->bounds_radius;
                consider(delta, rgb * (2.f * r2 / (Vector3LengthSqr(delta) + area + r2)));
            }
        });
        for (size_t i = 0; i < power.size(); ++i)
            if (power[i] > 0 && !fast_exit_blocked(cache, exit, gate.destination.center, directions[i]))
                energy = energy + colors[i];
        energy = energy * (fade * open / std::max(1.f,safe_len(energy)*0.4f));
        const float score = safe_len(energy) * area / (d2 + area);
        const auto weakest = std::min_element(scores.begin(), scores.end());
        if (score <= *weakest) continue;
        *weakest = score;
        const int index = static_cast<int>(weakest - scores.begin());
        cache.gates[index] = {p.x,p.y,p.z,area};
        cache.gate_energy[index] = energy;
        cache.gate_count = std::max(index+1,cache.gate_count);
    }
}

static void prepare_fast_lighting(RenderState* renderer, const Dimension* dim, const CameraView& view, const World* world) {
    auto& cache = fast_cache(renderer);
    if (!cache.framebuffer) init_fast_depth(cache);
    auto anchor = radiance_anchor(dim, view);
    // Keep the shadow origin stable when terrain oscillates around y=0.
    if (anchor.chunk.y >= -1 && anchor.chunk.y <= 1) anchor.chunk.y = 0;
    auto& atlas = fast_select_atlas(cache, dim, anchor);
    fast_portal_fill(cache, dim, view, world);
    const bool gather = !dim->portal_meshes_immutable || atlas.topology != dim->mesh_topology_revision;
    if (gather) fast_gather_meshes(cache, dim, atlas);
    cache.lights = atlas.emissive;
    for (const auto& light : dim->punctual_lights) {
        if (light.range <= 0.04f || Vector3LengthSqr(light.intensity) < 1.e-8f) continue;
        const Vector3 p = world_delta_meters(light.position, atlas.anchor, dim->chunk_size_m);
        cache.lights.push_back({p, {light.direction.x, light.direction.y, light.direction.z, light.cone_cos},
                                light.intensity, light.range, 0.04f, 0});
    }
    // Sort by influence on the landing frame, not the eye. A portal
    // approach or tiny head movement should not swap which lights cast.
    for (auto& light : cache.lights)
        light.score = safe_len(light.intensity) / (1.f + Vector3LengthSqr(light.center));
    std::partial_sort(cache.lights.begin(), cache.lights.begin()+std::min<size_t>(8,cache.lights.size()),
                      cache.lights.end(), [](const FastLight& a, const FastLight& b) { return a.score > b.score; });
    if (cache.lights.size() > 8) cache.lights.resize(8);
    renderer->debug_fast_lights = static_cast<u32>(cache.lights.size());
    cache.sky_top = linear_color(dim->sky_top) * 0.55f;
    cache.sky_bottom = linear_color(dim->sky_bottom) * 0.55f;
    if (renderer->content_textures.contains(dim->sky_texture_id)) {
        const auto& pixels = renderer->content_texels;
        const u32 i = dim->sky_texture_id * 3;
        const u32 offset = pixels[i], w = pixels[i+1], h = pixels[i+2];
        for (u32 row = 0; row < 4; ++row)
            for (u32 col = 0; col < 8; ++col) {
                const u32 idx = offset + ((2*row+1)*h/8)*w + (2*col+1)*w/16;
                auto& sky = row < 2 ? cache.sky_top : cache.sky_bottom;
                sky = sky + linear_color(std::bit_cast<Color>(pixels[idx])) * (0.55f/16.f);
            }
    }
    cache.shadow_count = std::min<int>(fast_lamp_shadows, static_cast<int>(cache.lights.size()));
    if (cache.depth.id && cache.depth.id != rlGetShaderIdDefault()) fast_update_shadows(renderer, dim, gather);
    else cache.shadow_count = 0;
}

static void bind_fast_lighting(RenderState* renderer, Shader shader, const Dimension* dim, const CameraView& view) {
    const auto& cache = *renderer->fast_cache;
    const auto& atlas = *cache.active;
    const auto loc = [&](const char* name) { return cached_shader_location(renderer, shader, name); };
    const Vector3 delta = world_delta_meters(atlas.anchor, view.anchor, dim->chunk_size_m);
    const Vector4 center{delta.x, delta.y, delta.z, atlas.sky_key ? 2.f/fast_sky_width : 0.f};
    const Vector4 sun{fast_sun.x, fast_sun.y, fast_sun.z, 1.f/fast_sky_depth};
    SetShaderValue(shader, loc("skyTop"), &cache.sky_top, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader, loc("skyBottom"), &cache.sky_bottom, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader, loc("fastShadowCenter"), &center, SHADER_UNIFORM_VEC4);
    SetShaderValue(shader, loc("fastSun"), &sun, SHADER_UNIFORM_VEC4);
    const bool mirror = cache.mirror_active && (!renderer->portal_pass || !renderer->portal_pass->depth);
    const Vector2 scale = mirror ? Vector2{1.f/renderer->native_w, 1.f/renderer->native_h} : Vector2{};
    SetShaderValue(shader, loc("fastMirrorScale"), &scale, SHADER_UNIFORM_VEC2);
    if (mirror) {
        SetShaderValue(shader, loc("fastMirrorPlane"), &cache.mirror_plane, SHADER_UNIFORM_VEC4);
        glActiveTexture(GL_TEXTURE13);
        glBindTexture(GL_TEXTURE_2D, cache.mirror.texture.id);
        glActiveTexture(GL_TEXTURE0);
    }
    SetShaderValue(shader, loc("fastGateCount"), &cache.gate_count, SHADER_UNIFORM_INT);
    if (cache.gate_count) {
        SetShaderValueV(shader, loc("fastGate[0]"), cache.gates.data(), SHADER_UNIFORM_VEC4, cache.gate_count);
        SetShaderValueV(shader, loc("fastGateLight[0]"), cache.gate_energy.data(), SHADER_UNIFORM_VEC3, cache.gate_count);
    }
    Vector4 body{};
    for (u32 i = 0; i < dim->players.count; ++i) {
        const auto& player = dim->players.data[i];
        if (!player.connected || !player.local) continue;
        const auto feet = player_feet_pos(dim, &player);
        if (!id_valid(feet.dimension)) continue;
        const Vector3 p = world_delta_meters(feet, view.anchor, dim->chunk_size_m);
        body = {p.x, p.y, p.z, player.body_radius};
        break;
    }
    SetShaderValue(shader, loc("fastPlayer"), &body, SHADER_UNIFORM_VEC4);
    const int count = static_cast<int>(cache.lights.size());
    SetShaderValue(shader, loc("fastShadowCount"), &cache.shadow_count, SHADER_UNIFORM_INT);
    SetShaderValue(shader, loc("POINT_LIGHT_COUNT"), &count, SHADER_UNIFORM_INT);
    if (!count) return;
    std::array<Vector4,8> positions{}, axes{};
    std::array<Vector3,8> intensities{};
    std::array<float,8> radii{};
    for (int i = 0; i < count; ++i) {
        const auto& light = cache.lights[i];
        const Vector3 p = light.center + delta;
        positions[i] = {p.x, p.y, p.z, light.range};
        axes[i] = light.axis;
        intensities[i] = light.intensity;
        radii[i] = light.radius_sq;
    }
    SetShaderValueV(shader, loc("POINT_POSITION_RANGE[0]"), positions.data(), SHADER_UNIFORM_VEC4, count);
    SetShaderValueV(shader, loc("POINT_AXIS_CONE[0]"), axes.data(), SHADER_UNIFORM_VEC4, count);
    SetShaderValueV(shader, loc("POINT_INTENSITY[0]"), intensities.data(), SHADER_UNIFORM_VEC3, count);
    SetShaderValueV(shader, loc("fastRadiusSq[0]"), radii.data(), SHADER_UNIFORM_FLOAT, count);
}

static void render_dimension_scene(RenderState*, Dimension*, const CameraView&, u32, const World*);

// One bounded planar reflection per player frame. Reflect the eye and its
// affine view basis and clip at the actual mirror face, just like the exit
// plane of a portal. A mirror cannot recursively request another view.
static void render_fast_mirror(RenderState* renderer, Dimension* dim, const CameraView& view,
                               const World* world, const PortalPass& root) {
    auto& cache = fast_cache(renderer);
    cache.mirror_active = false;
    const Vector3 eye{0,view.eye_height,0};
    const int w = renderer->native_w, h = renderer->native_h;
    const Camera3D camera{eye,eye+root.forward,{0,1,0},renderer->fov,CAMERA_PERSPECTIVE};
    const auto frustum = make_mesh_cull_frustum(camera,w,h);
    float best = 0.002f, distance = 0;
    Vector3 n{};
    for_each_radiance_chunk(dim, view.anchor.chunk, 3.5f, [&](const Chunk& chunk) {
        for (u32 i=0; i<chunk.mesh_count; ++i) {
            const auto* mesh = arena_get(&dim->meshes,chunk.meshes[i]);
            if (!mesh || !mesh->visible || !mesh->materials.count || mesh->ray_only ||
                resolve_mesh_reflectivity(mesh)<0.8f || !mesh_intersects_camera_frustum(*mesh,*dim,view,frustum)) continue;
            const auto* shape = arena_get(&dim->geometries,mesh->geometry);
            if (!shape) continue;
            const auto p = world_delta_meters(mesh->origin,view.anchor,dim->chunk_size_m)-eye;
            const Matrix basis = matrix_no_translation(mesh->se3);
            for (u32 j=0; j<shape->triangle_count; ++j) {
                const auto tri = shape->triangles[j];
                const Vector3 a = Vector3Transform(shape->vertices[tri.a],basis)+p;
                const Vector3 b = Vector3Transform(shape->vertices[tri.b],basis)+p;
                const Vector3 c = Vector3Transform(shape->vertices[tri.c],basis)+p;
                const Vector3 cross = Vector3CrossProduct(b-a,c-a);
                const float weight = -Vector3DotProduct(cross,a);
                if (weight <= 0) continue;
                const float d = std::max(.01f,safe_len((a+b+c)/3.f));
                const float score = weight/(d*d*d);
                if (score <= best) continue;
                best = score;
                n = safe_norm(cross);
                distance = -Vector3DotProduct(n,a);
            }
        }
    });
    if (distance < .01f) return;
    const int tw = std::min(384,w), th = std::max(1,h*tw/w);
    if (cache.mirror.texture.width!=tw || cache.mirror.texture.height!=th) {
        if (cache.mirror.id) UnloadRenderTexture(cache.mirror);
        cache.mirror = LoadRenderTexture(tw,th);
        if (!cache.mirror.id) return;
        SetTextureFilter(cache.mirror.texture,TEXTURE_FILTER_BILINEAR);
        SetTextureWrap(cache.mirror.texture,TEXTURE_WRAP_CLAMP);
    }
    if (!cache.mirror.id) return;
    glActiveTexture(GL_TEXTURE13);
    glBindTexture(GL_TEXTURE_2D,0);
    glActiveTexture(GL_TEXTURE0);
    PortalPass reflected{};
    reflected.depth=1;
    reflected.reflection=true;
    reflected.forward=Vector3Reflect(root.forward,n);
    reflected.right=Vector3Reflect(root.right,n);
    reflected.up=Vector3Reflect(root.up,n);
    const float scale=std::tan(renderer->fov*DEG2RAD*.5f);
    const Matrix basis=portal_ray_basis(reflected.right/(scale*tw/th),reflected.up/scale,-reflected.forward);
    reflected.view_matrix=MatrixMultiply(MatrixTranslate(0,-view.eye_height,0),MatrixInvert(basis));
    reflected.clip_eye={0,0,-distance,1};
    reflected.clip_forward.z=Vector3DotProduct(n,reflected.forward);
    reflected.clip_right.z=Vector3DotProduct(n,reflected.right);
    reflected.clip_up.z=Vector3DotProduct(n,reflected.up);
    CameraView child=view;
    child.anchor=worldpos_offset(view.anchor,n*(-2.f*distance),dim->chunk_size_m);
    child.has_lighting_chunk=true;
    child.lighting_chunk=view.anchor.chunk;
    const auto target=renderer->target;
    renderer->target=cache.mirror;
    renderer->native_w=tw;
    renderer->native_h=th;
    renderer->portal_pass=&reflected;
    render_dimension_scene(renderer,dim,child,invalid_id,world);
    renderer->portal_pass=nullptr;
    renderer->target=target;
    renderer->native_w=w;
    renderer->native_h=h;
    cache.mirror_plane={n.x,n.y,n.z,Vector3DotProduct(n,eye)-distance};
    cache.mirror_active=true;
}
