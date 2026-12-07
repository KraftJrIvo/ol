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

// The camera sees the panorama. For diffuse transport an authored broad sky
// component supplies the low-frequency illumination absent from LDR artwork.
// Both components are traced together so ceilings and tunnel walls occlude them.
vec3 contentSkyLight(int id, vec3 direction, vec3 bottom, vec3 top) {
    vec3 panorama=0.55*pow(contentAlbedo(id,contentSkyUV(direction)),vec3(2.2));
    return panorama+mix(bottom,top,0.5+0.5*direction.y);
}
