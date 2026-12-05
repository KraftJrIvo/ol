#version 430
layout(location = 0) in vec3 vertexPosition;
uniform mat4 viewProjection;
uniform mat4 waterBasis;
uniform vec3 sourceOrigin;
uniform vec3 relativeOrigin;
uniform float time;
out vec3 surfacePosition;
out vec3 surfaceNormal;

vec3 wave(vec4 parameter, vec2 pos, inout vec3 tangent, inout vec3 binormal) {
    float k = 6.283185307 / parameter.w;
    vec2 d = normalize(parameter.xy);
    float phase = k * (dot(d, pos) - sqrt(9.8 / k) * time);
    float si = parameter.z * sin(phase);
    float co = parameter.z * cos(phase);
    tangent += normalize(vec3(1.0 - d.x*d.x*si, d.x*co, -d.x*d.y*si));
    binormal += normalize(vec3(-d.x*d.y*si, d.y*co, 1.0 - d.y*d.y*si));
    return vec3(d.x*co, si*0.25, d.y*co) / k;
}

void main() {
    vec2 world = (sourceOrigin + vertexPosition).xz;
    vec3 tangent = vec3(0), binormal = vec3(0);
    vec3 displacement = wave(vec4(0.5,0.5,0.15,3.0),world,tangent,binormal);
    displacement += wave(vec4(0.8,2.6,0.30,1.55),world,tangent,binormal);
    displacement += wave(vec4(1.5,0.8,0.25,0.9),world,tangent,binormal);
    surfaceNormal = normalize(mat3(waterBasis) * cross(binormal,tangent));
    surfacePosition = relativeOrigin + vertexPosition + mat3(waterBasis) * displacement;
    gl_Position = viewProjection * vec4(surfacePosition,1.0);
}
