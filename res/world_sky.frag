#version 430
#include "content_texture.glsl"
uniform vec3 forward;
uniform vec3 rightSpan;
uniform vec3 upSpan;
uniform vec2 resolution;
uniform int panoramaId;
uniform vec3 gradientTop, gradientBottom;
out vec4 finalColor;

void main() {
    vec2 ndc = 2.0 * gl_FragCoord.xy / resolution - 1.0;
    vec3 direction = normalize(forward + ndc.x * rightSpan + ndc.y * upSpan);
    if (panoramaId<0) {
        // The horizon is part of the destination world. Looking up or
        // through a tilted portal changes the elevation of the sampled ray.
        float elevation = clamp(direction.y * 1.45, 0.0, 1.0);
        finalColor = vec4(mix(gradientBottom, gradientTop, elevation * (2.0 - elevation)), 1.0);
        return;
    }
    finalColor = vec4(contentAlbedo(panoramaId, contentSkyUV(direction)), 1.0);
}
