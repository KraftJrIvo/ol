uniform int lightingMode; // 0 = path-tracer primary albedo, 1 = ambient only, 2 = cascades, 3 = Fast
uniform float ambient;
uniform float diffuseFill;
uniform vec3 skyTop;
uniform vec3 skyBottom;
uniform int panoramaId;
#include "content_texture.glsl"
#include "punctual_lights.glsl"
uniform int skySampleCount;
uniform vec3 skySamples[16];

out vec3 fragIrradiance;
out vec3 fragPosition;

void rasterLighting(vec3 position, vec3 normal) {
    fragPosition = position;
    if (lightingMode == 3) {
        fragIrradiance = normal;
        return;
    }
    fragIrradiance = vec3(-1.0);
    if (lightingMode == 0 || dot(normal, normal) < 0.5) return;
    if (lightingMode == 1) {
        fragIrradiance = vec3(ambient);
        return;
    }
    // Integrate the same sky and cosine directions as the close surface
    // solver. No distant BVH or per-pixel visibility queries are required.
    vec3 up = abs(normal.z) < 0.999 ? vec3(0,0,1) : vec3(0,1,0);
    vec3 tangent = normalize(cross(up, normal));
    vec3 direct = vec3(0);
    for (int i = 0; i < POINT_LIGHT_COUNT; ++i) {
        vec3 direction;
        float distance;
        direct += punctualSample(POINT_POSITION_RANGE[i], POINT_AXIS_CONE[i], POINT_INTENSITY[i], position, normal, direction, distance);
    }
    if (panoramaId >= 32) {
        vec3 light = vec3(0);
        mat3 basis = mat3(tangent, cross(normal, tangent), normal);
        for (int i = 0; i < skySampleCount; ++i)
            light += contentSkyLight(panoramaId, basis * skySamples[i], skyBottom, skyTop);
        fragIrradiance = light / float(skySampleCount) + vec3(ambient * 0.08 + diffuseFill) + direct;
        return;
    }
    vec3 basisY = vec3(tangent.y, cross(normal, tangent).y, normal.y);
    float visible = 0.0;
    float topWeight = 0.0;
    for (int i = 0; i < skySampleCount; ++i) {
        float y = dot(basisY, skySamples[i]);
        if (y > 0.0) {
            visible += 1.0;
            topWeight += sqrt(y);
        }
    }
    fragIrradiance = ((visible - topWeight) * skyBottom + topWeight * skyTop) /
        float(skySampleCount) + vec3(ambient * 0.08 + diffuseFill) + direct;
}
