#pragma once

#include "engine/portal.h"

namespace ol {
struct DemoApp;
struct RenderState;
void register_hub_signs(RenderState* renderer);
void build_hub_template(Dimension* dim, u32 id);
void build_portal_hub(DemoApp* app, float hills_floor);
} // namespace ol
