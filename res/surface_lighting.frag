#version 430

const float PI = 3.14159265358979323846;
const float EPS = 0.002;
const float EMISSION_TRANSPORT_SCALE = 24.0;
const int MAX_LEVELS = 5;
const int MAX_INDIRECT_SAMPLES = 64;
const int MAX_SHADOW_SAMPLES = 16;
const int MAX_EMITTER_TRIANGLES = 256;

in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

struct SceneTriangle {
    vec4 a;
    vec4 b;
    vec4 c;
    vec4 albedoReflectivity;
    vec4 uvBC;
};
struct EmitterTriangle {
    vec4 aCdf;
    vec4 bWeight;
    vec4 cArea;
    vec4 emission;
    vec4 surfaceCenterArea;
    vec4 surfaceNormalMeta;
};
struct BvhNode { vec4 boundsMin; vec4 boundsMax; uvec4 meta; };
layout(std430, binding = 11) readonly buffer SceneTriangles { SceneTriangle sceneTriangles[]; };
layout(std430, binding = 12) readonly buffer EmitterTriangles {
    int emitterGroupEnd[MAX_EMITTER_TRIANGLES];
    EmitterTriangle emitterTriangles[];
};
layout(std430, binding = 13) readonly buffer BvhNodes { BvhNode bvhNodes[]; };
layout(std430, binding = 14) readonly buffer DynamicTriangles { SceneTriangle dynamicTriangles[]; };
layout(std430, binding = 15) readonly buffer DynamicBvhNodes { BvhNode dynamicBvhNodes[]; };

#include "content_texture.glsl"
#include "punctual_lights.glsl"
uniform sampler2D texture0;
// Fixed slots above raylib's per-draw samplers. Individual constant indices
// support hits on different materials in the same fragment invocation group.
layout(binding = 6) uniform sampler2D hitTextures[6];
uniform sampler2D texture1;
uniform sampler2D texture2;
uniform sampler2D texture3;
uniform int TRIANGLE_COUNT;
uniform int EMITTER_COUNT;
uniform int EMITTER_MESH_COUNT;
uniform int BVH_NODE_COUNT;
uniform int DYNAMIC_TRIANGLE_COUNT;
uniform int DYNAMIC_BVH_NODE_COUNT;
uniform float EMITTER_TOTAL_WEIGHT;
uniform int LEVEL_COUNT;
uniform int PROBE_COUNT_0;
uniform int ANGULAR_RES_0;
uniform int INDIRECT_SAMPLE_COUNT;
uniform int SHADOW_SAMPLE_COUNT;
uniform int FRAME_INDEX;
uniform int JITTER_ENABLED;
uniform int CORNER_MERGE_ENABLED;
uniform vec3 VOLUME_MIN;
uniform vec3 VOLUME_SIZE;
uniform vec3 LEVEL_VOLUME_MIN[MAX_LEVELS];
uniform vec3 SKY_TOP_RADIANCE;
uniform vec3 SKY_BOTTOM_RADIANCE;
uniform int SKY_TEXTURE_ID;
uniform float MAX_TRACE_DISTANCE;
uniform vec3 MESH_ORIGIN;
uniform vec3 SURFACE_NORMAL;
uniform vec3 SURFACE_TANGENT;
uniform vec3 SURFACE_BITANGENT;
uniform float SURFACE_PLANE;
uniform vec2 SURFACE_GRID_MIN;
uniform vec2 SURFACE_GRID_SIZE;
uniform vec4 MATERIAL_UV[2];
uniform float GRID_LOD;
uniform vec2 RESOLVE_TARGET_SIZE;
uniform float PIXELS_PER_METER;
uniform vec4 MATERIAL_TINT;
uniform vec3 MATERIAL_EMISSION;
uniform float MATERIAL_REFLECTIVITY;
uniform vec3 CAMERA_POSITION;
uniform float AMBIENT;
uniform float diffuseFill;
uniform float LIGHTING_WEIGHT;
uniform float TEMPORAL_BLEND;
uniform int DYNAMIC_SHADOW_ONLY;
uniform int HAS_PAINT;
uniform int SEPARATE_ALBEDO;
uniform vec3 PAINT_TANGENT;
uniform vec3 PAINT_BITANGENT;
uniform vec2 PAINT_GRID_MIN;
uniform vec2 PAINT_GRID_SIZE;

