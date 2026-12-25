#version 430
#include "portal_clip.glsl"
in vec2 fragTexCoord;
in vec4 fragColor;
in vec3 fragIrradiance;
in vec3 fragPosition;
out vec4 finalColor;
uniform sampler2D texture0;
uniform int lightingMode;
uniform int premultiplied;
uniform vec3 eyePosition;
uniform vec2 fogRange; // start in metres, inverse length of fade
uniform vec3 fogColor;
#include "fast_lighting.glsl"

void main() {
    if (beforeExit(gl_FragCoord.z)) discard;
    vec4 material = texture(texture0, fragTexCoord);
    if (premultiplied != 0 && (any(lessThan(fragTexCoord,vec2(0))) || any(greaterThanEqual(fragTexCoord,vec2(1))))) discard;
    if (material.a < (premultiplied != 0 ? 0.001 : 0.5)) discard;
    if (premultiplied != 0 && material.a > 0.0) material.rgb /= material.a;
    material *= fragColor;
    vec3 color = material.rgb;
    if (lightingMode == 0) { finalColor = material; return; }
    if (lightingMode == 3) {
        float normalSize = length(fragIrradiance);
        if (normalSize > 0.5)
            color = fastShade(color, fragPosition, fragIrradiance / normalSize, max(0.0, normalSize-1.0));
    } else if (fragIrradiance.x >= 0.0) {
        if (lightingMode == 1) color *= fragIrradiance;
        else {
            vec3 linear = pow(color, vec3(2.2)) * fragIrradiance;
            vec3 mapped = (linear * (2.51 * linear + 0.03)) / (linear * (2.43 * linear + 0.59) + 0.14);
            color = pow(clamp(mapped, 0.0, 1.0), vec3(1.0 / 2.2));
        }
    }
    float fog = clamp((exitFogDistance(length(fragPosition - eyePosition)) - fogRange.x) * fogRange.y, 0.0, 1.0);
    finalColor = vec4(mix(color, fogColor, fog), material.a);
}
