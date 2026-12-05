#version 430

layout(location = 0) in vec3 triangleA;
layout(location = 1) in vec3 triangleB;
layout(location = 2) in vec3 triangleC;
layout(location = 3) in vec4 vertexColor;
layout(location = 4) in vec3 meshOrigin;
layout(location = 5) in vec3 axisX;
layout(location = 6) in vec3 axisY;
layout(location = 7) in vec3 axisZ;
layout(location = 8) in vec4 uvScale;
layout(location = 9) in vec3 gridPhase;
layout(location = 10) in vec2 authoredUV;
uniform mat4 mvp;
out vec4 fragColor;
out vec2 fragTexCoord;

#include "mesh_raster.glsl"

void main() {
    mat3 basis = mat3(axisX, axisY, axisZ);
    precise vec3 a = basis * triangleA;
    precise vec3 b = basis * triangleB;
    precise vec3 c = basis * triangleC;
    int corner = gl_VertexID % 3;
    vec3 local = corner == 0 ? a : (corner == 1 ? b : c);
    precise vec3 position = local + meshOrigin;
    vec3 crossProduct = cross(b - a, c - a);
    float lengthSquared = dot(crossProduct, crossProduct);
    vec3 n = lengthSquared > 1e-10 ? crossProduct * inversesqrt(lengthSquared) : vec3(0,1,0);
    vec3 magnitude = abs(n);
    bool top = magnitude.y >= magnitude.x && magnitude.y >= magnitude.z;
    bool side = magnitude.x >= magnitude.z;
    if (uvScale.z < 0.0) {
        fragTexCoord = authoredUV;
    } else if (uvScale.z > 0.0) {
        vec3 grid = (local + gridPhase) * uvScale.z;
        fragTexCoord = top ? grid.xz : (side ? grid.zy : grid.xy);
    } else {
        vec3 u = top ? vec3(1,0,0) : (side ? vec3(0,0,sign(n.x)) : vec3(-sign(n.z),0,0));
        vec3 v = top ? vec3(0,0,sign(n.y)) : vec3(0,-1,0);
        u = normalize(u - n * dot(u,n));
        v -= n * dot(v,n);
        v = normalize(v - u * dot(v,u));
        fragTexCoord = vec2(dot(local,u * uvScale.x), dot(local,v * uvScale.y)) + 0.5;
    }
    fragColor = vertexColor;
    rasterLighting(position, n * uvScale.w);
    gl_Position = mvp * vec4(position,1.0);
}