struct Hit {
    bool exists;
    bool frontFacing;
    float t;
    vec3 position;
    vec3 normal;
    vec3 albedo;
    float reflectivity;
    vec3 emission;
    vec2 uv;
    int textureId;
};

float hash13(vec3 p) {
    p=fract(p*0.1031);
    p+=dot(p,p.yzx+33.33);
    return fract((p.x+p.y)*p.z);
}

vec3 environmentRadiance(vec3 direction) {
    if (SKY_TEXTURE_ID >= 32) return contentSkyLight(SKY_TEXTURE_ID, direction, SKY_BOTTOM_RADIANCE, SKY_TOP_RADIANCE);
    if (direction.y<=0.0) return vec3(0.0);
    float height=sqrt(clamp(direction.y,0.0,1.0));
    return mix(SKY_BOTTOM_RADIANCE,SKY_TOP_RADIANCE,height);
}

vec3 inverseRayDirection(vec3 direction) {
    const float epsilon = 0.000001;
    vec3 signValue = mix(vec3(1.0), vec3(-1.0), lessThan(direction, vec3(0.0)));
    return signValue / max(abs(direction), vec3(epsilon));
}

bool intersectBoundsInv(
    vec3 origin, vec3 inverseDirection, vec3 boundsMin, vec3 boundsMax,
    float maximumDistance) {
    vec3 t0=(boundsMin-origin)*inverseDirection;
    vec3 t1=(boundsMax-origin)*inverseDirection;
    vec3 nearValues=min(t0,t1);
    vec3 farValues=max(t0,t1);
    float nearT=max(max(nearValues.x,nearValues.y),nearValues.z);
    float farT=min(min(farValues.x,farValues.y),farValues.z);
    return farT>=max(nearT,EPS) && nearT<maximumDistance;
}

bool intersectTriangle(vec3 origin, vec3 direction, SceneTriangle tri, float maximumDistance,
                       out float t, out vec3 normal, out bool frontFacing, out vec2 barycentric) {
    vec3 edge1 = tri.b.xyz - tri.a.xyz;
    vec3 edge2 = tri.c.xyz - tri.a.xyz;
    vec3 p = cross(direction, edge2);
    float determinant = dot(edge1, p);
    if (abs(determinant) < 0.000001) return false;
    float inverseDeterminant = 1.0 / determinant;
    vec3 s = origin - tri.a.xyz;
    float u = dot(s, p) * inverseDeterminant;
    if (u < -0.00001 || u > 1.00001) return false;
    vec3 q = cross(s, edge1);
    float v = dot(direction, q) * inverseDeterminant;
    if (v < -0.00001 || u + v > 1.00001) return false;
    t = dot(edge2, q) * inverseDeterminant;
    if (t <= EPS || t >= maximumDistance) return false;
    normal = normalize(cross(edge1, edge2));
    frontFacing = dot(normal,direction) < 0.0;
    if (!frontFacing) normal=-normal;
    barycentric = vec2(u, v);
    return true;
}

bool intersectsTriangleAny(
    vec3 origin, vec3 direction, SceneTriangle tri, float maximumDistance) {
    vec3 edge1=tri.b.xyz-tri.a.xyz;
    vec3 edge2=tri.c.xyz-tri.a.xyz;
    vec3 p=cross(direction,edge2);
    float determinant=dot(edge1,p);
    if (abs(determinant)<0.000001) return false;
    float inverseDeterminant=1.0/determinant;
    vec3 s=origin-tri.a.xyz;
    float u=dot(s,p)*inverseDeterminant;
    if (u<-0.00001 || u>1.00001) return false;
    vec3 q=cross(s,edge1);
    float v=dot(direction,q)*inverseDeterminant;
    if (v<-0.00001 || u+v>1.00001) return false;
    float t=dot(edge2,q)*inverseDeterminant;
    return t>EPS && t<maximumDistance;
}

