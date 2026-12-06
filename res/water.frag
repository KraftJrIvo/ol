#version 430
#include "portal_clip.glsl"
in vec3 surfaceNormal;
in vec3 surfacePosition;
out vec4 finalColor;
uniform sampler2D opaqueDepth;
uniform vec2 nearFar;
uniform vec3 eyePosition;
uniform vec2 fogRange;
uniform vec3 fogColor;
#include "punctual_lights.glsl"

float viewDepth(float depth) {
    return nearFar.x*nearFar.y / (nearFar.y-depth*(nearFar.y-nearFar.x));
}
void main() {
    if (beforeExit(gl_FragCoord.z)) discard;
    float opaque = texelFetch(opaqueDepth,ivec2(gl_FragCoord.xy),0).r;
    float thickness = viewDepth(opaque) - viewDepth(gl_FragCoord.z);
    if (thickness <= 0.0) discard;
    float deep = pow(clamp(1.0-exp(-2.0*(thickness-0.75)),0.0,1.0),2.5);
    float foam = clamp(1.0-thickness/0.232,0.0,1.0);
    vec3 normal = normalize(surfaceNormal);
    vec3 viewDirection = normalize(eyePosition-surfacePosition);
    float fresnel = pow(1.0-max(dot(normal,viewDirection),0.0),5.0);
    vec3 dye = mix(vec3(0.0784314,0.596078,0.607843),vec3(0.0,0.392157,0.372549),deep);
    vec3 albedo = mix(dye*(1.0-deep*0.375),vec3(1.0),foam);
    vec3 light = vec3(0.1);
    for(int i=0;i<POINT_LIGHT_COUNT;++i) {
        vec3 direction; float distance;
        light += punctualSample(POINT_POSITION_RANGE[i],POINT_AXIS_CONE[i],POINT_INTENSITY[i],surfacePosition,normal,direction,distance);
    }
    vec3 color = pow(max(pow(albedo,vec3(2.2))*light+vec3(0.533333)*fresnel,0.0),vec3(1.0/2.2));
    float fog=clamp((exitFogDistance(length(eyePosition-surfacePosition))-fogRange.x)*fogRange.y,0.0,1.0);
    float alpha=mix(mix(0.5,1.0,deep),1.0,foam)*smoothstep(0.0,0.01,thickness);
    finalColor=vec4(mix(color,fogColor,fog),alpha);
}
