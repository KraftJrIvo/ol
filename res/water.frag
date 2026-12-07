#version 430
#include "portal_clip.glsl"
in vec2 waterPosition;
in vec3 surfacePosition;
out vec4 finalColor;
uniform sampler2D opaqueDepth;
uniform vec2 nearFar;
uniform vec3 eyePosition;
uniform vec2 fogRange;
uniform vec3 fogColor;
uniform mat4 waterBasis;
uniform float time;
uniform float pixelsPerMetre;
uniform vec3 skyTop;
uniform vec3 skyBottom;
#include "punctual_lights.glsl"

float viewDepth(float depth) {
    return nearFar.x*nearFar.y / (nearFar.y-depth*(nearFar.y-nearFar.x));
}
void main() {
    if (beforeExit(gl_FragCoord.z)) discard;
    float opaque = texelFetch(opaqueDepth,ivec2(gl_FragCoord.xy),0).r;
    float thickness = viewDepth(opaque) - viewDepth(gl_FragCoord.z);
    if (thickness <= 0.0) discard;
    vec3 viewDirection = normalize(eyePosition-surfacePosition);
    vec3 up = normalize(mat3(waterBasis)[1]);
    float depth = thickness * abs(dot(viewDirection,up)) * length(eyePosition-surfacePosition)
        / max(viewDepth(gl_FragCoord.z),0.001);
    float deep = 1.0-exp(-0.58*depth);
    // Use the same material pixel size as the walls; remove wave bands that
    // would be smaller than a screen pixel along the far shoreline.
    vec2 p=(floor(waterPosition*pixelsPerMetre)+0.5)/pixelsPerMetre;
    float phase=dot(p,vec2(1.1,0.8))+0.72*time;
    float phase2=dot(p,vec2(-0.45,2.15))-1.06*time;
    vec2 footprint=fwidth(waterPosition);
    float first=cos(phase)*(1.0-smoothstep(0.6,2.8,dot(footprint,vec2(1.1,0.8))));
    float second=cos(phase2)*(1.0-smoothstep(0.6,2.8,dot(footprint,vec2(0.45,2.15))));
    vec3 normal=normalize(mat3(waterBasis)*vec3(-0.085*first+0.032*second,1,-0.050*first-0.075*second));
    float fresnel = 0.04+0.70*pow(1.0-clamp(dot(normal,viewDirection),0.0,1.0),4.0);
    float foam=(1.0-smoothstep(0.025,0.14,depth))*(0.53+0.12*first);
    vec3 albedo=mix(mix(vec3(0.13,0.51,0.48),vec3(0.075,0.31,0.34),deep),vec3(0.72,0.80,0.74),foam);
    vec3 light=skyTop+vec3(0.10);
    for(int i=0;i<POINT_LIGHT_COUNT;++i) {
        vec3 direction; float distance;
        light += punctualSample(POINT_POSITION_RANGE[i],POINT_AXIS_CONE[i],POINT_INTENSITY[i],surfacePosition,normal,direction,distance);
    }
    vec3 reflected=mix(skyBottom,skyTop,clamp(reflect(-viewDirection,normal).y,0.0,1.0));
    vec3 color=pow(max(mix(pow(albedo,vec3(2.2))*light,reflected,fresnel),0.0),vec3(1.0/2.2));
    float fog=clamp((exitFogDistance(length(eyePosition-surfacePosition))-fogRange.x)*fogRange.y,0.0,1.0);
    float alpha=mix(0.37,0.95,max(deep,fresnel))*smoothstep(0.0,0.025,depth);
    finalColor=vec4(mix(color,fogColor,fog),alpha);
}