void traceBvh(
    vec3 origin, vec3 direction, bool dynamicScene, inout Hit hit) {
    int nodeCount = dynamicScene ? DYNAMIC_BVH_NODE_COUNT : BVH_NODE_COUNT;
    int triangleLimit = dynamicScene ? DYNAMIC_TRIANGLE_COUNT : TRIANGLE_COUNT;
    if (nodeCount<=0 || triangleLimit<=0) return;
    nodeCount=min(nodeCount,dynamicScene?dynamicBvhNodes.length():bvhNodes.length());
    triangleLimit=min(triangleLimit,dynamicScene?dynamicTriangles.length():sceneTriangles.length());
    vec3 inverseDirection = inverseRayDirection(direction);
    for (int nodeIndex = 0; nodeIndex < nodeCount;) {
        BvhNode node;
        if (dynamicScene) node = dynamicBvhNodes[nodeIndex];
        else node = bvhNodes[nodeIndex];
        ++nodeIndex;
        int triangleCount = int(node.meta.w);
        if (!intersectBoundsInv(origin, inverseDirection, node.boundsMin.xyz, node.boundsMax.xyz, hit.t)) {
            if (triangleCount == 0) {
                int escape=int(node.meta.z);
                if (escape<nodeIndex || escape>nodeCount) break;
                nodeIndex=escape;
            }
            continue;
        }
        if (triangleCount==0) continue;
        int first = int(node.meta.z);
        if (first<0 || first>triangleLimit || triangleCount<0 || triangleCount>triangleLimit-first) break;
        for (int localIndex = 0; localIndex < triangleCount; ++localIndex) {
            int triangleIndex = first + localIndex;
            if (triangleIndex < 0 || triangleIndex >= triangleLimit) continue;
            float candidateT;
            vec3 candidateNormal;
            bool candidateFrontFacing;
            SceneTriangle tri;
            if (dynamicScene) tri = dynamicTriangles[triangleIndex];
            else tri = sceneTriangles[triangleIndex];
            vec2 barycentric;
            if (!intersectTriangle(
                    origin,direction,tri,hit.t,candidateT,candidateNormal,candidateFrontFacing,barycentric)) continue;
            hit.exists = true;
            hit.t = candidateT;
            hit.position = origin + direction*candidateT;
            hit.normal = candidateNormal;
            hit.frontFacing = candidateFrontFacing;
            hit.albedo = tri.albedoReflectivity.rgb;
            hit.reflectivity = tri.albedoReflectivity.a;
            vec2 uvA = vec2(tri.a.w, tri.b.w);
            hit.uv = uvA + barycentric.x * (tri.uvBC.xy - uvA)
                         + barycentric.y * (tri.uvBC.zw - uvA);
            hit.textureId = int(tri.c.w);
        }
    }
}

bool bvhOccluded(
    vec3 origin, vec3 direction, float maximumDistance, bool dynamicScene) {
    int nodeCount=dynamicScene ? DYNAMIC_BVH_NODE_COUNT : BVH_NODE_COUNT;
    int triangleLimit=dynamicScene ? DYNAMIC_TRIANGLE_COUNT : TRIANGLE_COUNT;
    if (nodeCount<=0 || triangleLimit<=0) return false;
    nodeCount=min(nodeCount,dynamicScene?dynamicBvhNodes.length():bvhNodes.length());
    triangleLimit=min(triangleLimit,dynamicScene?dynamicTriangles.length():sceneTriangles.length());
    vec3 inverseDirection = inverseRayDirection(direction);
    for (int nodeIndex = 0; nodeIndex < nodeCount;) {
        BvhNode node;
        if (dynamicScene) node = dynamicBvhNodes[nodeIndex];
        else node = bvhNodes[nodeIndex];
        ++nodeIndex;
        int triangleCount = int(node.meta.w);
        if (!intersectBoundsInv(origin, inverseDirection, node.boundsMin.xyz, node.boundsMax.xyz, maximumDistance)) {
            if (triangleCount == 0) {
                int escape=int(node.meta.z);
                if (escape<nodeIndex || escape>nodeCount) break;
                nodeIndex=escape;
            }
            continue;
        }
        if (triangleCount==0) continue;
        int first=int(node.meta.z);
        if (first<0 || first>triangleLimit || triangleCount<0 || triangleCount>triangleLimit-first) break;
        for (int localIndex=0;localIndex<triangleCount;++localIndex) {
            int triangleIndex=first+localIndex;
            if (triangleIndex<0 || triangleIndex>=triangleLimit) continue;
            SceneTriangle tri;
            if (dynamicScene) tri=dynamicTriangles[triangleIndex];
            else tri=sceneTriangles[triangleIndex];
            if (intersectsTriangleAny(
                    origin,direction,tri,maximumDistance)) return true;
        }
    }
    return false;
}

