#version 430
#include "content_texture.glsl"
uniform vec3 forward;
uniform vec3 rightSpan;
uniform vec3 upSpan;
uniform vec2 resolution;
uniform int panoramaId;
out vec4 finalColor;

void main() {
    vec2 ndc = 2.0 * gl_FragCoord.xy / resolution - 1.0;
    vec3 direction = normalize(forward + ndc.x * rightSpan + ndc.y * upSpan);
    finalColor = vec4(contentAlbedo(panoramaId, contentSkyUV(direction)), 1.0);
}
