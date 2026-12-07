#pragma once

#include <span>
#include <string_view>

namespace ol {
std::span<const unsigned char> embedded_asset(std::string_view path);
}