#define PORTAL_LIGHTFIELD
#include "portal_transport.glsl"

bool sceneOccluded(vec3 origin, vec3 direction, float maximumDistance) {
    if (portalBlocks(origin,direction,maximumDistance)) return true;
    return bvhOccluded(origin,direction,maximumDistance,false) ||
           bvhOccluded(origin,direction,maximumDistance,true);
}

void traceEmitterTriangles(vec3 origin, vec3 direction, inout Hit hit) {
    for (int emitterIndex=0;emitterIndex<MAX_EMITTER_TRIANGLES;++emitterIndex) {
        if (emitterIndex>=EMITTER_COUNT || emitterIndex>=emitterTriangles.length()) break;
        EmitterTriangle emitter=emitterTriangles[emitterIndex];
        SceneTriangle tri;
        tri.a=vec4(emitter.aCdf.xyz,0.0);
        tri.b=vec4(emitter.bWeight.xyz,0.0);
        tri.c=vec4(emitter.cArea.xyz,0.0);
        tri.albedoReflectivity=vec4(1.0,1.0,1.0,0.0);
        tri.uvBC=vec4(0.0);
        float candidateT;
        vec3 candidateNormal;
        bool candidateFrontFacing;
        vec2 barycentric;
        if (!intersectTriangle(
                origin,direction,tri,hit.t,
                candidateT,candidateNormal,candidateFrontFacing,barycentric)) continue;
        hit.exists=true;
        hit.t=candidateT;
        hit.position=origin+direction*candidateT;
        hit.normal=candidateNormal;
        hit.frontFacing=candidateFrontFacing;
        hit.albedo=vec3(1.0);
        hit.reflectivity=0.0;
        hit.emission=emitter.emission.rgb;
        hit.textureId=0;
    }
}

Hit traceSceneMode(
    vec3 origin, vec3 direction, float maximumDistance, bool skipEmissive) {
    Hit hit;
    hit.exists = false;
    hit.frontFacing = true;
    hit.t = maximumDistance;
    hit.position = vec3(0.0);
    hit.normal = vec3(0.0, 1.0, 0.0);
    hit.albedo = vec3(0.0);
    hit.reflectivity = 0.0;
    hit.emission = vec3(0.0);
    hit.textureId = 0;
    hit.uv = vec2(0.0);
    traceBvh(origin, direction, false, hit);
    traceBvh(origin, direction, true, hit);
    if (!skipEmissive) traceEmitterTriangles(origin,direction,hit);
    // Sample only the closest hit. Visibility rays never fetch albedo.
    vec3 texel = vec3(1.0);
    switch (hit.textureId) {
        case 1: texel = textureLod(hitTextures[0], hit.uv, 0.0).rgb; break;
        case 2: texel = textureLod(hitTextures[1], hit.uv, 0.0).rgb; break;
        case 3: texel = textureLod(hitTextures[2], hit.uv, 0.0).rgb; break;
        case 4: texel = textureLod(hitTextures[3], hit.uv, 0.0).rgb; break;
        case 5: texel = textureLod(hitTextures[4], hit.uv, 0.0).rgb; break;
        default: if (hit.textureId >= 32) texel = contentAlbedo(hit.textureId, hit.uv); break;
        case 6: texel = textureLod(hitTextures[5], hit.uv, 0.0).rgb; break;
    }
    hit.albedo *= pow(texel, vec3(2.2));
    return hit;
}

Hit traceScene(vec3 origin, vec3 direction, float maximumDistance) {
    return traceSceneMode(origin,direction,maximumDistance,false);
}

Hit traceOccluders(vec3 origin, vec3 direction, float maximumDistance) {
    return traceSceneMode(origin,direction,maximumDistance,true);
}

// The probe stores directions over the whole square in octahedral coordinates.
vec2 signNonZero(vec2 value) {
    return mix(vec2(-1.0), vec2(1.0), greaterThanEqual(value, vec2(0.0)));
}

vec2 directionToProbeUv(vec3 direction) {
    vec2 p = direction.xz / dot(abs(direction), vec3(1.0));
    if (direction.y < 0.0) p = (1.0 - abs(p.yx)) * signNonZero(p);
    return p * 0.5 + 0.5;
}

