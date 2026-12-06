// Registered OL content textures use their original pixel dimensions for ray hits.
layout(std430, binding = 10) readonly buffer ContentTextures { uint contentPixels[]; };
vec4 contentTexel(int id, vec2 uv) {
    if (id < 32 || id >= 1024 || contentPixels.length() < 3072) return vec4(1.0);
    uint index = uint(id) * 3u;
    uvec2 size = uvec2(contentPixels[index + 1u], contentPixels[index + 2u]);
    if (size.x == 0u || size.y == 0u) return vec4(1.0);
    uvec2 pixel = min(uvec2(fract(uv) * vec2(size)), size - 1u);
    uint base=contentPixels[index], address=pixel.y*size.x+pixel.x;
    uint words=uint(contentPixels.length());
    if (base>=words || address>=words-base) return vec4(1.0);
    return unpackUnorm4x8(contentPixels[base+address]);
}

vec3 contentAlbedo(int id, vec2 uv) { return contentTexel(id, uv).rgb; }

vec2 contentSkyUV(vec3 direction) {
    return vec2(0.5 + atan(direction.z, direction.x) / 6.283185307,
                min(acos(clamp(direction.y, -1.0, 1.0)) / 3.141592654, 0.9999999));
}
