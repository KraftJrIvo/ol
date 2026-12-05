#version 430
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;
out vec2 fragTexCoord;
out vec4 fragColor;
uniform mat4 mvp;

#include "mesh_raster.glsl"

void main() {
    fragTexCoord = vertexTexCoord;
    fragColor = vertexColor;
    rasterLighting(vertexPosition, vertexNormal);
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
