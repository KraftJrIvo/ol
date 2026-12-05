#include "demo/demo.h"

namespace ol {
// The six source light nodes share the path "light". Their world transforms
// come from the same packed scene as the surfaces on which they cast shadows.
void structure_x_build_lights(DemoApp* app, Dimension* dim, int level) {
    struct Light {
        Color color;
        float energy, range, cone_degrees;
    };
    constexpr Light authored[] = {{{170, 195, 255, 255}, 2.5f, 98.25f, 13.f},
                                  {WHITE, 2.f, 98.25f, 18.33f},
                                  {{255, 244, 155, 255}, 3.607f, 6.f, 0.f},
                                  {{217, 125, 255, 255}, 180.585f, 98.25f, 33.93f},
                                  {WHITE, 1.f, 63.52f, 0.f},
                                  {WHITE, 1.f, 10.7907f, 0.f}};
    if (level < 0 || level >= static_cast<int>(std::size(authored)))
        return;
    const auto& src = authored[level];
    const Matrix m = structure_x_authored_transform(level, "light");
    const auto linear = [&](unsigned char c) { return std::pow(c / 255.f, 2.2f) * src.energy; };
    PunctualLight light{};
    light.position = make_world_pos(app->structure_dimensions[level], {m.m12, m.m13, m.m14}, dim->chunk_size_m);
    light.direction = safe_norm({-m.m8, -m.m9, -m.m10});
    light.intensity = {linear(src.color.r), linear(src.color.g), linear(src.color.b)};
    light.range = src.range;
    light.cone_cos = src.cone_degrees > 0 ? std::cos(src.cone_degrees * DEG2RAD) : -1.f;
    auto& slot = app->structure_x.rooms[level].light;
    if (slot < dim->punctual_lights.size()) {
        dim->punctual_lights[slot] = light;
    } else {
        slot = static_cast<u32>(dim->punctual_lights.size());
        dim->punctual_lights.push_back(light);
    }
    if (level == 3) dim->fog_end_m = 69.7f;
}
} // namespace ol