vec4 sampleProbe(int level, vec3 probe, vec2 uv) {
    int count = PROBE_COUNT_0 >> level;
    int size = ANGULAR_RES_0 << level;
    // Level zero occupies the left column. Stack the smaller levels on the right.
    ivec2 tile = ivec2(int(probe.x), int(probe.z) * count + int(probe.y)) * (size + 2);
    if (level > 0) {
        tile.x += (ANGULAR_RES_0 + 2) * PROBE_COUNT_0;
        // Sum the preceding level heights (ANGULAR_RES_0 * PROBE_COUNT_0 + 2 * n) * n
        // for n = PROBE_COUNT_0 / 2, / 4, ... through 2 * count.
        tile.y += ANGULAR_RES_0 * PROBE_COUNT_0 * (PROBE_COUNT_0 - 2 * count)
                + 2 * (PROBE_COUNT_0 * PROBE_COUNT_0 - 4 * count * count) / 3;
    }
    vec2 pixel = vec2(tile) + 1.0 + uv * float(size);
    return textureLod(texture1, pixel / vec2(textureSize(texture1, 0)), 0.0);
}

vec4 interpolateLevel(int level, vec3 position, vec3 normal, vec2 uv) {
    int probeCount=max(1,PROBE_COUNT_0>>level);
    vec3 spacing=VOLUME_SIZE/float(probeCount);
    vec3 levelMin=LEVEL_VOLUME_MIN[level];
    if (probeCount == 1) {
        float facing = dot(levelMin + 0.5 * spacing - position, normal);
        float weight = smoothstep(-0.15 * length(spacing), 0.35 * length(spacing), facing);
        return weight > 0.00001 ? sampleProbe(level, vec3(0.0), uv) : vec4(0.0);
    }
    vec3 coordinate=(position-levelMin)/spacing-0.5;
    vec3 base=floor(coordinate);
    vec3 fraction=fract(coordinate);
    vec4 value=vec4(0.0);
    float weightSum=0.0;
    for (int z=0;z<2;++z) for (int y=0;y<2;++y) for (int x=0;x<2;++x) {
        vec3 corner=vec3(x,y,z);
        vec3 probe=clamp(base+corner,vec3(0.0),vec3(float(probeCount-1)));
        vec3 weights=mix(vec3(1.0)-fraction,fraction,corner);
        float weight=weights.x*weights.y*weights.z;
        vec3 probePosition=levelMin+(probe+0.5)*spacing;
        weight*=smoothstep(-0.15*length(spacing),0.35*length(spacing),
                           dot(probePosition-position,normal));
        value+=sampleProbe(level,probe,uv)*weight;
        weightSum+=weight;
    }
    return weightSum>0.00001 ? value/weightSum : vec4(0.0);
}

float cascadeCoverage(vec3 position) {
    vec3 edgeDistance=min(position-VOLUME_MIN,VOLUME_MIN+VOLUME_SIZE-position);
    float nearestEdge=min(edgeDistance.x,min(edgeDistance.y,edgeDistance.z));
    if (nearestEdge<=0.0) return 0.0;
    float fadeWidth=max(0.001,length(VOLUME_SIZE/float(PROBE_COUNT_0)));
    return smoothstep(0.0,fadeWidth,nearestEdge);
}

vec3 sampleCascade(vec3 position, vec3 normal, vec2 uv) {
    vec3 radiance=vec3(0.0);
    float opacity=0.0;
    for (int level=0;level<MAX_LEVELS;++level) {
        if (level>=LEVEL_COUNT) break;
        vec4 segment=interpolateLevel(level,position,normal,uv);
        radiance+=(1.0-opacity)*segment.rgb;
        opacity+=(1.0-opacity)*segment.a;
        if (opacity>0.999) break;
    }
    // Probe origins are snapped in world space, so samples in the overlap of
    // adjacent anchor volumes are identical.  Applying an anchor-relative
    // volume-edge weight here made those identical samples jump when the
    // active chunk changed.  Distance decay belongs to presentation; the
    // camera-independent surface cache keeps the probe result itself.
    return radiance;
}

