struct WaterDrawCache {
    Shader shader{};
    unsigned int vao = 0;
    unsigned int buffer = 0;
    std::vector<Vector3> uploaded;
};

static void shutdown_water_rendering(RenderState *renderer) {
    auto *cache = renderer->water_cache;
    if (!cache)
        return;
    if (cache->buffer)
        glDeleteBuffers(1, &cache->buffer);
    if (cache->vao)
        glDeleteVertexArrays(1, &cache->vao);
    if (cache->shader.id && cache->shader.id != rlGetShaderIdDefault())
        UnloadShader(cache->shader);
    delete cache;
    renderer->water_cache = nullptr;
}

static void draw_water(RenderState *renderer, const Dimension *dim, const CameraView &view, Matrix viewMatrix,
                       Matrix projection) {
    if (!renderer->edge_scene_depth_texture_ready)
        return;
    const auto &surface = dim->water;
    if (!renderer->water_cache) {
        auto *cache = new WaterDrawCache{};
        renderer->water_cache = cache;
        std::string fragment(reinterpret_cast<const char *>(res_water_frag), res_water_frag_len - 1);
        expand_light_includes(fragment);
        cache->shader = LoadShaderFromMemory(reinterpret_cast<const char *>(res_water_vert), fragment.c_str());
        if (!IsShaderValid(cache->shader) || cache->shader.id == rlGetShaderIdDefault())
            return;
        glGenVertexArrays(1, &cache->vao);
        glGenBuffers(1, &cache->buffer);
    }
    auto &cache = *renderer->water_cache;
    if (!cache.vao)
        return;
    copy_current_depth_to_texture(renderer, renderer->edge_scene_depth_texture, true);
    glBindVertexArray(cache.vao);
    // Dragging a shoreline or replacing a pool can reuse the same address
    // and vertex count. Only upload when the boundary actually changes.
    if (cache.uploaded.size() != surface.vertices.size() ||
        std::memcmp(cache.uploaded.data(), surface.vertices.data(), surface.vertices.size() * sizeof(Vector3)) != 0) {
        glBindBuffer(GL_ARRAY_BUFFER, cache.buffer);
        glBufferData(GL_ARRAY_BUFFER, surface.vertices.size() * sizeof(Vector3), surface.vertices.data(),
                     GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vector3), nullptr);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        cache.uploaded = surface.vertices;
    }
    const auto shader = cache.shader;
    set_exit_clip(renderer,shader,renderer->portal_pass);
    auto loc = [&](const char *name) { return cached_shader_location(renderer, shader, name); };
    const auto relative = world_delta_meters(surface.origin, view.anchor, dim->chunk_size_m);
    const Vector2 nearFar{(float)rlGetCullDistanceNear(), (float)rlGetCullDistanceFar()};
    set_mesh_fog_uniforms(renderer, shader, dim, view);
    set_punctual_lights(renderer, shader, dim, view.anchor);
    const float ppm = std::max(1.0f,dim->pixels_per_meter);
    const Vector3 top = linear_color(dim->sky_top), bottom = linear_color(dim->sky_bottom);
    SetShaderValue(shader, loc("skyTop"), &top, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader, loc("skyBottom"), &bottom, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader, loc("pixelsPerMetre"), &ppm, SHADER_UNIFORM_FLOAT);
    SetShaderValue(shader, loc("relativeOrigin"), &relative, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader, loc("nearFar"), &nearFar, SHADER_UNIFORM_VEC2);
    SetShaderValue(shader, loc("time"), &surface.time, SHADER_UNIFORM_FLOAT);
    SetShaderValueMatrix(shader, loc("waterBasis"), surface.basis);
    SetShaderValueMatrix(shader, loc("viewProjection"), MatrixMultiply(viewMatrix, projection));
    glUseProgram(shader.id);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, renderer->edge_scene_depth_texture.id);
    glUniform1i(loc("opaqueDepth"), 0);
    glDepthMask(GL_FALSE);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(cache.uploaded.size()));
    glDepthMask(GL_TRUE);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glUseProgram(0);
}
