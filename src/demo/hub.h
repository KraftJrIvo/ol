#pragma once

#include "engine/portal.h"

namespace ol {
struct DemoApp;
struct RenderState;
void register_hub_signs(RenderState* renderer);
void build_portal_hub(DemoApp* app, u32 playground_id, float hills_floor);
} // namespace ol
