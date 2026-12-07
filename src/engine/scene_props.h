#pragma once

#include "engine/math.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <vector>

namespace ol {

// Save IDs and source scene indices refer to the authored catalogue. Physics and
// materials are read from the same definition when an instance enters another room.
struct SceneProp {
    int scene = 0;
    std::string path;
    float radius = .25f;
    float mass = 1.f;
    float friction = .5f;
    float bounce = 0.f;
    Color tint = WHITE;
};

inline std::vector<SceneProp> read_scene_props(std::istream& input) {
    std::vector<SceneProp> props;
    std::string tag;
    int version;
    if (!(input >> tag >> version) || tag != "OLPROPS" || version != 1) return {};
    for (int id; input >> id;) {
        SceneProp p;
        int r, g, b, a;
        if (!(input >> p.scene >> std::quoted(p.path) >> p.radius >> p.mass >> p.friction >> p.bounce >> r >>
              g >> b >> a) ||
            id != int(props.size()) || p.scene < 0 || p.path.empty() || !(p.radius > 0 && p.mass > 0) ||
            !std::isfinite(p.radius) || !std::isfinite(p.mass) || !(p.friction >= 0 && p.friction <= 1) ||
            !(p.bounce >= 0 && p.bounce <= 1) || std::min({r, g, b, a}) < 0 || std::max({r, g, b, a}) > 255)
            return {};
        p.tint = {u8(r), u8(g), u8(b), u8(a)};
        props.push_back(std::move(p));
    }
    return input.eof() ? props : std::vector<SceneProp>{};
}
} // namespace ol
