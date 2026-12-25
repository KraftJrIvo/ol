// The fast path shades the visible sample directly. Shadows use ordinary
// depth comparison samplers, so hardware performs the bilinear PCF taps.
#include "punctual_lights.glsl"
uniform vec3 skyTop, skyBottom;
uniform float ambient, diffuseFill;
uniform vec4 fastShadowCenter; // camera-relative origin, inverse half width
uniform vec4 fastSun;          // xyz unit direction, w shadow depth scale
uniform float fastRadiusSq[8];
uniform int fastShadowCount;
uniform vec4 fastPlayer;       // player feet, body radius
uniform int fastGateCount;
uniform vec4 fastGate[4];      // aperture center, effective radius squared
uniform vec3 fastGateLight[4];
uniform vec4 fastMirrorPlane;
uniform vec2 fastMirrorScale;
layout(binding=13) uniform sampler2D fastMirror;
layout(binding=14) uniform sampler2DShadow fastSkyMap;
layout(binding=15) uniform samplerCubeArrayShadow fastLampMaps;

float skyVisibility(vec3 p, vec3 n) {
    if (fastShadowCenter.w == 0.0) return 1.0;
    vec3 delta = p - fastShadowCenter.xyz + n * 0.045;
    vec2 uv = (delta.xz - delta.y * (fastSun.xz / fastSun.y)) * fastShadowCenter.w;
    float depth = 0.5 - delta.y * fastSun.w;
    float fade = smoothstep(0.72, 0.99, max(abs(uv.x),abs(uv.y)));
    if (fade >= 1.0 || depth <= 0.0 || depth >= 1.0) return 1.0;
    return mix(texture(fastSkyMap,vec3(0.5+0.5*uv,depth)),1.0,fade);
}

float lampVisibility(int i, vec3 delta, vec3 n, float range) {
    if (i >= fastShadowCount) return 1.0;
    // Perspective depth is measured along the dominant cube axis. Bias
    // toward the receiver's normal to avoid self-shadow on grazing faces.
    vec3 ray = -delta + n * 0.018;
    vec3 a = abs(ray);
    float forward = max(max(a.x,a.y),a.z);
    const float nearPlane = 0.04;
    if (forward <= nearPlane) return 1.0;
    float depth = (1.0 - nearPlane / forward) * range / (range - nearPlane);
    return texture(fastLampMaps, vec4(ray,float(i)), depth);
}

vec3 fastShade(vec3 color, vec3 p, vec3 n, float gloss) {
    float visibility = skyVisibility(p,n);
    vec3 sky = mix(skyBottom,skyTop,clamp(0.5 + 0.5*n.y,0.0,1.0));
    float hemi = 0.38 + 0.23*n.y;
    float sun = max(0.0,dot(n,fastSun.xyz));
    vec3 incident = vec3(ambient*0.08 + diffuseFill) +
                    sky * (hemi*(0.47+visibility*0.53)+0.58*visibility*sun);
    vec3 reflected = vec3(0);
    vec3 eye = vec3(0);
    if (gloss > 0.001) {
        eye = normalize(eyePosition-p);
        reflected = mix(skyBottom,skyTop,0.5+0.5*reflect(-eye,n).y)*visibility;
    }
    for (int i = 0; i < POINT_LIGHT_COUNT; ++i) {
        vec4 light = POINT_POSITION_RANGE[i];
        vec3 delta = light.xyz - p;
        float d2 = dot(delta,delta);
        if (d2 >= light.w*light.w) continue;
        vec3 dir = delta*inversesqrt(max(d2,1e-6));
        vec4 axis = POINT_AXIS_CONE[i];
        float cone = axis.w < 0.0 ? 1.0 :
            clamp((dot(axis.xyz,-dir)-axis.w) / max(0.001,1.0-axis.w),0.0,1.0);
        float ratio = d2 / (light.w*light.w);
        float window = 1.0 - ratio*ratio;
        vec3 energy = POINT_INTENSITY[i] * (cone*window*window / (d2+fastRadiusSq[i]));
        float facing = max(dot(n,dir),0.0);
        // Very broad diffuse return keeps nearby unlit faces readable.
        incident += energy * 0.035;
        if (facing <= 0.0 || cone <= 0.0) continue;
        float shadow = lampVisibility(i,delta,n,light.w);
        incident += energy * (facing*shadow);
        if (gloss > 0.001) {
            float highlight = max(dot(reflect(-dir,n),eye),0.0);
            reflected += energy * (pow(highlight,32.0)*shadow);
        }
    }
    for (int i = 0; i < fastGateCount; ++i) {
        vec3 delta = fastGate[i].xyz-p;
        float area = fastGate[i].w, d2 = dot(delta,delta);
        float atten = max(0.0,1.0-d2/(36.0*area));
        float facing = max(0.0,dot(n,delta))*inversesqrt(max(d2,1e-6));
        incident += fastGateLight[i] * (facing*atten*atten*area/(d2+area));
    }
    // Decouple player motion from cached static shadows. Contact falls off
    // smoothly when the avatar jumps or a floor is far below their feet.
    if (fastPlayer.w > 0.0 && n.y > 0.4) {
        vec3 d = p-fastPlayer.xyz;
        float contact = 1.0 - smoothstep(0.02,0.6,abs(d.y));
        float radial = dot(d.xz,d.xz)/(fastPlayer.w*fastPlayer.w);
        incident *= 1.0 - 0.46*contact*(1.0-smoothstep(0.15,4.0,radial));
    }
    vec3 linear = pow(color,vec3(2.2))*incident + gloss*(0.18+0.58*gloss)*reflected;
    vec3 mapped = (linear*(2.51*linear+0.03))/(linear*(2.43*linear+0.59)+0.14);
    vec3 result = pow(clamp(mapped,0.0,1.0),vec3(1.0/2.2));
    if (fastMirrorScale.x > 0.0 && gloss >= 0.79 &&
        dot(n,fastMirrorPlane.xyz) > 0.9999 && abs(dot(p,fastMirrorPlane.xyz)-fastMirrorPlane.w) < 0.005) {
        vec3 reflectedColor = textureLod(fastMirror,gl_FragCoord.xy*fastMirrorScale,0.0).rgb;
        result = mix(result,reflectedColor * mix(vec3(1),color,0.28),gloss);
    }
    return result;
}
