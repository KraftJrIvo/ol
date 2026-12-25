#version 430
#include "portal_clip.glsl"
#define PORTAL_VIEW
uniform int unlitCamera;
uniform vec2 iris; // aperture fraction (negative for a static gate), transmitted light
#ifndef NATIVE_VIEW
layout(binding=6) uniform sampler2D hitTextures[6];
#include "content_texture.glsl"
#include "punctual_lights.glsl"
#endif
#include "portal_transport.glsl"
out vec4 finalColor;
uniform vec3 EYE;
uniform vec3 FORWARD;
uniform vec3 RIGHT_SPAN;
uniform vec3 UP_SPAN;
uniform vec2 RESOLUTION;
uniform vec2 CLIP;
uniform int LINK_INDEX;
layout(binding=13) uniform sampler2D destinationView;
uniform vec4 imageRect;
uniform mat4 sourceToCrop;
uniform int hasImage;
uniform int DEPTH_ONLY;
uniform float RIM_TIME;
#if defined(NATIVE_VIEW) || defined(FAST_VIEW)
const int BAKE_LIGHT=0;
#else
uniform int BAKE_LIGHT;
#endif
uniform int BAKE_COLUMNS;

vec3 octDirection(vec2 uv) {
    vec2 f=2.0*uv-1.0;
    vec3 d=vec3(f,1.0-abs(f.x)-abs(f.y));
    if(d.z<0) d.xy=(1.0-abs(d.yx))*mix(vec2(1),vec2(-1),lessThan(d.xy,vec2(0)));
    return normalize(d);
}

// Periodic value noise, evaluated on a ring in portal-local coordinates.
// Use the same lattice and phase as the engine's interaction-ray test.
vec4 irisLayer(ivec3 cell) {
    uvec4 x = (uint(cell.x) + uvec4(0,1,0,1)) & 255u;
    uvec4 y = (uint(cell.y) + uvec4(0,0,1,1)) & 255u;
    uvec4 v = x | (y << 8) | ((uint(cell.z) & 255u) << 16);
    v = (v ^ (v >> 16)) * 0x7feb352du;
    v = (v ^ (v >> 15)) * 0x846ca68bu;
    return vec4(v >> 8) / 16777216.0;
}

float irisNoise(vec3 p) {
    ivec3 cell = ivec3(floor(p));
    vec3 t = smoothstep(0.0, 1.0, fract(p));
    vec4 layer = mix(irisLayer(cell), irisLayer(cell+ivec3(0,0,1)), t.z);
    vec2 row = mix(layer.xz, layer.yw, t.x);
    return mix(row.x, row.y, t.y);
}

float irisContour(vec3 radial) {
    vec3 p = radial*6.0 + vec3(0.25,-0.5,0.25)*RIM_TIME;
    float n = 0.7*irisNoise(p) + 0.3*irisNoise(p*2.0 + vec3(13,37,19));
    return n*n;
}