vec3 sampleCascadeCornerMerged(vec3 position, vec3 normal, vec2 uv) {
    vec3 spacing=VOLUME_SIZE/float(PROBE_COUNT_0);
    vec3 levelMin=LEVEL_VOLUME_MIN[0];
    vec3 coordinate=(position-levelMin)/spacing-0.5;
    vec3 base=floor(coordinate);
    vec3 fraction=fract(coordinate);
    vec3 weighted=vec3(0.0);
    float weightSum=0.0;
    for (int z=0;z<2;++z) for (int y=0;y<2;++y) for (int x=0;x<2;++x) {
        vec3 corner=vec3(x,y,z);
        vec3 probe=clamp(base+corner,vec3(0.0),vec3(float(PROBE_COUNT_0-1)));
        vec3 weights=mix(vec3(1.0)-fraction,fraction,corner);
        float weight=weights.x*weights.y*weights.z;
        vec3 probePosition=levelMin+(probe+0.5)*spacing;
        weight*=smoothstep(-0.15*length(spacing),0.35*length(spacing),
                           dot(probePosition-position,normal));
        vec4 nearSegment=sampleProbe(0,probe,uv);
        vec3 radiance=nearSegment.rgb;
        float opacity=nearSegment.a;
        for (int level=1;level<MAX_LEVELS;++level) {
            if (level>=LEVEL_COUNT || opacity>0.999) break;
            vec4 farSegment=interpolateLevel(level,probePosition,normal,uv);
            radiance+=(1.0-opacity)*farSegment.rgb;
            opacity+=(1.0-opacity)*farSegment.a;
        }
        weighted+=radiance*weight;
        weightSum+=weight;
    }
    return weightSum>0.00001 ? weighted/weightSum : sampleCascade(position,normal,uv);
}

void buildBasis(vec3 normal, out vec3 tangent, out vec3 bitangent) {
    vec3 up=abs(normal.z)<0.999 ? vec3(0,0,1) : vec3(0,1,0);
    tangent=normalize(cross(up,normal));
    bitangent=cross(normal,tangent);
}

vec3 cosineHemisphere(vec2 u) {
    float radius=sqrt(u.x);
    float angle=2.0*PI*u.y;
    return vec3(radius*cos(angle),radius*sin(angle),sqrt(max(0.0,1.0-u.x)));
}

#include "finite_emitters.glsl"

vec3 sampleSky(vec3 position, vec3 normal) {
    const float golden=0.61803398875;
    vec3 tangent,bitangent;
    buildBasis(normal,tangent,bitangent);
    int count=clamp(SHADOW_SAMPLE_COUNT,1,MAX_SHADOW_SAMPLES);
    vec3 result=vec3(0.0);
    for (int i=0;i<MAX_SHADOW_SAMPLES;++i) {
        if (i>=count) break;
        vec2 xi=vec2((float(i)+0.5)/float(count),fract((float(i)+0.5)*golden));
        if (JITTER_ENABLED!=0) xi=fract(xi+hash13(position.zyx+float(FRAME_INDEX+i)));
        vec3 local=cosineHemisphere(xi);
        vec3 direction=normalize(tangent*local.x+bitangent*local.y+normal*local.z);
        if (SKY_TEXTURE_ID < 32 && direction.y<=0.0) continue;
        if (!sceneOccluded(
                position+normal*(4.0*EPS),direction,MAX_TRACE_DISTANCE)) {
            result+=environmentRadiance(direction);
        }
    }
    return result/float(count);
}

#include "punctual_visibility.glsl"

vec3 directIrradiance(vec3 position, vec3 normal) {
    float potential;
    return vec3(diffuseFill)+localPunctual(position,normal,false,potential)+sampleFiniteEmitters(position,normal)+sampleSky(position,normal)+portalIrradiance(position,normal);
}

vec3 indirectIrradiance(vec3 position, vec3 normal) {
    const float golden=0.61803398875;
    vec3 tangent,bitangent;
    buildBasis(normal,tangent,bitangent);
    vec3 result=vec3(0.0);
    int count=clamp(INDIRECT_SAMPLE_COUNT,1,MAX_INDIRECT_SAMPLES);
    for (int i=0;i<MAX_INDIRECT_SAMPLES;++i) {
        if (i>=count) break;
        vec2 xi=vec2((float(i)+0.5)/float(count),fract((float(i)+0.5)*golden));
        if (JITTER_ENABLED!=0) xi=fract(xi+hash13(position.zyx+float(FRAME_INDEX+i)));
        vec3 local=cosineHemisphere(xi);
        vec3 direction=normalize(tangent*local.x+bitangent*local.y+normal*local.z);
        vec3 samplePosition=position+normal*(4.0*EPS);
        vec2 uv = directionToProbeUv(direction);
        result+=CORNER_MERGE_ENABLED!=0
            ? sampleCascadeCornerMerged(samplePosition,normal,uv)
            : sampleCascade(samplePosition,normal,uv);
    }
    return result/float(count);
}

