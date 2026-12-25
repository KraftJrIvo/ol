// Portal rays use the same textured triangle representation and BVH builder
// as the independent reference renderer. Keep coordinates local to each exit
// chunk, including portals which connect dimensions with different chunk sizes.
struct PortalStaticRegion {
    WorldPos anchor{};
    u64 signature=0;
    u64 checked_topology=0, local_revision=0, near_revision=0;
    std::vector<Vector4> geometry{};
    std::vector<GpuRadianceEmitter> lamps{};
    u32 nodes_offset=0, node_count=0, gpu_offset=invalid_id;
    bool used=false;
};

// Prefetching a strip of terrain outside a portal's BVH cannot change the
// light entering the doorway. Recheck only on edits. The newest per-chunk
// revision captures insertions and changes. The count also catches the last
// mesh disappearing from a chunk, even when its entire record was removed.
static u64 portal_region_revision(const Dimension& dim, PortalStaticRegion& region, u64 identity, float radius) {
    if (!dim.portal_meshes_immutable || dim.mesh_bounds_revision != dim.mesh_topology_revision) {
        region.near_revision=dim.mesh_topology_revision;
        return dim.mesh_topology_revision;
    }
    const u64 key=radiance_hash_add(identity,dim.mesh_topology_revision);
    if (region.checked_topology==key) return region.local_revision;
    u64 newest=0, count=0, near_newest=0, near_count=0;
    for (u32 i=0;i<dim.chunks.count;++i) {
        const auto& chunk=dim.chunks.data[i];
        const float distance=chunk_distance(chunk.coord,region.anchor.chunk);
        if (!chunk.mesh_count || distance>radius) continue;
        newest=std::max(newest,chunk.mesh_revision);
        ++count;
        if (distance<=dim.quality_render_radius_chunks) {
            near_newest=std::max(near_newest,chunk.mesh_revision);
            ++near_count;
        }
    }
    region.checked_topology=key;
    region.local_revision=radiance_hash_add(newest,count);
    region.near_revision=radiance_hash_add(near_newest,near_count);
    return region.local_revision;
}

struct PortalZone {
    const Dimension* dim = nullptr;
    WorldPos anchor{};
    int depth = 0;
    bool destination = false;
    std::vector<std::pair<const Portal*,u32>> links{};
    u32 static_region=invalid_id;
    u64 scene_key=0, links_key=0, lighting_key=0, emitter_pose=0, incoming_motion=0;
};

struct PortalImage {
    Vector2 low{}, high{};
    unsigned texture=0;
    bool retained=false;
    Matrix source_to_crop{};
    u64 key=0, rendered=0;
    Vector2 iris={-1.f,1.f};
};
struct PortalPass {
    int depth=0, zone=0;
    bool reflection=false;
    WorldPos avatar_feet{};
    float avatar_eye_height=0;
    Vector3 forward{}, right{}, up{}; // ray to NDC (x,y) = forward + x*right + y*up
    Vector4 clip_eye{};
    Vector3 clip_forward{}, clip_right{}, clip_up{};
    Matrix view_matrix=MatrixIdentity();
    std::vector<PortalImage> images{};
};
struct PortalField { u64 signature=0; RenderTexture2D target{}; };

struct PortalSnapshot {
    Texture2D color{};
    WorldPos eye{};
    Matrix ray_to_crop{};
    u64 key=0, content=0, rendered=0, used=0;
};

struct PortalRenderCache {
    Shader composite{};
    Shader fast_view{};
    bool fast_attempted = false;
    GLuint geometry_view = 0;
    GLint max_geometry_words = 0;
    // Only small root apertures park color. Lighting/depth resources continue
    // to follow the normal room budget independently.
    std::array<PortalSnapshot,12> snapshots{};
    u64 frame=0, snapshot_content=0;
    WorldPos last_eye{};
    Vector3 last_forward{};
    int eye_still=0, view_still=0;
    std::vector<PortalZone> zones{};
    std::vector<PortalField> fields{};
    std::vector<RenderTexture2D> targets{};
    std::vector<u64> previous_previews, current_previews;
    bool opened_preview = false;
    bool defer_new_side_views=false;
    int active_zone=0;
    WorldPos anchor{};
    u32 geometry_buffer = 0, geometry_capacity = 0;
    u32 state_buffer = 0, state_capacity = 0;
    std::vector<const Portal*> entrances{};
    bool shader_attempted = false;
    bool reference_attempted = false;
    bool variants_active = false;
    std::array<Shader,3> alternate{};
    u64 state_signature=0;
    std::vector<PortalStaticRegion> static_regions{};
};

static void shutdown_portal_rendering(RenderState* renderer) {
    if (!renderer) return;
    renderer->portal_pass=nullptr;
    renderer->exit_clip_enabled.clear();
    if (PortalRenderCache* cache = renderer->portal_cache) {
        if (cache->geometry_buffer || cache->state_buffer) {
            // Release the indexed reads and sampled hit/field/crop textures
            // before their GL names can be reused by another session.
            rlBindShaderBuffer(0,7);
            rlBindShaderBuffer(0,8);
            for (int unit=6;unit<=13;++unit) {
                glActiveTexture(GL_TEXTURE0+unit);
                glBindTexture(GL_TEXTURE_2D,0);
            }
            glActiveTexture(GL_TEXTURE0);
        }
        if (cache->composite.id) UnloadShader(cache->composite);
        if (cache->fast_view.id) UnloadShader(cache->fast_view);
        if (cache->geometry_view) glDeleteTextures(1, &cache->geometry_view);
        for (Shader shader : cache->alternate) if (shader.id) UnloadShader(shader);
        if (cache->geometry_buffer) rlUnloadShaderBuffer(cache->geometry_buffer);
        if (cache->state_buffer) rlUnloadShaderBuffer(cache->state_buffer);
        for (auto& f : cache->fields) if (f.target.id) unload_color_render_texture(&f.target);
        for (auto& snapshot : cache->snapshots) if (snapshot.color.id) UnloadTexture(snapshot.color);
        for (auto& t : cache->targets) if (t.id) UnloadRenderTexture(t);
        delete cache;
        renderer->portal_cache = nullptr;
    }
    if (renderer->portal_shader.id) UnloadShader(renderer->portal_shader);
    renderer->portal_shader = {};
    renderer->portal_shader_ready = false;
    renderer->portal_transport_signature = 0;
}

static void switch_portal_shaders(RenderState* renderer,bool active) {
    PortalRenderCache* cache=renderer->portal_cache;
    if (!cache || cache->variants_active==active) return;
    Shader* current[]={&renderer->radiance_cascade_shader,&renderer->surface_lighting_shader,&renderer->pathtrace_comparison_shader};
    for(int i=0;i<3;++i) if (cache->alternate[i].id) std::swap(*current[i],cache->alternate[i]);
    cache->variants_active=active;
}

static Vector4 portal_word(Vector3 v, float w = 0.0f) { return {v.x,v.y,v.z,w}; }
static Vector4 portal_indices(u32 a, u32 b, u32 c, u32 d) {
    return std::bit_cast<Vector4>(std::array<u32,4>{a,b,c,d});
}