void main() {
    if (!validPortalZone(PORTAL_ROOT_ZONE)) discard;
    ivec2 range=floatBitsToInt(ps[5*PORTAL_ROOT_ZONE].xy);
    int links=portalSpanCount(range,11);
    int link;
    vec3 o,d;
    float t=0;
    float transmission=1.0;
    if(BAKE_LIGHT!=0) {
        const int angles=16,positions=3;
        ivec2 pixel=ivec2(gl_FragCoord.xy);
        ivec2 tile=pixel/(angles*positions);
        int index=tile.x+BAKE_COLUMNS*tile.y;
        if(index<0 || index>=links) discard;
        link=floatBitsToInt(ps[5*PORTAL_ROOT_ZONE].x)+11*index;
        d=octDirection(vec2(pixel%angles)/float(angles-1));
        vec2 xy=(vec2((pixel/angles)%positions)+0.5)*(2.0/float(positions))-1.0;
        vec3 p=vec3(xy,0);
        if(ps[link].w!=0.0) {
            vec3 axis=normalize(portalBasis(link+2)*d);
            vec3 u=normalize(cross(abs(axis.y)<0.99?vec3(0,1,0):vec3(1,0,0),axis));
            p=xy.x*u+xy.y*cross(axis,u)-sqrt(max(0.0,1.0-dot(xy,xy)))*axis;
        }
        o=ps[link].xyz+portalBasis(link+8)*p;
        gl_FragDepth=0.5;
    } else {
        vec2 ndc=2.0*gl_FragCoord.xy/RESOLUTION-1.0;
        vec3 ray=FORWARD+ndc.x*RIGHT_SPAN+ndc.y*UP_SPAN;
        d=normalize(ray);
        if (LINK_INDEX<0 || LINK_INDEX>=links) discard;
        link=range.x+11*LINK_INDEX;
        o=EYE;
        t=apertureDistance(link,o,d);
        if (ps[link].w!=0 && t<PORTAL_FAR) {
            mat3 inverseBasis=portalBasis(link+2);
            vec3 local=inverseBasis*(o-ps[link].xyz), direction=inverseBasis*d;
            float a=dot(direction,direction), b=dot(local,direction);
            vec3 impact=local-direction*(b/a);
            float r=length(impact);
            transmission=sqrt(iris.y);
            if (iris.x>=0.0 && iris.x<1.0) {
                // Two shells emulate the displaced surface and black outline.
                // Skip noise sampling away from the narrow silhouette band.
                float low=mix(0.05,1.0,iris.x), high=mix(0.10,1.0,iris.x);
                if (r>=high+0.12) discard;
                float n=r<low ? 0.25 : irisContour(impact/r);
                float radius=mix(low,high,n);
                if (r>=radius) {
                    float width=0.075*n+(4.0-3.0*iris.x)*max(n-0.5,0.0)/8.0;
                    radius=min(1.0,radius+min(0.12,width));
                    if (r>=radius) discard;
                    transmission=0.0;
                }
                float c=dot(local,local)-radius*radius;
                t=c/(-b+sqrt(max(0.0,b*b-a*c)));
            } else if (iris.x<0.0 && r>0.88) {
                // Permanent doorways keep their full area and a thin ink edge
                // which clears completely before the observer touches them.
                float fade=smoothstep(1.1,3.3,length(local));
                float width=fade*(0.01+0.09*irisContour(impact/r));
                transmission=1.0-smoothstep(1.0-width,1.005,r)*fade;
            }
        }
        float depth=t/length(ray);
        if(t>=PORTAL_FAR || depth<=0.0 || depth>=CLIP.y) discard;
        gl_FragDepth=(CLIP.y-CLIP.x*CLIP.y/max(depth,CLIP.x))/(CLIP.y-CLIP.x);
        if(beforeExit(gl_FragDepth)) discard;
        if(DEPTH_ONLY!=0) { finalColor=vec4(0); return; }
    }
    vec3 display;
    if (BAKE_LIGHT==0 && transmission==0.0) {
        addPortalFog(PORTAL_ROOT_ZONE, t);
        display=vec3(0);
    } else if (BAKE_LIGHT==0 && hasImage!=0) {
        vec2 ndc=2.0*gl_FragCoord.xy/RESOLUTION-1.0;
        vec2 uv=(ndc-imageRect.xy)/(imageRect.zw-imageRect.xy);
        if (hasImage==2) {
            vec3 previous=(sourceToCrop*vec4(ndc,1,0)).xyz;
            uv=0.5+0.5*previous.xy/previous.z;
        }
        display=texture(destinationView,uv).rgb;
        addPortalFog(PORTAL_ROOT_ZONE, max(0.0,t-exitDepth()*length(FORWARD+ndc.x*RIGHT_SPAN+ndc.y*UP_SPAN)));
    } else {
#ifdef NATIVE_VIEW
        discard;
#else
        bool sky;
        vec3 c=portalRadiance(link,t,o,d,0.5,BAKE_LIGHT==0,sky);
        if(BAKE_LIGHT!=0) { finalColor=vec4(c,1); return; }
        if(sky) c=clamp(c/0.55,0.0,1.0);
        else c=clamp(c*(2.51*c+0.03)/(c*(2.43*c+0.59)+0.14),0.0,1.0);
        display=pow(max(c,vec3(0)),vec3(1.0/2.2));
#endif
    }
    finalColor=vec4(portalCameraFog.rgb+portalCameraFog.a*display*transmission,1);
}
