#include "Tabs.h"
#include <algorithm>

namespace jui {
const TabItem &tabItem(const Tree &tree, const Node &node, uint32_t index) noexcept {
    return tree.tabItems[node.options + index];
}

bool tabEnabled(const Tree &tree, const Node &node, uint32_t index) noexcept {
    return node.enabled && index < node.optionCount && !(tabItem(tree, node, index).flags & JUI_TAB_DISABLED);
}

bool tabClosable(const Tree &tree, const Node &node, uint32_t index) noexcept {
    return index < node.optionCount && tree.tabStrips[node.capacity].close &&
        (tabItem(tree, node, index).flags & JUI_TAB_CLOSABLE);
}

TabLayout tabLayout(const Tree &tree, const Node &node) noexcept {
    TabLayout layout{0, node.optionCount, node.box.width};
    float total = 0;
    for (uint32_t i = 0; i < node.optionCount; ++i) total += tabItem(tree, node, i).width;
    if (total <= node.box.width || !node.optionCount) return layout;
    if (!(tree.tabStrips[node.capacity].flags & JUI_TABS_OVERFLOW)) {
        layout.scale = node.box.width / total;
        return layout;
    }

    const auto overflow = std::min(node.box.width, tabOverflowWidth);
    layout.usable = node.box.width - overflow;
    layout.overflow = {node.box.x + layout.usable, node.paintY, overflow, node.box.height};
    // Keep the selected tab visible by walking left from it until the row is full.
    const auto active = node.value < node.optionCount ? node.value : 0;
    layout.first = active;
    float occupied = tabItem(tree, node, active).width;
    while (layout.first > 0 && occupied + tabItem(tree, node, layout.first - 1).width <= layout.usable)
        occupied += tabItem(tree, node, --layout.first).width;
    layout.end = active + 1;
    while (layout.end < node.optionCount && occupied + tabItem(tree, node, layout.end).width <= layout.usable)
        occupied += tabItem(tree, node, layout.end++).width;
    return layout;
}

Rect tabBounds(const Tree &tree, const Node &node, const TabLayout &layout, uint32_t index) noexcept {
    if (index < layout.first || index >= layout.end) return {};
    float left = 0;
    for (auto i = layout.first; i < index; ++i) left += tabItem(tree, node, i).width * layout.scale;
    return {node.box.x + left, node.paintY,
        std::max(0.f, std::min(tabItem(tree, node, index).width * layout.scale, layout.usable - left)), node.box.height};
}

Rect tabCloseBounds(Rect box) noexcept {
    if (box.width < 2 * tabCloseWidth) return {};
    return {box.x + box.width - tabCloseWidth, box.y, tabCloseWidth, box.height};
}

uint32_t tabAt(const Tree &tree, const Node &node, const TabLayout &layout, float x, float y) noexcept {
    if (!contains(node.clip, x, y) || x - node.box.x >= layout.usable) return none;
    float edge = node.box.x;
    for (auto i = layout.first; i < layout.end; ++i) {
        edge += tabItem(tree, node, i).width * layout.scale;
        if (x < edge) return i;
    }
    return none;
}
}