template<class Record>
static u32 append_portal_records(std::vector<Vector4>& words, const std::vector<Record>& records) {
    static_assert(sizeof(Record) % sizeof(Vector4) == 0);
    const u32 offset = static_cast<u32>(words.size());
    words.resize(words.size() + records.size() * (sizeof(Record) / sizeof(Vector4)));
    if (!records.empty()) std::memcpy(words.data()+offset, records.data(), records.size()*sizeof(Record));
    return offset;
}

static void append_portal_basis(std::vector<Vector4>& words, Matrix m) {
    words.push_back({m.m0,m.m1,m.m2,0});
    words.push_back({m.m4,m.m5,m.m6,0});
    words.push_back({m.m8,m.m9,m.m10,0});
}

static void portal_screen_quad(Vector2 low,Vector2 high) {
    rlBegin(RL_QUADS);
    rlColor4ub(255,255,255,255);
    rlVertex3f(low.x,low.y,0); rlVertex3f(high.x,low.y,0);
    rlVertex3f(high.x,high.y,0); rlVertex3f(low.x,high.y,0);
    rlEnd();
    rlDrawRenderBatchActive();
}

static void bind_portal_textures(RenderState* renderer) {
    for (u32 id=render_texture_life; id<=render_texture_roof; ++id) {
        glActiveTexture(GL_TEXTURE6+id-render_texture_life);
        glBindTexture(GL_TEXTURE_2D,render_texture(renderer,id).id);
    }
    glActiveTexture(GL_TEXTURE0);
    bind_content_texels(renderer);
}

