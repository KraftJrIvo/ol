// Portal rays use the same textured triangle representation and BVH builder
// as the independent reference renderer. Keep coordinates local to each exit
// chunk, including portals which connect dimensions with different chunk sizes.
struct PortalStaticRegion {
    WorldPos anchor{};
    u64 signature=0;
    std::vector<Vector4> geometry{};
    std::vector<GpuRadianceEmitter> lamps{};
    u32 nodes_offset=0, node_count=0;
    bool used=false;
};

struct PortalRenderCache {
    WorldPos anchor{};
    u32 geometry_buffer = 0, geometry_capacity = 0;
    u32 state_buffer = 0, state_capacity = 0;
    u64 geometry_signature = 0;
    std::vector<std::array<u32, 3>> geometry_ranges{};
    std::vector<const Portal*> entrances{};
    bool shader_attempted = false;
    bool reference_attempted = false;
    bool variants_active = false;
    std::array<Shader,3> alternate{};
    u64 lighting_signature=0, state_signature=0;
    RenderTexture2D lighting_field{};
    std::vector<PortalStaticRegion> static_regions{};
};

static void shutdown_portal_rendering(RenderState* renderer) {
    if (!renderer) return;
    if (PortalRenderCache* cache = renderer->portal_cache) {
        for (Shader shader : cache->alternate) if (shader.id) UnloadShader(shader);
        if (cache->geometry_buffer) rlUnloadShaderBuffer(cache->geometry_buffer);
        if (cache->state_buffer) rlUnloadShaderBuffer(cache->state_buffer);
        if (cache->lighting_field.id) unload_color_render_texture(&cache->lighting_field);
        delete cache;
        renderer->portal_cache = nullptr;
    }
    if (renderer->portal_shader_ready) UnloadShader(renderer->portal_shader);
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
    if (cache.lighting_signature!=signature) {
        const int count=static_cast<int>(cache.entrances.size());
        const int columns=static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
        const int width=48*columns,height=48*((count+columns-1)/columns);
        if (cache.lighting_field.texture.width!=width || cache.lighting_field.texture.height!=height) {
            if (cache.lighting_field.id) unload_color_render_texture(&cache.lighting_field);
            cache.lighting_field=load_color_render_texture(width,height,PIXELFORMAT_UNCOMPRESSED_R16G16B16A16);
            if (!cache.lighting_field.id) return false;
            SetTextureFilter(cache.lighting_field.texture,TEXTURE_FILTER_BILINEAR);
        }
        const Shader shader=renderer->portal_shader;
        BeginTextureMode(cache.lighting_field);
        BeginShaderMode(shader);
        bind_portal_textures(renderer);
        const int yes=1,no=0;
        const int loc=cached_shader_location(renderer,shader,"BAKE_LIGHT");
        SetShaderValue(shader,loc,&yes,SHADER_UNIFORM_INT);
        SetShaderValue(shader,cached_shader_location(renderer,shader,"BAKE_COLUMNS"),&columns,SHADER_UNIFORM_INT);
        portal_screen_quad({-1,-1},{1,1});
        SetShaderValue(shader,loc,&no,SHADER_UNIFORM_INT);
        EndShaderMode();
        EndTextureMode();
        cache.lighting_signature=signature;
    }
    glActiveTexture(GL_TEXTURE12);
    glBindTexture(GL_TEXTURE_2D,cache.lighting_field.texture.id);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

struct PortalZone {
    const Dimension* dim = nullptr;
    WorldPos anchor{};
    int depth = 0;
    bool destination = false;
    std::vector<std::pair<const Portal*,u32>> links{};
    u32 static_region=invalid_id;
};

static void update_portal_rendering(RenderState* renderer, const World* world, const Dimension* dim, const CameraView& view) {
    renderer->portal_transport_signature = 0;
    if (dim->portals.empty()) { switch_portal_shaders(renderer,false); return; }
    if (!renderer->portal_cache) renderer->portal_cache = new PortalRenderCache{};
    PortalRenderCache& cache = *renderer->portal_cache;
    cache.anchor = radiance_anchor(dim, view);
    std::vector<PortalZone> zones{{dim, cache.anchor}};
    cache.entrances.clear();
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
            if (depth>=portal_max_crossings) {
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
    if (!cache.shader_attempted) {
        cache.shader_attempted = true;
        renderer->portal_shader = load_embedded_fragment_shader(res_portal_view_frag, res_portal_view_frag_len,
            &renderer->portal_shader_ready, res_portal_view_vert, true);
        cache.alternate[0]=load_embedded_fragment_shader(res_radiance_cascade_frag,res_radiance_cascade_frag_len,nullptr,nullptr,true);
        cache.alternate[1]=load_embedded_fragment_shader(res_surface_lighting_frag,res_surface_lighting_frag_len,nullptr,nullptr,true);
    }
    switch_portal_shaders(renderer,true);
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
        geometry_signature = radiance_hash_add(geometry_signature, zone.dim->mesh_topology_revision);
        geometry_signature = radiance_hash_add(geometry_signature, zone.dim->quality_render_radius_chunks);
        geometry_signature = radiance_hash_add(geometry_signature, zone.dim->render_radius_chunks);
        if (zone.dim->portal_meshes_immutable) {
            auto found=std::find_if(cache.static_regions.begin(),cache.static_regions.end(),[&](const PortalStaticRegion& entry) {
                return entry.anchor.dimension==zone.anchor.dimension && chunk_equal(entry.anchor.chunk,zone.anchor.chunk);
            });
            if (found==cache.static_regions.end()) {
                cache.static_regions.push_back({zone.anchor});
                found=cache.static_regions.end()-1;
            }
            zone.static_region=static_cast<u32>(found-cache.static_regions.begin());
            found->used=true;
            u64 identity=radiance_hash_add(zone.dim->mesh_topology_revision,zone.dim->paint_revision);
            identity=radiance_hash_add(identity,zone.dim->render_radius_chunks);
            identity=radiance_hash_add(identity,zone.dim->quality_render_radius_chunks);
            if (found->signature!=identity) {
                std::vector<GpuPathtraceTriangle> triangles;
                std::vector<GpuRadianceBvhNode> nodes;
                build_pathtrace_static_scene(renderer,zone.dim,zone.anchor,&triangles,&nodes,nullptr);
                found->geometry.clear();
                append_portal_records(found->geometry,triangles);
                found->nodes_offset=append_portal_records(found->geometry,nodes);
                found->node_count=static_cast<u32>(nodes.size());
                float weight;u32 emitters;
                build_radiance_emitters_in_radius(renderer,zone.dim,zone.anchor,
                    static_cast<float>(std::max(1,zone.dim->render_radius_chunks)),max_radiance_emitter_triangles,&found->lamps,&weight,&emitters);
                found->signature=identity;
            }
        } else {
            geometry_signature=radiance_hash_add(geometry_signature,calculate_pathtrace_static_scene_signature(zone.dim,zone.anchor));
        }
        geometry_signature = radiance_hash_add(geometry_signature, zone.dim->paint_revision);
    }
    if (!cache.geometry_buffer || geometry_signature != cache.geometry_signature) {
        std::vector<Vector4> geometry{};
        cache.geometry_ranges.clear();
        for (const PortalZone& zone : zones) {
            if(id_valid(zone.static_region)) {
                const auto& region=cache.static_regions[zone.static_region];
                const u32 begin=append_portal_records(geometry,region.geometry);
                cache.geometry_ranges.push_back({begin,begin+region.nodes_offset,region.node_count});
                continue;
            }
            std::vector<GpuPathtraceTriangle> triangles{};
            std::vector<GpuRadianceBvhNode> nodes{};
            if (zone.destination) build_pathtrace_static_scene(renderer,zone.dim,zone.anchor,&triangles,&nodes,nullptr);
            const u32 tris = append_portal_records(geometry,triangles);
            const u32 bvh = append_portal_records(geometry,nodes);
            cache.geometry_ranges.push_back({tris,bvh,static_cast<u32>(nodes.size())});
        }
        cache.geometry_signature = 0;
        if (!update_edge_filter_buffer(&cache.geometry_buffer,&cache.geometry_capacity,geometry.data(),geometry.size()*sizeof(Vector4),RL_STATIC_DRAW)) return;
        cache.geometry_signature = geometry_signature;
    }
    // Per-zone descriptors: link and geometry spans, environment, moving lights,
    // player bodies and billboard surfaces. Offsets are SSBO vec4 indices.
    constexpr int descriptor_words = 5;
    std::vector<Vector4> state(zones.size()*descriptor_words);
    for (size_t i=0; i<zones.size(); ++i) {
        const PortalZone& zone = zones[i];
        const Dimension* scene = zone.dim;
        const u32 links = static_cast<u32>(state.size());
        for (auto [link,dest] : zone.links) {
            state.push_back(portal_word(world_delta_meters(link->source.center,zone.anchor,scene->chunk_size_m),
                            link->shape == PortalShape::sphere ? 1.0f : 0.0f));
            state.push_back(portal_word(world_delta_meters(link->destination.center,zones[dest].anchor,zones[dest].dim->chunk_size_m),
                            static_cast<float>(dest)));
            append_portal_basis(state,MatrixInvert(link->source.basis));
            append_portal_basis(state,portal_linear_transform(*link));
            append_portal_basis(state,link->source.basis);
        }
        std::vector<GpuRadianceEmitter> lamps{};
        float total; u32 lamp_meshes;
        if (zone.destination && !id_valid(zone.static_region)) build_radiance_emitters_in_radius(renderer,scene,zone.anchor,
            static_cast<float>(std::max(1,scene->render_radius_chunks)),max_radiance_emitter_triangles,&lamps,&total,&lamp_meshes);
        const auto& emitters=id_valid(zone.static_region)?cache.static_regions[zone.static_region].lamps:lamps;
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
            state.push_back(portal_word(safe_norm({sprite.se3.m0,sprite.se3.m1,sprite.se3.m2},{1,0,0}),tex.width*sprite.size.x*half_pixel));
            state.push_back(portal_word(safe_norm({sprite.se3.m4,sprite.se3.m5,sprite.se3.m6},{0,1,0}),tex.height*sprite.size.y*half_pixel));
            state.push_back(portal_word(linear_color(sprite.color),static_cast<float>(sprite.texture_id)));
        }
        const auto range = cache.geometry_ranges[i];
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
        const size_t row = i*descriptor_words;
        state[row] = portal_indices(links,static_cast<u32>(zone.links.size()),range[0],range[1]);
        state[row+1] = portal_word(linear_color(scene->sky_top)*0.55f,std::bit_cast<float>(range[2]));
        state[row+2] = portal_word(linear_color(scene->sky_bottom)*0.55f,scene->ambient);
        state[row+3] = portal_indices(lights,static_cast<u32>(emitters.size()),bodies,(sprites-bodies)/2);
        state[row+4] = portal_indices(sprites,(points-sprites)/4,scene->sky_texture_id,points);
    }
    // A point light has zero area. Radiance samples through the opening can
    // see walls lit by it, but direct transport needs its virtual position.
    // Retain the actual cuts for shadow tests rather than injecting an
    // unrestricted duplicate light into the receiver's world.
    for (size_t source=0;source<zones.size();++source) {
        const u32 begin=static_cast<u32>(state.size());
        std::array<u32,portal_max_crossings> path{};
        std::array<const Portal*,portal_max_crossings> route{};
        std::array<Matrix,portal_max_crossings> reverse{};
        auto visit=[&](auto&& self,u32 zone,int depth) -> void {
            if (depth>=portal_max_crossings || zones[zone].depth>=portal_max_crossings) return;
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
    for (const Vector4& word : state) {
        const auto bits = std::bit_cast<std::array<u32,4>>(word);
        for (u32 v : bits) signature = radiance_hash_add(signature,v);
    }
    if (signature!=cache.state_signature || !cache.state_buffer) {
        if (!update_edge_filter_buffer(&cache.state_buffer,&cache.state_capacity,state.data(),state.size()*sizeof(Vector4),RL_DYNAMIC_DRAW)) return;
        cache.state_signature=signature;
    }
    rlBindShaderBuffer(cache.geometry_buffer,7);
    rlBindShaderBuffer(cache.state_buffer,8);
    if (renderer->lighting.enabled && !renderer->pathtrace_comparison_enabled && !update_portal_light_field(renderer,cache,signature)) return;
    renderer->portal_transport_signature = signature;
}

static void set_portal_uniforms(RenderState* renderer, Shader shader, const Dimension* dim, WorldPos anchor) {
    const int enabled = renderer->portal_transport_signature != 0;
    SetShaderValue(shader,cached_shader_location(renderer,shader,"PORTALS_ACTIVE"),&enabled,SHADER_UNIFORM_INT);
    if (!enabled) return;
    const Vector3 offset = world_delta_meters(anchor,renderer->portal_cache->anchor,dim->chunk_size_m);
    SetShaderValue(shader,cached_shader_location(renderer,shader,"PORTAL_ORIGIN_OFFSET"),&offset,SHADER_UNIFORM_VEC3);
}

static void draw_portal_views(RenderState* renderer, const Dimension* dim, const CameraView& view, const Camera3D& camera) {
    if (!renderer->portal_transport_signature || !renderer->portal_shader_ready) return;
    const PortalRenderCache& cache = *renderer->portal_cache;
    const Vector3 eye = world_delta_meters(view.anchor,cache.anchor,dim->chunk_size_m)+camera.position;
    const Vector3 forward = safe_norm(camera.target-camera.position);
    const Vector3 right = safe_norm(Vector3CrossProduct(forward,camera.up),{1,0,0});
    const Vector3 up = Vector3CrossProduct(right,forward);
    const Vector2 screen = {static_cast<float>(renderer->native_w),static_cast<float>(renderer->native_h)};
    const float height = std::tan(camera.fovy*DEG2RAD*0.5f), width=height*screen.x/screen.y;
    const Vector2 clip = {static_cast<float>(rlGetCullDistanceNear()),static_cast<float>(rlGetCullDistanceFar())};
    const Vector3 right_span=right*width, up_span=up*height;
    const Shader shader = renderer->portal_shader;
    auto uniform = [&](const char* name, const void* value, int type) {
        SetShaderValue(shader,cached_shader_location(renderer,shader,name),value,type);
    };
    rlDrawRenderBatchActive();
    BeginShaderMode(shader);
    bind_portal_textures(renderer);
    uniform("EYE",&eye,SHADER_UNIFORM_VEC3); uniform("FORWARD",&forward,SHADER_UNIFORM_VEC3);
    uniform("RIGHT_SPAN",&right_span,SHADER_UNIFORM_VEC3); uniform("UP_SPAN",&up_span,SHADER_UNIFORM_VEC3);
    const float phase = static_cast<float>(std::fmod(GetTime(), 1024.0));
    uniform("RIM_TIME", &phase, SHADER_UNIFORM_FLOAT);
    uniform("CLIP",&clip,SHADER_UNIFORM_VEC2); uniform("RESOLUTION",&screen,SHADER_UNIFORM_VEC2);
    const int depth_only = renderer->pathtrace_comparison_enabled;
    uniform("DEPTH_ONLY",&depth_only,SHADER_UNIFORM_INT);
    if (depth_only) glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_FALSE);
    for (size_t i=0; i<cache.entrances.size(); ++i) {
        const Portal& portal=*cache.entrances[i];
        const Vector3 center=world_delta_meters(portal.source.center,cache.anchor,dim->chunk_size_m)-eye;
        Vector2 low={1,1},high={-1,-1};
        bool clipped=false,visible=false;
        const bool sphere=portal.shape==PortalShape::sphere;
        for (int j=0; j<(sphere?8:4); ++j) {
            const Vector3 local={j&1?1.f:-1.f,j&2?1.f:-1.f,sphere?(j&4?1.f:-1.f):0.f};
            const Vector3 delta=center+Vector3Transform(local,portal.source.basis);
            const float z=Vector3DotProduct(delta,forward);
            if (z<=clip.x) { clipped=true; continue; }
            visible=true;
            const float x=Vector3DotProduct(delta,right)/(z*width),y=Vector3DotProduct(delta,up)/(z*height);
            low.x=std::min(low.x,x); low.y=std::min(low.y,y);
            high.x=std::max(high.x,x); high.y=std::max(high.y,y);
        }
        if (!visible) continue;
        if (clipped) { low={-1,-1};high={1,1}; }
        if (low.x>=high.x || low.y>=high.y) continue;
        const int index=static_cast<int>(i);
        uniform("LINK_INDEX",&index,SHADER_UNIFORM_INT);
        portal_screen_quad(low,high);
    }
    if (depth_only) glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    EndShaderMode();
}
