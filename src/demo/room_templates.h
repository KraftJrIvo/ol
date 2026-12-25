#pragma once

#include "engine/math.h"
#include <string>
#include <vector>

namespace ol {
struct DemoApp;

// Saved template indices are one-based. Index zero retains the blank-area
// floor. The caller supplies a fresh, empty dimension for other indices.
std::vector<std::string> room_template_names();
Vector3 room_template_spawn(u32 index);
bool room_template_apply(DemoApp& app, u32 dimension, u32 index);

enum class DemoTemplate : u32 { playground, cave, hills };
Vector3 demo_template_spawn(DemoTemplate kind);
void build_demo_template(DemoApp& app, u32 dimension, DemoTemplate kind);

} // namespace ol
