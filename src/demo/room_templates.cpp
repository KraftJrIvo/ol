#include "demo/room_templates.h"
#include "demo/demo.h"
#include "demo/hub.h"
#include "demo/school_worlds.h"
#include "demo/structure_x.h"

namespace ol {
namespace {
constexpr u32 hub = 1;
constexpr u32 structure = hub + 1;
constexpr u32 school = structure + std::tuple_size_v<decltype(DemoApp::structure_dimensions)>;
constexpr const char* native_names[] = {"Playground", "Cave", "Hills  9 x 9"};
u32 native_start() { return school + u32(school_world_count()); }
}

std::vector<std::string> room_template_names() {
    std::vector<std::string> result{"Hub"};
    for (u32 index = structure; index < school; ++index)
        result.push_back(std::string("SX  ") + structure_x_level_name(index - structure));
    for (int i = 0; i < school_world_count(); ++i)
        result.push_back(std::string("School  ") + school_world_title(i));
    for (const auto* name : native_names) result.emplace_back(name);
    return result;
}

Vector3 room_template_spawn(u32 index) {
    if (index == hub) return {0, .05f, 2};
    if (index >= native_start() && index - native_start() < std::size(native_names))
        return demo_template_spawn(DemoTemplate(index - native_start()));
    if (index >= school && index - school < u32(school_world_count())) return school_world_spawn(index - school);
    if (index >= structure && index < school) return structure_x_spawn(index - structure);
    return {0, .04f, 3};
}

bool room_template_apply(DemoApp& app, u32 dimension, u32 index) {
    auto* dim = world_get_dimension(&app.world, dimension);
    if (!dim) return false;
    if (index == 0) return true;
    if (index >= native_start() + std::size(native_names)) return false;
    if (dim->meshes.count || dim->sprites.count || dim->physics.boxes.count || !dim->portals.empty()) return false;

    // Build from embedded sources in the requested dimension. Never copy
    // the current session's players, transient handles or outgoing links.
    auto& renderer = app.renderer;
    const bool graphics = renderer.white_ready && IsWindowReady();
    if (index == hub) {
        if (graphics && !renderer.content_textures.contains(900)) register_hub_signs(&renderer);
        build_hub_template(dim, dimension);
    } else if (index < school) {
        if (graphics && !renderer.content_textures.contains(128)) register_structure_x_textures(&renderer);
        structure_x_build_template(dim, dimension, index - structure);
    } else if (index < native_start()) {
        if (graphics && !renderer.content_textures.contains(32)) register_school_textures(&renderer);
        build_school_world(dim, dimension, index - school);
    } else {
        build_demo_template(app, dimension, DemoTemplate(index - native_start()));
    }
    dim->portal_meshes_immutable = false;
    // Edits can extend a template beyond its original lighting volume.
    dim->fixed_lighting_radius_chunks = 0;
    return dim->meshes.count > 0;
}
} // namespace ol