vec3 shadeDiffuse(Hit hit) {
    vec3 irradiance=directIrradiance(hit.position,hit.normal)+
                    indirectIrradiance(hit.position,hit.normal)+vec3(AMBIENT*0.08);
    return hit.albedo*irradiance;
}

vec3 tracePath(vec3 origin, vec3 direction) {
    // Match Trivox's realtime camera path: deterministic specular transport,
    // followed by the regular direct + RC diffuse resolve at the first
    // non-mirror hit.  The old five-bounce hashed cosine walk ran even when
    // jitter was disabled, creating stable firefly pixels and multiplying the
    // cost of every reflective world texel.
    vec3 throughput=vec3(1.0);
    for (int depth=0;depth<3;++depth) {
        Hit hit=traceScene(origin,direction,MAX_TRACE_DISTANCE);
        vec3 remote;
        if(portalIncoming(origin,direction,hit.exists?hit.t:MAX_TRACE_DISTANCE,0.5,remote)) return throughput*remote;
        if (!hit.exists) {
            return throughput*environmentRadiance(direction);
        }
        if (!hit.frontFacing) return vec3(0.0);
        if (length(hit.emission)>0.0001) {
            return throughput*hit.emission*EMISSION_TRANSPORT_SCALE;
        }
        if (hit.reflectivity>0.5) {
            throughput*=hit.albedo*hit.reflectivity;
            direction=normalize(reflect(direction,hit.normal));
            origin=hit.position+hit.normal*(4.0*EPS);
            continue;
        }
        return throughput*shadeDiffuse(hit);
    }
    return vec3(0.0);
}

vec3 acesFilm(vec3 color) {
    return clamp((color*(2.51*color+0.03))/(color*(2.43*color+0.59)+0.14),0.0,1.0);
}

ivec2 wrappedTexel(vec2 uv, ivec2 size) {
    ivec2 pixel=ivec2(floor(uv*vec2(size)));
    return ivec2((pixel.x%size.x+size.x)%size.x,(pixel.y%size.y+size.y)%size.y);
}

bool dynamicOccluded(vec3 origin, vec3 direction, float maximumDistance) {
    return bvhOccluded(origin, direction, maximumDistance, true);
}

float dynamicLightVisibility(vec3 position, vec3 normal) {
    const float golden=0.61803398875;
    vec3 tangent,bitangent;
    buildBasis(normal,tangent,bitangent);
    float potential=0.0;
    float visible=0.0;
    int skyCount=clamp(SHADOW_SAMPLE_COUNT,1,MAX_SHADOW_SAMPLES);
    for (int i=0;i<MAX_SHADOW_SAMPLES;++i) {
        if (i>=skyCount) break;
        vec2 xi=vec2((float(i)+0.5)/float(skyCount),fract((float(i)+0.5)*golden));
        vec3 local=cosineHemisphere(xi);
        vec3 direction=normalize(tangent*local.x+bitangent*local.y+normal*local.z);
        if (SKY_TEXTURE_ID < 32 && direction.y<=0.0) continue;
        float weight=max(dot(environmentRadiance(direction),vec3(0.2126,0.7152,0.0722)),0.0001)/
                     float(skyCount);
        potential+=weight;
        if (!dynamicOccluded(position+normal*(4.0*EPS),direction,MAX_TRACE_DISTANCE)) visible+=weight;
    }
    float finitePotential;
    vec3 finiteVisible=finiteEmitterLighting(position,normal,true,finitePotential);
    float punctualPotential;
    vec3 pointVisible=localPunctual(position,normal,true,punctualPotential);
    potential+=punctualPotential;
    visible+=dot(pointVisible,vec3(0.2126,0.7152,0.0722));
    potential+=finitePotential;
    visible+=dot(finiteVisible,vec3(0.2126,0.7152,0.0722));
    return potential>0.000001 ? clamp(visible/potential,0.0,1.0) : 1.0;
}

