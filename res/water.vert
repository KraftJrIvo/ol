#version 430
layout(location=0) in vec3 vertexPosition;
uniform mat4 viewProjection;
uniform mat4 waterBasis;
uniform vec3 relativeOrigin;
out vec2 waterPosition;
out vec3 surfacePosition;
void main() {
    vec3 offset = mat3(waterBasis) * vertexPosition;
    surfacePosition = relativeOrigin + offset;
    waterPosition = offset.xz;
    gl_Position = viewProjection * vec4(surfacePosition,1);
}
