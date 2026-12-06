#version 430
#include "portal_clip.glsl"

in vec2 fragTexCoord;
in vec3 fragPosition;
out vec4 finalColor;

uniform sampler2D texture0;
uniform sampler2D texture1;
uniform int hasShadowMask;
uniform int hasDetail;
layout(binding = 5) uniform sampler2D authoredMaterial;
in vec2 detailUV;
in vec4 detailTint;
uniform vec3 eyePosition;
uniform vec2 fogRange;
uniform vec3 fogColor;
uniform vec2 lightingRange; // end in metres, inverse length of fade

void main() {
    if (beforeExit(gl_FragCoord.z)) discard;
    vec4 stableLighting = texture(texture0, fragTexCoord);
    if (hasDetail != 0) {
        vec4 material = texture(authoredMaterial, detailUV) * detailTint;
        if (material.a < 0.5) discard;
        vec3 irradiance = stableLighting.rgb / max(vec3(1.0 / 255.0), vec3(1.0) - stableLighting.rgb);
        vec3 linear = pow(material.rgb, vec3(2.2)) * irradiance;
        vec3 mapped = linear * (2.51 * linear + 0.03) / (linear * (2.43 * linear + 0.59) + 0.14);
        stableLighting.rgb = pow(clamp(mapped,0.0,1.0), vec3(1.0/2.2));
    }
    float shadow = hasShadowMask != 0 ? texture(texture1, fragTexCoord).r : 1.0;
    float fog = clamp((exitFogDistance(length(fragPosition - eyePosition)) - fogRange.x) * fogRange.y, 0.0, 1.0);
    float weight = clamp((lightingRange.x - length(fragPosition)) * lightingRange.y, 0.0, 1.0);
    finalColor = vec4(mix(stableLighting.rgb * shadow, fogColor, fog), stableLighting.a * weight);
}
