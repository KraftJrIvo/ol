#version 430
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;
out vec2 detailUV;
out vec4 detailTint;
out vec2 fragTexCoord;
out vec3 fragPosition;
uniform mat4 mvp;

void main() {
    detailUV = vertexNormal.xy;
    detailTint = vertexColor;
    fragTexCoord = vertexTexCoord;
    fragPosition = vertexPosition;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
