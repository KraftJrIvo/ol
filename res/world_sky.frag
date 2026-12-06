#version 430
#include "content_texture.glsl"
uniform vec3 forward;
uniform vec3 rightSpan;
uniform vec3 upSpan;
uniform vec2 resolution;
uniform int panoramaId;
uniform vec3 gradientForward, gradientUp, gradientTop, gradientBottom;
out vec4 finalColor;

void main() {
    vec2 ndc = 2.0 * gl_FragCoord.xy / resolution - 1.0;
    vec3 direction = normalize(forward + ndc.x * rightSpan + ndc.y * upSpan);
    if (panoramaId<0) {
        float y=dot(direction,gradientUp)/max(dot(direction,gradientForward),1e-6);
        finalColor=vec4(mix(gradientBottom,gradientTop,clamp(y*.5+.5,0.0,1.0)),1);
        return;
    }
    finalColor = vec4(contentAlbedo(panoramaId, contentSkyUV(direction)), 1.0);
}
