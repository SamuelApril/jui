#pragma once

#include <algorithm>
#include <cstdint>

namespace jui {
// Canvas and form trees share their disclosure gutter and depth limit.
inline constexpr int treeIndentStep = 16;
inline int treeRowIndent(float width, uint32_t depth) noexcept {
    const auto maxDepth = uint32_t(std::max(0.f, width - 58.f) / treeIndentStep);
    return 4 + int(std::min(depth, maxDepth)) * treeIndentStep;
}
}