void main() {
    vec2 surfaceUv=gl_FragCoord.xy/max(RESOLVE_TARGET_SIZE,vec2(1.0));
    vec2 grid=SURFACE_GRID_MIN+surfaceUv*SURFACE_GRID_SIZE;
    vec3 local=SURFACE_TANGENT*(grid.x/PIXELS_PER_METER)+
               SURFACE_BITANGENT*(grid.y/PIXELS_PER_METER)+SURFACE_NORMAL*SURFACE_PLANE;
    vec3 position=MESH_ORIGIN+local;
    if (DYNAMIC_SHADOW_ONLY!=0) {
        float visibility=dynamicLightVisibility(position,SURFACE_NORMAL);
        float multiplier=mix(0.40,1.0,visibility);
        finalColor=vec4(multiplier,multiplier,multiplier,1.0);
        return;
    }
    ivec2 baseSize=textureSize(texture0,0);
    vec4 localPoint = vec4(local, 1.0);
    vec2 baseUv = vec2(dot(MATERIAL_UV[0], localPoint), dot(MATERIAL_UV[1], localPoint));
    vec4 baseSample = GRID_LOD > 0.0 ? textureLod(texture0, baseUv, GRID_LOD)
                                    : texelFetch(texture0, wrappedTexel(baseUv, baseSize), 0);
    if (SEPARATE_ALBEDO == 0 && baseSample.a < 0.5) { finalColor = vec4(0); return; }
    vec3 base=pow(max(baseSample.rgb*MATERIAL_TINT.rgb,vec3(0.0)),vec3(2.2));
    if (SEPARATE_ALBEDO != 0) base=vec3(1.0);
    if (HAS_PAINT!=0 && SEPARATE_ALBEDO==0) {
        vec2 paintGrid=vec2(dot(local,PAINT_TANGENT),dot(local,PAINT_BITANGENT))*PIXELS_PER_METER;
        vec2 paintUv=(paintGrid-PAINT_GRID_MIN)/PAINT_GRID_SIZE;
        ivec2 paintSize=textureSize(texture2,0);
        ivec2 paintPixel=ivec2(floor(paintUv*vec2(paintSize)));
        if (all(greaterThanEqual(paintPixel,ivec2(0))) && all(lessThan(paintPixel,paintSize))) {
            vec2 footprint=SURFACE_GRID_SIZE/RESOLVE_TARGET_SIZE;
            float paintLod=log2(max(footprint.x,footprint.y));
            vec4 paint=paintLod>0.0 ? textureLod(texture2,paintUv,paintLod)
                                    : texelFetch(texture2,paintPixel,0);
            if (paint.a>0.0) base=mix(base,pow(max(paint.rgb/paint.a,vec3(0.0)),vec3(2.2)),paint.a);
        }
    }

    vec3 linearColor;
    if (length(MATERIAL_EMISSION)>0.0001) {
        linearColor=MATERIAL_EMISSION*EMISSION_TRANSPORT_SCALE;
    } else {
        vec3 irradiance=directIrradiance(position,SURFACE_NORMAL)+
                        indirectIrradiance(position,SURFACE_NORMAL)+vec3(AMBIENT*0.08);
        vec3 diffuse=base*irradiance;
        if (MATERIAL_REFLECTIVITY>0.001) {
            vec3 incoming=normalize(position-CAMERA_POSITION);
            vec3 reflected=normalize(reflect(incoming,SURFACE_NORMAL));
            vec3 reflectedColor=tracePath(position+SURFACE_NORMAL*(4.0*EPS),reflected);
            linearColor=mix(diffuse,reflectedColor,clamp(MATERIAL_REFLECTIVITY,0.0,1.0));
        } else {
            linearColor=diffuse;
        }
    }
    vec3 ambientBase=base*AMBIENT;
    linearColor=mix(ambientBase,linearColor,LIGHTING_WEIGHT);
    vec3 resolved=pow(acesFilm(max(linearColor,vec3(0.0))),vec3(1.0/2.2));
    if (SEPARATE_ALBEDO != 0) resolved=linearColor/(vec3(1.0)+linearColor);
    if (TEMPORAL_BLEND > 0.0) {
        vec3 previous = texelFetch(texture3, ivec2(gl_FragCoord.xy), 0).rgb;
        resolved = mix(resolved, previous, TEMPORAL_BLEND);
    }
    finalColor=vec4(resolved,1.0);
}