static bool update_portal_light_field(RenderState* renderer,PortalRenderCache& cache,u64 signature) {
    if (!renderer->portal_shader_ready) return false;
    const int zone=cache.active_zone;
    if (cache.fields.size()<=static_cast<size_t>(zone)) cache.fields.resize(zone+1);
    PortalField& field=cache.fields[zone];
    signature = radiance_hash_add(signature, cache.zones[zone].incoming_motion);
    // Zone indices are local to the camera. Reuse a prepared field across a
    // crossing even if that same room moved to a different graph slot.
    if (field.signature!=signature) {
        auto ready=std::find_if(cache.fields.begin(),cache.fields.end(),[&](const auto& f) {
            return f.signature==signature && f.target.id;
        });
        if (ready!=cache.fields.end()) std::swap(field,*ready);
    }
    if (field.signature!=signature) {
        const int count=static_cast<int>(cache.zones[zone].links.size());
        const int columns=static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
        const int width=48*columns,height=48*((count+columns-1)/columns);
        if (field.target.texture.width!=width || field.target.texture.height!=height) {
            if (field.target.id) unload_color_render_texture(&field.target);
            field.target=load_color_render_texture(width,height,PIXELFORMAT_UNCOMPRESSED_R16G16B16A16);
            if (!field.target.id) return false;
            SetTextureFilter(field.target.texture,TEXTURE_FILTER_BILINEAR);
        }
        const Shader shader=renderer->portal_shader;
        BeginTextureMode(field.target);
        BeginShaderMode(shader);
        bind_portal_textures(renderer);
        const int zones=static_cast<int>(cache.zones.size());
        SetShaderValue(shader,cached_shader_location(renderer,shader,"PORTAL_ZONE_COUNT"),&zones,SHADER_UNIFORM_INT);
        SetShaderValue(shader,cached_shader_location(renderer,shader,"PORTAL_ROOT_ZONE"),&zone,SHADER_UNIFORM_INT);
        const int yes=1,no=0;
        const int loc=cached_shader_location(renderer,shader,"BAKE_LIGHT");
        SetShaderValue(shader,loc,&yes,SHADER_UNIFORM_INT);
        SetShaderValue(shader,cached_shader_location(renderer,shader,"BAKE_COLUMNS"),&columns,SHADER_UNIFORM_INT);
        portal_screen_quad({-1,-1},{1,1});
        SetShaderValue(shader,loc,&no,SHADER_UNIFORM_INT);
        EndShaderMode();
        EndTextureMode();
        field.signature=signature;
    }
    glActiveTexture(GL_TEXTURE12);
    glBindTexture(GL_TEXTURE_2D,field.target.texture.id);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

static u64 portal_hash_word(u64 hash, Vector4 value) {
    for (u32 word : std::bit_cast<std::array<u32,4>>(value)) hash = radiance_hash_add(hash, word);
    return hash;
}

static u64 portal_frame_key(u64 hash, const PortalFrame& f) {
    hash = radiance_hash_world_pos(hash, f.center);
    for (float value : {f.basis.m0, f.basis.m1, f.basis.m2, f.basis.m4, f.basis.m5, f.basis.m6,
                        f.basis.m8, f.basis.m9, f.basis.m10}) hash = radiance_hash_float(hash, value);
    return hash;
}

void renderer_prepare_portal_shaders(RenderState* renderer) {
    if (!renderer->portal_cache) renderer->portal_cache = new PortalRenderCache{};
    auto& cache = *renderer->portal_cache;
    // Compositing a prepared view never needs portal BVH traversal. Keep
    // those registers and branches out of the full-screen entry path.
    if (!cache.fast_attempted && !cache.shader_attempted)
        cache.composite = load_embedded_fragment_shader(res_portal_view_frag, res_portal_view_frag_len,
            nullptr, res_portal_view_vert, true, PortalViewShader::composite);
    // A cropped view already uses the destination's renderer. Only tiny,
    // distant or nested openings need a fallback ray. Keep the intensive
    // secondary-ray and irradiance programs off low-power systems entirely.
    if (using_raster_portals(renderer)) {
        if (!cache.fast_attempted) {
            cache.fast_attempted = true;
            glGetIntegerv(GL_MAX_TEXTURE_BUFFER_SIZE, &cache.max_geometry_words);
            cache.fast_view = load_embedded_fragment_shader(res_portal_view_frag, res_portal_view_frag_len,
                nullptr, res_portal_view_vert, true, PortalViewShader::fast);
        }
        renderer->portal_shader_ready = cache.fast_view.id != 0;
        return;
    }
    renderer->portal_shader_ready = renderer->portal_shader.id != 0;
    if (cache.shader_attempted) return;
    cache.shader_attempted = true;
    renderer->portal_shader = load_embedded_fragment_shader(res_portal_view_frag, res_portal_view_frag_len,
        &renderer->portal_shader_ready, res_portal_view_vert, true);
    cache.alternate[0] = load_embedded_fragment_shader(res_radiance_cascade_frag, res_radiance_cascade_frag_len,
        nullptr, nullptr, true);
    cache.alternate[1] = load_embedded_fragment_shader(res_surface_lighting_frag, res_surface_lighting_frag_len,
        nullptr, nullptr, true);
}

void renderer_note_portal_arrival(RenderState* renderer, const Dimension* dim, WorldPos exit_center) {
    renderer->portal_arrival_center=exit_center;
    renderer->portal_arrival_instance=dim->instance_id;
}

static ChunkCoord portal_transport_root_chunk(RenderState* renderer, const Dimension* dim, WorldPos feet) {
    const auto& exit=renderer->portal_arrival_center;
    if (exit.dimension!=feet.dimension || renderer->portal_arrival_instance!=dim->instance_id ||
        chunk_distance(exit.chunk,feet.chunk)>1.75f) {
        renderer->portal_arrival_center={};
        return feet.chunk;
    }
    if (chunk_equal(exit.chunk,feet.chunk)) return feet.chunk;
    // Local geometry uses the player's own scene. The root of the portal graph
    // only selects outgoing apertures. Reuse the preview origin across a chunk
    // boundary only while it selects exactly the same apertures. Incoming rays
    // still use their original destination-centred geometry and radius.
    const int reach=std::max(1,dim->render_radius_chunks)+1;
    for (const auto& portal:dim->portals) {
        if (!portal.enabled || portal.source.center.dimension!=feet.dimension) continue;
        const auto chunk=portal.source.center.chunk;
        if ((chunk_distance(chunk,feet.chunk)<=reach)!=(chunk_distance(chunk,exit.chunk)<=reach))
            return feet.chunk;
    }
    return exit.chunk;
}

static PortalImage portal_screen_bounds(const Portal&, const Dimension&, WorldPos, const PortalPass&);

static void update_portal_rendering(RenderState* renderer, const World* world, const Dimension* dim,
                                    const CameraView& view, const PortalPass& camera) {
    renderer->portal_transport_signature = 0;
    if (dim->portals.empty()) { switch_portal_shaders(renderer,false); return; }
    const bool raster = using_raster_portals(renderer);
    if (raster) {
        // Primary visibility is the only reason to build a fallback ray
        // scene here. Project all aperture corners (including near-plane
        // crossings) before touching streamed geometry or allocating a BVH.
        const WorldPos eye = worldpos_offset(view.anchor, {0,view.eye_height,0}, dim->chunk_size_m);
        const bool in_view = std::any_of(dim->portals.begin(), dim->portals.end(), [&](const Portal& portal) {
            if (!portal.enabled || portal.source.center.dimension != view.anchor.dimension || !portal_valid(portal))
                return false;
            const auto bounds = portal_screen_bounds(portal, *dim, eye, camera);
            return bounds.high.x > bounds.low.x && bounds.high.y > bounds.low.y;
        });
        if (!in_view) { switch_portal_shaders(renderer,false); return; }
    }
    if (!renderer->portal_cache) renderer->portal_cache = new PortalRenderCache{};
    PortalRenderCache& cache = *renderer->portal_cache;
    cache.anchor = {view.anchor.dimension, portal_transport_root_chunk(renderer,dim,view.anchor), {}};
    std::vector<PortalZone> zones{{dim, cache.anchor}};
    cache.entrances.clear();
    // A native preview at the display recursion limit still shades its walls
    // with the same three portal crossings available when standing in that room.
    const int graph_depth = portal_max_crossings * (raster ? 1 : 2);
    // The raster crop always uses the full user-selected distance. Cap only
    // the fallback BVH so a side door to a 64-chunk landscape cannot trigger
    // a million-cell rebuild every time the player streams a distant strip.
    const auto ray_radius = [raster](const Dimension* d) {
        const int radius = std::max(1, d->render_radius_chunks);
        return raster ? std::min(radius, 8) : radius;
    };
    for (size_t i=0; i<zones.size(); ++i) {
        const Dimension* current = zones[i].dim;
        const WorldPos anchor = zones[i].anchor;
        const int depth = zones[i].depth;
        for (const Portal& portal : current->portals) {
            if (!portal.enabled || portal.source.center.dimension != anchor.dimension || !portal_valid(portal) ||
                chunk_distance(portal.source.center.chunk, anchor.chunk) > std::max(1,current->render_radius_chunks)+1) continue;
            const WorldPos exit = {portal.destination.center.dimension,portal.destination.center.chunk,{}};
            const Dimension* dest = exit.dimension == anchor.dimension ? current :
                (world ? world_get_dimension(world, exit.dimension) : nullptr);
            if (!dest) continue;
            // Its destination is unreachable within this path budget, but its
            // aperture must still terminate rays instead of exposing the wall
            // or sky behind the cut.
            if (depth>=graph_depth) {
                zones[i].links.emplace_back(&portal,0);
                continue;
            }
            u32 j = 0;
            while (j < zones.size() && (zones[j].anchor.dimension != exit.dimension ||
                   !chunk_equal(zones[j].anchor.chunk,exit.chunk))) ++j;
            if (j == zones.size()) zones.push_back({dest,exit,depth+1});
            zones[j].destination = true;
            zones[i].links.emplace_back(&portal,j);
            if (i==0) cache.entrances.push_back(&portal);
        }
    }
    if (cache.entrances.empty()) { switch_portal_shaders(renderer,false); return; }
    renderer->debug_portal_zone_count=static_cast<u32>(zones.size());
    renderer_prepare_portal_shaders(renderer);
    switch_portal_shaders(renderer,!raster);
    if (renderer->pathtrace_comparison_enabled && !cache.reference_attempted) {
        cache.reference_attempted=true;
        Shader program=load_embedded_fragment_shader(res_pathtrace_comparison_frag,res_pathtrace_comparison_frag_len,nullptr,nullptr,true);
        if (program.id) {
            cache.alternate[2]=renderer->pathtrace_comparison_shader;
            renderer->pathtrace_comparison_shader=program;
        } else {
            renderer->pathtrace_comparison_enabled=false;
            renderer->pathtrace_comparison_failed=true;
        }
    }
    u64 geometry_signature = radiance_hash_add(1469598103934665603ull,renderer->content_texels.size());
    for (PortalStaticRegion& region : cache.static_regions) region.used=false;
    for (PortalZone& zone : zones) {
        geometry_signature = radiance_hash_world_pos(geometry_signature,zone.anchor);
        geometry_signature = radiance_hash_add(geometry_signature,zone.destination);
        if (!zone.destination) continue;
        auto found=std::find_if(cache.static_regions.begin(),cache.static_regions.end(),[&](const auto& entry) {
            return entry.anchor.dimension==zone.anchor.dimension && chunk_equal(entry.anchor.chunk,zone.anchor.chunk);
        });
        if (found==cache.static_regions.end()) {
            cache.static_regions.push_back({zone.anchor});
            found=cache.static_regions.end()-1;
        }
        zone.static_region=static_cast<u32>(found-cache.static_regions.begin());
        found->used=true;
        u64 identity=zone.dim->instance_id;
        identity=radiance_hash_add(identity,renderer->content_texels.size());
        // BVH triangles store base-material UVs. Brush strokes are applied by
        // the destination's paint pass and invalidate its retained image.
        identity=radiance_hash_float(identity,zone.dim->pixels_per_meter);
        const int radius = ray_radius(zone.dim);
        identity=radiance_hash_add(identity,radius);
        identity=radiance_hash_add(identity,zone.dim->quality_render_radius_chunks);
        // Live portal rays still intersect props. Their motion, like player
        // motion, must not flush the diffuse field of every connected room.
        // Registering a moving prop in a new chunk bumps the topology
        // revision. Include it for the ray geometry, but use the actual
        // static materials and transforms for a mutable room's light field.
        const u64 revision=portal_region_revision(*zone.dim,*found,identity,static_cast<float>(radius));
        u64 diffuse=identity;
        identity=radiance_hash_add(identity,revision);
        if (!zone.dim->portal_meshes_immutable) {
            identity=radiance_hash_add(identity,calculate_pathtrace_static_scene_signature(zone.dim,zone.anchor,&diffuse,radius));
        } else {
            // Rebuild the exact ray scene on all edits. Changes confined to
            // distant LODs can use the same incremental irradiance refresh
            // as remote moving lights. Near-field edits remain immediate.
            diffuse=radiance_hash_add(diffuse,found->near_revision);
            zone.emitter_pose=revision;
        }
        zone.scene_key=radiance_hash_world_pos(diffuse,zone.anchor);
        geometry_signature=radiance_hash_add(geometry_signature,radiance_hash_world_pos(identity,zone.anchor));
        if (found->signature!=identity) {
            std::vector<GpuPathtraceTriangle> triangles;
            std::vector<GpuRadianceBvhNode> nodes;
            build_pathtrace_static_scene(renderer,zone.dim,zone.anchor,&triangles,&nodes,nullptr,radius);
            found->geometry.clear();
            append_portal_records(found->geometry,triangles);
            found->nodes_offset=append_portal_records(found->geometry,nodes);
            found->node_count=static_cast<u32>(nodes.size());
            if (zone.dim->portal_meshes_immutable) {
                float weight;u32 emitters;
                build_radiance_emitters_in_radius(renderer,zone.dim,zone.anchor,
                    static_cast<float>(radius),max_radiance_emitter_triangles,&found->lamps,&weight,&emitters);
            }
            found->signature=identity;
            found->gpu_offset=invalid_id;
        }
    }
    // Zone indices change when the camera crosses an aperture. Keep SSBO
    // ranges in region insertion order so changing the root only repacks the
    // small descriptor buffer. Rewrite ranges that moved, changed, or lost
    // their backing storage when the buffer grew.
    size_t total_words=0;
    for (const auto& region : cache.static_regions)
        if (region.used) total_words+=region.geometry.size();
    const size_t bytes=total_words*sizeof(Vector4);
    const bool reallocated=!cache.geometry_buffer || bytes>cache.geometry_capacity;
    if (!update_edge_filter_buffer(&cache.geometry_buffer,&cache.geometry_capacity,nullptr,bytes,RL_STATIC_DRAW)) return;
    if (reallocated && cache.geometry_view) {
        glDeleteTextures(1, &cache.geometry_view);
        cache.geometry_view = 0;
    }
    if (raster && !cache.geometry_view && cache.max_geometry_words > 0) {
        // A third storage block made every subsequent draw serialize on
        // Mesa. Present this immutable stream through a texture view of
        // the same allocation; no duplicate upload or synchronization.
        if (cache.geometry_capacity / sizeof(Vector4) <= static_cast<size_t>(cache.max_geometry_words)) {
            glGenTextures(1, &cache.geometry_view);
            glBindTexture(GL_TEXTURE_BUFFER, cache.geometry_view);
            glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32UI, cache.geometry_buffer);
            glBindTexture(GL_TEXTURE_BUFFER, 0);
        } else {
            // Some drivers expose a smaller texture-buffer limit than the
            // SSBO limit. Preserve visibility across the entire ray scene.
            const Shader shader = load_embedded_fragment_shader(res_portal_view_frag, res_portal_view_frag_len,
                nullptr, res_portal_view_vert, true, PortalViewShader::fast_ssbo);
            if (!shader.id) return;
            UnloadShader(cache.fast_view);
            cache.fast_view = shader;
            cache.max_geometry_words = 0;
        }
    }
    u32 cursor=0;
    for (auto& region : cache.static_regions) {
        if (!region.used) continue;
        const auto words=static_cast<u32>(region.geometry.size());
        if (words && (reallocated || region.gpu_offset!=cursor)) {
            rlUpdateShaderBuffer(cache.geometry_buffer,region.geometry.data(),
                                 words*sizeof(Vector4),cursor*sizeof(Vector4));
        }
        region.gpu_offset=cursor;
        cursor+=words;
    }
    // Per-zone descriptors: link and geometry spans, environment, moving lights,
    // player bodies and billboard surfaces. Offsets are SSBO vec4 indices.
    constexpr int descriptor_words = 5;
    std::vector<Vector4> state(zones.size()*descriptor_words);
    for (size_t i=0; i<zones.size(); ++i) {
        PortalZone& zone = zones[i];
        const Dimension* scene = zone.dim;
        const u32 links = static_cast<u32>(state.size());
        zone.links_key=radiance_hash_add(1469598103934665603ull,zone.links.size());
        for (auto [link,dest] : zone.links) {
            zone.links_key=radiance_hash_add(zone.links_key,static_cast<u32>(link->shape));
            zone.links_key=radiance_hash_add(zone.links_key,link->periodic);
            zone.links_key=portal_frame_key(portal_frame_key(zone.links_key,link->source),link->destination);
            state.push_back(portal_word(world_delta_meters(link->source.center,zone.anchor,scene->chunk_size_m),
                            link->shape == PortalShape::sphere ? 1.0f : 0.0f));
            state.push_back(portal_word(world_delta_meters(link->destination.center,zones[dest].anchor,zones[dest].dim->chunk_size_m),
                            static_cast<float>(dest)));
            append_portal_basis(state,MatrixInvert(link->source.basis));
            // The basis uses xyz only. Mark periodic boundaries separately
            // from ordinary flat cuts without changing the link stride.
            state[state.size()-3].w=link->periodic?1.f:0.f;
            append_portal_basis(state,portal_linear_transform(*link));
            append_portal_basis(state,link->source.basis);
        }
        std::vector<GpuRadianceEmitter> lamps{};
        float total; u32 lamp_meshes;
        const bool cached_lamps=zone.destination && scene->portal_meshes_immutable;
        if (zone.destination && !cached_lamps) build_radiance_emitters_in_radius(renderer,scene,zone.anchor,
            static_cast<float>(ray_radius(scene)),max_radiance_emitter_triangles,&lamps,&total,&lamp_meshes);
        const auto& emitters=cached_lamps?cache.static_regions[zone.static_region].lamps:lamps;
        const u32 lights = append_portal_records(state,emitters);
        const u32 bodies = static_cast<u32>(state.size());
        if (zone.destination) for (u32 p=0; p<scene->players.count; ++p) {
            const PlayerEntity& player = scene->players.data[p];
            const WorldPos feet = player_feet_pos(scene,&player);
            if (!player.connected || feet.dimension != zone.anchor.dimension) continue;
            state.push_back(portal_word(world_delta_meters(feet,zone.anchor,scene->chunk_size_m),player.body_radius));
            state.push_back(portal_word(linear_color(player.color),player.current_height));
        }
        const u32 sprites = static_cast<u32>(state.size());
        if (zone.destination) for (u32 s=0; s<scene->sprites.count; ++s) {
            const SpriteInstance& sprite = scene->sprites.data[s];
            if (!sprite.visible || chunk_distance(sprite.origin.chunk,zone.anchor.chunk)>scene->render_radius_chunks) continue;
            const Texture2D tex = render_texture(renderer,sprite.texture_id);
            const float half_pixel = 0.5f/std::max(1.0f,scene->pixels_per_meter);
            state.push_back(portal_word(world_delta_meters(sprite.origin,zone.anchor,scene->chunk_size_m),static_cast<float>(sprite.billboard)));
            state.push_back(portal_word(safe_norm({sprite.se3.m0,sprite.se3.m1,sprite.se3.m2},{1,0,0}),
                            sprite.metres.x>0 ? sprite.metres.x*.5f : tex.width*sprite.size.x*half_pixel));
            state.push_back(portal_word(safe_norm({sprite.se3.m4,sprite.se3.m5,sprite.se3.m6},{0,1,0}),
                            sprite.metres.y>0 ? sprite.metres.y*.5f : tex.height*sprite.size.y*half_pixel));
            state.push_back(portal_word(linear_color(sprite.color),static_cast<float>(sprite.texture_id)));
        }
        const auto* region=id_valid(zone.static_region)?&cache.static_regions[zone.static_region]:nullptr;
        const u32 triangles=region?region->gpu_offset:0;
        const u32 nodes=region?triangles+region->nodes_offset:0;
        const u32 points=static_cast<u32>(state.size());
        state.push_back({});
        if (zone.destination) for (const PunctualLight& light : scene->punctual_lights) {
            if (light.range<=0 || light.position.dimension!=zone.anchor.dimension) continue;
            state.push_back(portal_word(world_delta_meters(light.position,zone.anchor,scene->chunk_size_m),light.range));
            state.push_back(portal_word(light.direction,light.cone_cos));
            state.push_back(portal_word(light.intensity));
        }
        const u32 fog=static_cast<u32>(state.size());
        state[points]=portal_indices((fog-points-1)/3,0,0,fog);
        state.push_back({scene->fog_color.r/255.f,scene->fog_color.g/255.f,scene->fog_color.b/255.f,scene->fog_end_m});
        state.push_back({scene->diffuse_fill,0,0,0});
        // Hash physical inputs only. Buffer offsets, packed zone indices and
        // live player bodies do not describe static diffuse illumination.
        auto& key=zone.scene_key;
        // Moving finite emitters change the incident field, not the static
        // material of every room reachable through a chain of openings.
        // Geometry and scale are already in the mesh signature. World-space
        // triangle areas vary by a few ulps even for a pure translation.
        key=radiance_hash_add(key,emitters.size());
        for (const auto& lamp : emitters) key=portal_hash_word(key,lamp.emission);
        for (u32 j=lights;j<bodies;++j) zone.emitter_pose=portal_hash_word(zone.emitter_pose,state[j]);
        for (u32 j=sprites;j<points;++j) key=portal_hash_word(key,state[j]);
        for (u32 j=points+1;j<=fog;++j) key=portal_hash_word(key,state[j]);
        key=radiance_hash_add(key,scene->sky_texture_id);
        key=radiance_hash_add(key,ColorToInt(scene->sky_top));
        key=radiance_hash_add(key,ColorToInt(scene->sky_bottom));
        key=radiance_hash_float(key,scene->ambient);
        key=radiance_hash_float(key,scene->diffuse_fill);
        const size_t row = i*descriptor_words;
        state[row] = portal_indices(links,static_cast<u32>(zone.links.size()),triangles,nodes);
        state[row+1] = portal_word(linear_color(scene->sky_top)*0.55f,std::bit_cast<float>(region?region->node_count:0u));
        state[row+2] = portal_word(linear_color(scene->sky_bottom)*0.55f,scene->ambient);
        state[row+3] = portal_indices(lights,static_cast<u32>(emitters.size()),bodies,(sprites-bodies)/2);
        state[row+4] = portal_indices(sprites,(points-sprites)/4,scene->sky_texture_id,points);
    }
    // A point light has zero area. Radiance samples through the opening can
    // see walls lit by it, but direct transport needs its virtual position.
    // Retain the actual cuts for shadow tests rather than injecting an
    // unrestricted duplicate light into the receiver's world.
    for (size_t source=0;!raster && source<zones.size();++source) {
        const u32 begin=static_cast<u32>(state.size());
        std::array<u32,portal_max_crossings> path{};
        std::array<const Portal*,portal_max_crossings> route{};
        std::array<Matrix,portal_max_crossings> reverse{};
        auto visit=[&](auto&& self,u32 zone,int depth) -> void {
            if (depth>=portal_max_crossings || zones[zone].depth>=graph_depth) return;
            const u32 links=std::bit_cast<u32>(state[zone*5].x);
            for (u32 i=0;i<zones[zone].links.size();++i) {
                auto [portal,dest]=zones[zone].links[i];
                if (depth>0) {
                    const Portal& last=*route[depth-1];
                    if (last.shape==portal->shape &&
                        last.source.center.dimension==portal->destination.center.dimension &&
                        Vector3LengthSqr(world_delta_meters(last.destination.center,portal->source.center,zones[zone].dim->chunk_size_m))<1e-10f &&
                        Vector3LengthSqr(world_delta_meters(last.source.center,portal->destination.center,zones[dest].dim->chunk_size_m))<1e-10f &&
                        std::memcmp(&last.destination.basis,&portal->source.basis,sizeof(Matrix))==0 &&
                        std::memcmp(&last.source.basis,&portal->destination.basis,sizeof(Matrix))==0) continue;
                }
                path[depth]=links+11*i;
                route[depth]=portal;
                reverse[depth]=MatrixInvert(portal_linear_transform(*portal));
                const u32 points=std::bit_cast<u32>(state[dest*5+4].w);
                const u32 count=std::bit_cast<u32>(state[points].x);
                for(u32 p=0;p<count;++p) {
                    const u32 light=points+1+3*p;
                    const auto& value=state[light];
                    Vector3 position={value.x,value.y,value.z};
                    const Matrix& frame=portal->destination.basis;
                    const float radius=Vector3Length({frame.m0,frame.m1,frame.m2})+Vector3Length({frame.m4,frame.m5,frame.m6})+
                        (portal->shape==PortalShape::sphere ? Vector3Length({frame.m8,frame.m9,frame.m10}) : 0.0f);
                    const Vector4 end=state[path[depth]+1];
                    if(Vector3Distance(position,{end.x,end.y,end.z})>value.w+radius) continue;
                    float reach=value.w;
                    for(int k=depth;k>=0;--k) {
                        const u32 link=path[k];
                        const Vector4 start=state[link],end=state[link+1];
                        const Matrix& m=reverse[k];
                        position=Vector3{start.x,start.y,start.z}+Vector3Transform(position-Vector3{end.x,end.y,end.z},m);
                        const Vector3 x={m.m0,m.m1,m.m2},y={m.m4,m.m5,m.m6},z={m.m8,m.m9,m.m10};
                        const float xy=std::abs(Vector3DotProduct(x,y)),xz=std::abs(Vector3DotProduct(x,z)),yz=std::abs(Vector3DotProduct(y,z));
                        reach*=std::sqrt(std::max({Vector3LengthSqr(x)+xy+xz,Vector3LengthSqr(y)+xy+yz,Vector3LengthSqr(z)+xz+yz}));
                    }
                    state.push_back(portal_indices(path[0],path[1],path[2],depth+1));
                    state.push_back(portal_word(position,std::bit_cast<float>(light)));
                    state.push_back({reach*reach,0,0,0});
                }
                self(self,dest,depth+1);
            }
        };
        visit(visit,static_cast<u32>(source),0);
        const u32 points=std::bit_cast<u32>(state[source*5+4].w);
        state[points].y=std::bit_cast<float>(begin);
        state[points].z=std::bit_cast<float>((static_cast<u32>(state.size())-begin)/3);
    }
    std::erase_if(cache.static_regions,[](const PortalStaticRegion& entry){return !entry.used;});
    u64 signature = geometry_signature;
    for (const Vector4 word : state) signature=portal_hash_word(signature,word);
    // Fold reachable rooms in aperture order, up to the shader's travel
    // budget. Changing the starting camera or moving a body between SSBO
    // spans can repack the entire graph without changing any of these paths.
    std::vector<u64> previous(zones.size()), previous_motion(zones.size());
    for (size_t i=0;i<zones.size();++i) previous[i]=zones[i].links_key;
    for (int hop=0;hop<portal_max_crossings;++hop) {
        for (auto& zone : zones) {
            u64 key=zone.links_key;
            zone.incoming_motion=0;
            for (const auto& link : zone.links) {
                const auto dest=link.second;
                if (zones[dest].emitter_pose || previous_motion[dest])
                    zone.incoming_motion=radiance_hash_add(radiance_hash_add(zone.incoming_motion,
                        zones[dest].emitter_pose),previous_motion[dest]);
                key=radiance_hash_add(key,zones[dest].scene_key);
                key=radiance_hash_add(key,previous[dest]);
            }
            zone.lighting_key=key;
        }
        for (size_t i=0;i<zones.size();++i) {
            previous[i]=zones[i].lighting_key;
            previous_motion[i]=zones[i].incoming_motion;
        }
    }
    // Jittered history already samples new light each frame. In this mode
    // invalidate the history immediately as the incident field moves.
    if (renderer->lighting.jitter)
        for (auto& zone : zones) zone.lighting_key=radiance_hash_add(zone.lighting_key,zone.incoming_motion);
    const u64 diffuse_signature=zones.front().lighting_key;
    if (signature!=cache.state_signature || !cache.state_buffer) {
        if (!update_edge_filter_buffer(&cache.state_buffer,&cache.state_capacity,state.data(),state.size()*sizeof(Vector4),RL_DYNAMIC_DRAW)) return;
        cache.state_signature=signature;
    }
    cache.zones=std::move(zones);
    cache.active_zone=0;
    rlBindShaderBuffer(cache.geometry_buffer,7);
    rlBindShaderBuffer(cache.state_buffer,8);
    if (renderer->lighting.enabled && !renderer->fast_lighting && !renderer->pathtrace_comparison_enabled &&
        !update_portal_light_field(renderer,cache,diffuse_signature)) return;
    renderer->portal_transport_signature = diffuse_signature;
}

