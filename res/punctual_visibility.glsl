vec3 localPunctual(vec3 position, vec3 normal, bool dynamicOnly, out float potential) {
    vec3 light = vec3(0.0);
    potential = 0.0;
    for (int i = 0; i < POINT_LIGHT_COUNT; ++i) {
        vec3 direction;
        float distance;
        vec3 value = punctualSample(POINT_POSITION_RANGE[i], POINT_AXIS_CONE[i], POINT_INTENSITY[i],
                                    position, normal, direction, distance);
        float weight = dot(value, vec3(0.2126, 0.7152, 0.0722));
        if (weight <= 0.0) continue;
        potential += weight;
        vec3 start = position + normal * (4.0 * EPS);
        float limit = max(EPS, distance - 4.0 * EPS);
        bool blocked = dynamicOnly ? bvhOccluded(start, direction, limit, true) : sceneOccluded(start, direction, limit);
        if (!blocked) light += value;
    }
    return light;
}
