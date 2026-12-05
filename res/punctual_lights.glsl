uniform int POINT_LIGHT_COUNT;
uniform vec4 POINT_POSITION_RANGE[8];
uniform vec4 POINT_AXIS_CONE[8];
uniform vec3 POINT_INTENSITY[8];

// Finite-range inverse-square light. A negative cone cosine is omnidirectional.
vec3 punctualSample(vec4 positionRange, vec4 axisCone, vec3 intensity,
                   vec3 receiver, vec3 normal, out vec3 direction, out float distance) {
    vec3 delta = positionRange.xyz - receiver;
    distance = length(delta);
    direction = delta / max(distance, 0.0001);
    float d = distance / positionRange.w;
    float window = max(1.0 - d*d*d*d, 0.0);
    float cone = 1.0;
    if (axisCone.w >= 0.0)
        cone = clamp((dot(axisCone.xyz, -direction) - axisCone.w) / max(0.001, 1.0 - axisCone.w), 0.0, 1.0);
    return intensity * (max(dot(normal, direction), 0.0) * cone * window * window / max(0.04, distance * distance));
}
