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

// Evaluate only the slope of each gravity wave. The shoreline remains a
// stable planar mesh and high frequencies fade out before they alias.
vec2 waveSlope(vec2 p,vec2 footprint,vec2 direction,float steepness,float wavelength) {
    float k=6.2831853/wavelength;
    vec2 d=normalize(direction);
    float phase=k*dot(p,d)-sqrt(9.8*k)*time;
    float visible=1.0-smoothstep(1.0,3.14,k*dot(footprint,abs(d)));
    return d*(steepness*cos(phase)*visible);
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
    // Vertical depth keeps a flooded landing clear at grazing angles.
    float deep=pow(1.0-exp(-2.0*max(depth-0.45,0.0)),2.5);
    // Use the same material pixel size as the walls; remove wave bands that
    // would be smaller than a screen pixel along the far shoreline.
    vec2 p=(floor(waterPosition*pixelsPerMetre)+0.5)/pixelsPerMetre;
    vec2 footprint=fwidth(waterPosition);
    vec2 slope=(waveSlope(p,footprint,vec2(.5,.5),.15,3.0)+
                waveSlope(p,footprint,vec2(.8,2.6),.30,1.55)+
                waveSlope(p,footprint,vec2(1.5,.8),.25,.9))/3.0;
    vec3 normal=normalize(mat3(waterBasis)*vec3(-slope.x,1.0,-slope.y));
    float fresnel=pow(1.0-clamp(dot(normal,viewDirection),0.0,1.0),5.0);
    float foam=1.0-smoothstep(0.0,0.232,depth);
    vec3 dye=mix(vec3(0.004,0.32,0.33),vec3(0.0,0.128,0.114),deep);
    vec3 albedo=mix(dye*(1.0-0.375*deep),vec3(1.0),foam);
    vec3 light=skyTop+vec3(0.10);
    for(int i=0;i<POINT_LIGHT_COUNT;++i) {
        vec3 direction; float distance;
        light += punctualSample(POINT_POSITION_RANGE[i],POINT_AXIS_CONE[i],POINT_INTENSITY[i],surfacePosition,normal,direction,distance);
    }
    vec3 reflected=mix(skyBottom,skyTop,clamp(reflect(-viewDirection,normal).y,0.0,1.0));
    vec3 lit=albedo*light;
    vec3 mapped=lit*(2.51*lit+0.03)/(lit*(2.43*lit+0.59)+0.14);
    // Absorption in deeper water limits how much light is scattered back.
    vec3 transmitted=mix(mapped,lit/(1.0+lit),deep);
    vec3 color=pow(clamp(transmitted+reflected*fresnel*fresnel,0.0,1.0),vec3(1.0/2.2));
    float fog=clamp((exitFogDistance(length(eyePosition-surfacePosition))-fogRange.x)*fogRange.y,0.0,1.0);
    float alpha=mix(0.5,1.0,max(deep,foam))*smoothstep(0.0,0.01,depth);
    finalColor=vec4(mix(color,fogColor,fog),alpha);
}
