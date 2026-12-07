#include "engine/assets.h"
#include "resource_tree.h"

namespace ol {
std::span<const unsigned char> embedded_asset(std::string_view path) {
    for (unsigned i = 0; i < g_resource_nodes_count; ++i) {
        const auto& file = g_resource_nodes[i];
        if (file.data && path == file.path && *file.len > 0)
            return {file.data, static_cast<size_t>(*file.len - 1)};
    }
    return {};
}
}