static void set_portal_uniforms(RenderState* renderer, Shader shader, const Dimension* dim, WorldPos anchor) {
    const int enabled = renderer->portal_transport_signature != 0;
    SetShaderValue(shader,cached_shader_location(renderer,shader,"PORTALS_ACTIVE"),&enabled,SHADER_UNIFORM_INT);
    if (!enabled) return;
    const int zones=static_cast<int>(renderer->portal_cache->zones.size());
    SetShaderValue(shader,cached_shader_location(renderer,shader,"PORTAL_ZONE_COUNT"),&zones,SHADER_UNIFORM_INT);
    const int zone=renderer->portal_cache->active_zone;
    const int hops=portal_max_crossings-(renderer->portal_pass?renderer->portal_pass->depth:0);
    SetShaderValue(shader,cached_shader_location(renderer,shader,"cameraHops"),&hops,SHADER_UNIFORM_INT);
    SetShaderValue(shader,cached_shader_location(renderer,shader,"PORTAL_ROOT_ZONE"),&zone,SHADER_UNIFORM_INT);
    const Vector3 offset = world_delta_meters(anchor,renderer->portal_cache->zones[zone].anchor,dim->chunk_size_m);
    SetShaderValue(shader,cached_shader_location(renderer,shader,"PORTAL_ORIGIN_OFFSET"),&offset,SHADER_UNIFORM_VEC3);
}

