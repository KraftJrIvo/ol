#pragma once

#include "engine/render.h"

namespace ol {

int school_world_count();
const char* school_world_name(int index);
const char* school_world_title(int index);
Vector3 school_world_spawn(int index);
float school_world_spawn_yaw(int index);
void register_school_textures(RenderState* renderer);
void build_school_world(Dimension* dim, u32 dimension_id, int index);
void link_school_worlds(World* world, const u32* ids);

} // namespace ol
