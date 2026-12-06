#version 430
#include "portal_clip.glsl"
#define PORTAL_VIEW
layout(binding=6) uniform sampler2D hitTextures[6];
#include "content_texture.glsl"
#include "punctual_lights.glsl"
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
uniform int BAKE_LIGHT;
uniform int BAKE_COLUMNS;

vec3 octDirection(vec2 uv) {
    vec2 f=2.0*uv-1.0;
    vec3 d=vec3(f,1.0-abs(f.x)-abs(f.y));
    if(d.z<0) d.xy=(1.0-abs(d.yx))*mix(vec2(1),vec2(-1),lessThan(d.xy,vec2(0)));
    return normalize(d);
}

void main() {
    if (!validPortalZone(PORTAL_ROOT_ZONE)) discard;
    ivec2 range=floatBitsToInt(ps[5*PORTAL_ROOT_ZONE].xy);
    int links=portalSpanCount(range,11);
    int link;
    vec3 o,d;
    float t=0;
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
        float depth=t/length(ray);
        if(t>=PORTAL_FAR || depth<=0.0 || depth>=CLIP.y) discard;
        gl_FragDepth=(CLIP.y-CLIP.x*CLIP.y/max(depth,CLIP.x))/(CLIP.y-CLIP.x);
        if(beforeExit(gl_FragDepth)) discard;
        if(DEPTH_ONLY!=0) { finalColor=vec4(0); return; }
    }
    vec3 display;
    if (BAKE_LIGHT==0 && hasImage!=0) {
        vec2 ndc=2.0*gl_FragCoord.xy/RESOLUTION-1.0;
        vec2 uv=(ndc-imageRect.xy)/(imageRect.zw-imageRect.xy);
        if (hasImage==2) {
            vec3 previous=(sourceToCrop*vec4(ndc,1,0)).xyz;
            uv=0.5+0.5*previous.xy/previous.z;
        }
        display=texture(destinationView,uv).rgb;
        addPortalFog(PORTAL_ROOT_ZONE, max(0.0,t-exitDepth()*length(FORWARD+ndc.x*RIGHT_SPAN+ndc.y*UP_SPAN)));
    } else {
        bool sky;
        vec3 c=portalRadiance(link,t,o,d,0.5,BAKE_LIGHT==0,sky);
        if(BAKE_LIGHT!=0) { finalColor=vec4(c,1); return; }
        if(sky) c=clamp(c/0.55,0.0,1.0);
        else c=clamp(c*(2.51*c+0.03)/(c*(2.43*c+0.59)+0.14),0.0,1.0);
        display=pow(max(c,vec3(0)),vec3(1.0/2.2));
    }
    if (ps[link].w != 0.0) {
        mat3 inverseBasis = portalBasis(link+2);
        vec3 local = normalize(inverseBasis*(o+t*d-ps[link].xyz));
        vec3 normal = normalize(transpose(inverseBasis)*local);
        float distanceWeight = smoothstep(1.3, 4.8, length(o-ps[link].xyz));
        float ripple = 0.5 + 0.5*sin(dot(local,vec3(15,11,8)) + 0.55*RIM_TIME
                                     + 1.5*sin(dot(local,vec3(-4,7,5))-0.27*RIM_TIME));
        float rim = distanceWeight*(1.0-smoothstep(0.04,0.14+0.18*ripple,abs(dot(normal,d))));
        display *= 1.0 - 0.96*rim;
    }
    finalColor=vec4(portalCameraFog.rgb+portalCameraFog.a*display,1);
}