// Project the actual affine camera basis. This also supports a cropped,
// off-axis child view and portals with a nonuniform scale or a rolled frame.
static Matrix portal_ray_basis(Vector3 right,Vector3 up,Vector3 forward) {
    Matrix m=MatrixIdentity();
    m.m0=right.x; m.m1=right.y; m.m2=right.z;
    m.m4=up.x; m.m5=up.y; m.m6=up.z;
    m.m8=forward.x; m.m9=forward.y; m.m10=forward.z;
    return m;
}

static PortalImage portal_screen_bounds(const Portal& portal,const Dimension& dim,WorldPos eye, const PortalPass& pass) {
    const Vector3 center=world_delta_meters(portal.source.center,eye,dim.chunk_size_m);
    const Matrix inverse=MatrixInvert(portal_ray_basis(pass.right,pass.up,pass.forward));
    const bool sphere=portal.shape==PortalShape::sphere;
    float radius=1.f;
    PortalImage image{};
    if (portal.periodic) {
        // At the boundary a projected quad is edge-on to the eye and has
        // no finite screen bounds. The aperture test clips inward rays.
        const auto local=Vector3Transform(center,MatrixInvert(portal.source.basis));
        if (std::abs(local.z)<.0001f && std::abs(local.x)<=1.00001f && std::abs(local.y)<=1.00001f) {
            image.low={-1,-1};
            image.high={1,1};
            return image;
        }
    }
    if (sphere) {
        const Vector3 local=Vector3Transform(center,MatrixInvert(portal.source.basis));
        if (Vector3LengthSqr(local)<=1) return {};
        if (portal.distance_animated) {
            const float distance=Vector3Length(local);
            image.iris={portal_iris_openness(portal,distance),portal_iris_light(portal,distance)};
            // Include the animated black shell as well as the live interior.
            radius=std::min(1.f,lerp_float(.1f,1.f,image.iris.x)+.12f);
        }
    }
    Vector2 low={1,1},high={-1,-1};
    std::array<Vector3,8> corners{};
    const int count=sphere?8:4;
    const float near_z=0.00001f;
    auto expand=[&](Vector3 p) {
        low.x=std::min(low.x,p.x/p.z); low.y=std::min(low.y,p.y/p.z);
        high.x=std::max(high.x,p.x/p.z); high.y=std::max(high.y,p.y/p.z);
    };
    for (int j=0;j<count;++j) {
        const Vector3 local={j&1?1.f:-1.f,j&2?1.f:-1.f,sphere?(j&4?1.f:-1.f):0.f};
        corners[j]=Vector3Transform(center+Vector3Transform(local*radius,portal.source.basis),inverse);
        if (corners[j].z>=near_z) expand(corners[j]);
    }
    for(int i=0;i<count;++i) for(int bit=1;bit<count;bit*=2) {
        if (i&bit) continue;
        const Vector3 a=corners[i],b=corners[i|bit];
        if ((a.z>=near_z)!=(b.z>=near_z)) {
            Vector3 hit=Vector3Lerp(a,b,(near_z-a.z)/(b.z-a.z));
            hit.z=near_z;
            expand(hit);
        }
    }
    image.low={std::max(-1.f,low.x),std::max(-1.f,low.y)};
    image.high={std::min(1.f,high.x),std::min(1.f,high.y)};
    return image;
}

static bool same_portal_eye(const WorldPos& a,const WorldPos& b) {
    return a.dimension==b.dimension && chunk_equal(a.chunk,b.chunk) &&
        Vector3LengthSqr(a.local-b.local)<1e-12f;
}

static void begin_portal_snapshots(RenderState* renderer,const Dimension& dim,WorldPos eye,Vector3 forward,bool crossed) {
    auto& cache=*renderer->portal_cache;
    ++cache.frame;
    // The main doorway remains available while turning and on the first
    // arrival frame. Defer newly exposed secondary rooms until the next
    // stable frame rather than building an unrelated world at the crossing.
    const bool same_room=cache.frame>1 && eye.dimension==cache.last_eye.dimension;
    const bool relocated=same_room && Vector3LengthSqr(world_delta_meters(eye,cache.last_eye,dim.chunk_size_m))>16.f;
    const bool fast_turn=same_room && Vector3DotProduct(forward,cache.last_forward)<.9962f; // 5 degrees/frame
    cache.defer_new_side_views=crossed || relocated || fast_turn;
    const bool stationary=cache.frame>1 && same_portal_eye(eye,cache.last_eye);
    cache.eye_still=stationary?std::min(cache.eye_still+1,3):0;
    cache.view_still=stationary && Vector3LengthSqr(forward-cache.last_forward)<1e-12f?
        std::min(cache.view_still+1,3):0;
    cache.last_eye=eye;
    cache.last_forward=forward;
    u64 key=radiance_hash_add(cache.state_signature,dim.instance_id);
    key=radiance_hash_add(key,std::bit_cast<u32>(renderer->fov));
    const auto& light=renderer->lighting;
    const int settings[]={renderer->pathtrace_comparison_enabled,renderer->draw_physics_debug,renderer->fast_lighting,
        renderer->depth_test_edges,renderer->shader_depth_edges,renderer->gpu_depth_edges,
        renderer->native_w,renderer->native_h,light.enabled,light.probe_extra_levels,light.cascade_iterations,
        light.indirect_samples,light.shadow_samples,light.temporal_frames,light.lighting_radius_chunks,
        light.jitter,light.corner_merge};
    for (int v:settings) key=radiance_hash_add(key,static_cast<u32>(v));
    key=radiance_hash_add(key,std::bit_cast<u32>(renderer->edge_depth_bias));
    for (const auto& zone:cache.zones) {
        key=radiance_hash_add(key,zone.dim->paint_revision);
        for (const auto& [gate,destination] : zone.links) {
            if (!gate->distance_animated) continue;
            key=radiance_hash_float(key,gate->iris_min);
            key=radiance_hash_float(key,gate->iris_max);
        }
        key=radiance_hash_add(key,std::bit_cast<u32>(zone.dim->pixels_per_meter));
        if (!zone.dim->water.vertices.empty()) key=radiance_hash_add(key,std::bit_cast<u32>(zone.dim->water.time));
        for (u32 i=0;i<zone.dim->players.count;++i) {
            const auto& player=zone.dim->players.data[i];
            if (!player.connected || !player.aim_ray_active) continue;
            key=radiance_hash_world_pos(key,player.aim_ray_start);
            key=radiance_hash_world_pos(key,player.aim_ray_end);
        }
    }
    // Physics debug displays constraints that can move independently of the
    // materials, meshes and live actors represented in the portal graph.
    if (renderer->draw_physics_debug) key=radiance_hash_add(key,cache.frame);
    cache.snapshot_content=key;
}

static void reuse_portal_snapshot(PortalRenderCache& cache,PortalImage& image,const PortalPass& pass,WorldPos eye) {
    const auto it=std::find_if(cache.snapshots.begin(),cache.snapshots.end(),
        [&](const auto& item){ return item.color.id && item.key==image.key; });
    if (it==cache.snapshots.end() || it->content!=cache.snapshot_content || !same_portal_eye(it->eye,eye)) return;
    // Without translation the eye samples the same rays. A screen-space
    // homography is exact even under a scaled/rotated portal transform.
    const Matrix projection=MatrixMultiply(portal_ray_basis(pass.right,pass.up,pass.forward),it->ray_to_crop);
    for (int i=0;i<4;++i) {
        const Vector3 at=Vector3Transform({i&1?image.high.x:image.low.x,i&2?image.high.y:image.low.y,1.f},projection);
        if (at.z<=0 || std::abs(at.x)>at.z*1.00001f || std::abs(at.y)>at.z*1.00001f) return;
    }
    image.texture=it->color.id;
    image.retained=true;
    image.source_to_crop=projection;
    image.rendered=it->rendered;
    it->used=cache.frame;
}

static constexpr int max_portal_snapshot_pixels=128*1024;
static void save_portal_snapshot(PortalRenderCache& cache,const PortalImage& image,const PortalPass& pass,
                                 WorldPos eye,const RenderTexture2D& target) {
    const int w=target.texture.width,h=target.texture.height;
    if (!cache.eye_still || w*h>max_portal_snapshot_pixels) return;
    auto slot=std::find_if(cache.snapshots.begin(),cache.snapshots.end(),[&](const auto& s){return s.key==image.key;});
    if (slot==cache.snapshots.end()) slot=std::min_element(cache.snapshots.begin(),cache.snapshots.end(),
        [](const auto& a,const auto& b){return a.used<b.used;});
    // The current pass may still need another mouth's texture at composition.
    if (slot->used==cache.frame && slot->key!=image.key) return;
    if (slot->color.width!=w || slot->color.height!=h) {
        if (slot->color.id) UnloadTexture(slot->color);
        slot->color={rlLoadTexture(nullptr,w,h,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,1),w,h,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        if (!slot->color.id) { *slot={}; return; }
        SetTextureFilter(slot->color,TEXTURE_FILTER_BILINEAR);
        SetTextureWrap(slot->color,TEXTURE_WRAP_CLAMP);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER,target.id);
    glActiveTexture(GL_TEXTURE13);
    glBindTexture(GL_TEXTURE_2D,slot->color.id);
    glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,w,h);
    glBindTexture(GL_TEXTURE_2D,0);
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,0);
    const Vector2 mid={(image.high.x+image.low.x)*.5f,(image.high.y+image.low.y)*.5f};
    const Vector2 half={(image.high.x-image.low.x)*.5f,(image.high.y-image.low.y)*.5f};
    slot->ray_to_crop=MatrixInvert(portal_ray_basis(pass.right*half.x,pass.up*half.y,
                                                    pass.forward+pass.right*mid.x+pass.up*mid.y));
    slot->eye=eye; slot->key=image.key; slot->content=cache.snapshot_content;
    slot->rendered=slot->used=cache.frame;
}

static void set_exit_clip(RenderState* renderer,Shader shader,const PortalPass* pass) {
    if (!shader.id) return;
    const bool active=pass && pass->clip_eye.w!=0;
    if (!active && !renderer->exit_clip_enabled.erase(shader.id)) return;
    if (active) renderer->exit_clip_enabled.insert(shader.id);
    const int loc=cached_shader_location(renderer,shader,"exitEye");
    if (loc<0) return;
    const Vector4 eye=pass?pass->clip_eye:Vector4{};
    SetShaderValue(shader,loc,&eye,SHADER_UNIFORM_VEC4);
    if (eye.w==0) return;
    const Vector4 viewport={1.f/renderer->native_w,1.f/renderer->native_h,
        static_cast<float>(rlGetCullDistanceNear()),static_cast<float>(rlGetCullDistanceFar())};
    SetShaderValue(shader,cached_shader_location(renderer,shader,"exitForward"),&pass->clip_forward,SHADER_UNIFORM_VEC3);
    SetShaderValue(shader,cached_shader_location(renderer,shader,"exitRight"),&pass->clip_right,SHADER_UNIFORM_VEC3);
    SetShaderValue(shader,cached_shader_location(renderer,shader,"exitUp"),&pass->clip_up,SHADER_UNIFORM_VEC3);
    SetShaderValue(shader,cached_shader_location(renderer,shader,"exitViewport"),&viewport,SHADER_UNIFORM_VEC4);
}

static void draw_portal_views(RenderState* renderer,const Dimension* dim,const CameraView& view,const Camera3D& camera) {
    const PortalPass* pass=renderer->portal_pass;
    if (!pass || pass->reflection || !renderer->portal_transport_signature || !renderer->portal_shader_ready) return;
    const PortalRenderCache& cache=*renderer->portal_cache;
    const auto& zone=cache.zones[pass->zone];
    const Vector3 eye=world_delta_meters(view.anchor,zone.anchor,dim->chunk_size_m)+camera.position;
    const Vector2 screen={static_cast<float>(renderer->native_w),static_cast<float>(renderer->native_h)};
    const Vector2 clip={static_cast<float>(rlGetCullDistanceNear()),static_cast<float>(rlGetCullDistanceFar())};
    Shader shader{};
    auto uniform=[&](const char* name,const void* value,int type) {
        SetShaderValue(shader,cached_shader_location(renderer,shader,name),value,type);
    };
    rlDrawRenderBatchActive();
    auto select_shader = [&](Shader program) {
        if (shader.id==program.id) return;
        if (shader.id) EndShaderMode();
        shader=program;
        BeginShaderMode(shader);
        if (shader.id != cache.composite.id) {
            bind_portal_textures(renderer);
            if (shader.id == cache.fast_view.id && cache.geometry_view) {
                glActiveTexture(GL_TEXTURE5);
                glBindTexture(GL_TEXTURE_BUFFER,cache.geometry_view);
                glActiveTexture(GL_TEXTURE0);
            }
        }
        set_exit_clip(renderer,shader,pass);
        const int zones=static_cast<int>(cache.zones.size());
        uniform("PORTAL_ZONE_COUNT",&zones,SHADER_UNIFORM_INT);
        uniform("PORTAL_ROOT_ZONE",&pass->zone,SHADER_UNIFORM_INT);
        const int hops=portal_max_crossings-pass->depth;
        uniform("cameraHops",&hops,SHADER_UNIFORM_INT);
        uniform("EYE",&eye,SHADER_UNIFORM_VEC3); uniform("FORWARD",&pass->forward,SHADER_UNIFORM_VEC3);
        uniform("RIGHT_SPAN",&pass->right,SHADER_UNIFORM_VEC3); uniform("UP_SPAN",&pass->up,SHADER_UNIFORM_VEC3);
        const float phase=static_cast<float>(std::fmod(GetTime(),1024.0));
        uniform("RIM_TIME",&phase,SHADER_UNIFORM_FLOAT);
        const int unlit_camera=!renderer->lighting.enabled;
        uniform("unlitCamera",&unlit_camera,SHADER_UNIFORM_INT);
        uniform("CLIP",&clip,SHADER_UNIFORM_VEC2); uniform("RESOLUTION",&screen,SHADER_UNIFORM_VEC2);
    };
    for (size_t i=0;i<pass->images.size();++i) {
        const PortalImage& image=pass->images[i];
        if (image.low.x>=image.high.x || image.low.y>=image.high.y) continue;
        const int index=static_cast<int>(i), native=image.retained?2:static_cast<int>(image.texture!=0);
        const int depth_only=renderer->pathtrace_comparison_enabled && !native;
        const Shader fallback = using_raster_portals(renderer) ? cache.fast_view : renderer->portal_shader;
        select_shader((native || depth_only || image.iris.y==0.f) && cache.composite.id ?
            cache.composite : fallback);
        uniform("DEPTH_ONLY",&depth_only,SHADER_UNIFORM_INT);
        uniform("LINK_INDEX",&index,SHADER_UNIFORM_INT);
        uniform("iris",&image.iris,SHADER_UNIFORM_VEC2);
        uniform("hasImage",&native,SHADER_UNIFORM_INT);
        if (native) {
            if (image.retained) {
                SetShaderValueMatrix(shader,cached_shader_location(renderer,shader,"sourceToCrop"),image.source_to_crop);
                ++renderer->debug_portal_cached_views;
            }
            const Vector4 rect={image.low.x,image.low.y,image.high.x,image.high.y};
            uniform("imageRect",&rect,SHADER_UNIFORM_VEC4);
            glActiveTexture(GL_TEXTURE13); glBindTexture(GL_TEXTURE_2D,image.texture); glActiveTexture(GL_TEXTURE0);
        }
        if (depth_only) glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_FALSE);
        portal_screen_quad(image.low,image.high);
        if (depth_only) glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    }
    glActiveTexture(GL_TEXTURE13); glBindTexture(GL_TEXTURE_2D,0); glActiveTexture(GL_TEXTURE0);
    if (shader.id) EndShaderMode();
}
