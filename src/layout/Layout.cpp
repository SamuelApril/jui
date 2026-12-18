#include "Layout.h"
#include "core/Tabs.h"
#include <algorithm>
#include <cstring>
#include <cmath>

namespace jui {
Rect intersection(Rect a, Rect b) noexcept {
    const auto x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    return {x, y, std::max(0.f, std::min(a.x + a.width, b.x + b.width) - x),
                  std::max(0.f, std::min(a.y + a.height, b.y + b.height) - y)};
}

bool contains(Rect box, float x, float y) noexcept {
    return x >= box.x && x < box.x + box.width && y >= box.y && y < box.y + box.height;
}

namespace {
constexpr float scrollPreferredHeight = 280.f;

float heading(const Node &node) noexcept {
    return node.kind == Kind::section && node.length ? sectionHeader : 0.f;
}

Rect inset(Rect box, float padY, float padX) noexcept {
    const auto x = std::min(padX, box.width * .5f), y = std::min(padY, box.height * .5f);
    return {box.x + x, box.y + y, box.width - 2 * x, box.height - 2 * y};
}
// Text labels may carry their own padding (badges, chips).
bool paddedText(Kind kind) noexcept { return kind == Kind::text || kind == Kind::title || kind == Kind::code; }

Size measureNode(Tree &tree, Index id, Layout text) {
    auto &node = tree.nodes[id];
    if (!isGroup(node.kind)) {
        if (isList(node.kind)) { node.intrinsic = {240, 240}; return node.intrinsic; }
        if (node.kind == Kind::divider) {
            // Square so either orientation reads its thickness from intrinsic.
            const auto &divider = tree.dividers[node.capacity];
            const auto *split = divider.boundary ? splitGroup(tree, tree.nodes[node.parent]) : nullptr;
            const float thickness = split ? float(split->gap) : node.width > 0 ? node.width : dividerThickness;
            node.intrinsic = {thickness, thickness};
            node.naturalWidth = thickness;
            return node.intrinsic;
        }
        if (node.kind == Kind::slot) {
            node.intrinsic = {node.width, node.controlHeight}; // jui_draw sets both.
            const auto extent = tree.slots[node.capacity].size.extent;
            if (extent >= 0 && node.parent < tree.nodes.size()) {
                // Fixed slots also contribute to a window's preferred size.
                const auto flow = tree.nodes[node.parent].flow;
                if (flow == Flow::row) node.intrinsic.width = extent;
                else if (flow == Flow::column) node.intrinsic.height = extent;
            }
            node.naturalWidth = node.intrinsic.width;
            return node.intrinsic;
        }
        if (node.kind == Kind::tabs) {
            float width = 0;
            for (uint32_t i = 0; i < node.optionCount; ++i) {
                auto &tab = tree.tabItems[node.options + i];
                const auto label = text.measure(text.context, tree.text.c_str() + tab.label, tab.bytes, fontOf(node), 0);
                tab.labelWidth = label.width;
                auto detailFont = fontOf(node);
                detailFont.size = std::max(6.f, detailFont.size - 1);
                const auto detail = tab.detailBytes
                    ? text.measure(text.context, tree.text.c_str() + tab.detail, tab.detailBytes, detailFont, 0).width +
                        tabDetailGap : 0;
                const auto icons = (int(tab.iconBytes != 0) + int(tab.glyphBytes != 0)) * (tabIconSize + tabIconGap);
                tab.width = std::max(32.f, label.width + detail + icons + 2 * tabPadding +
                    (tabClosable(tree, node, i) ? tabCloseWidth : 0));
                width += tab.width;
            }
            const bool compact = tree.tabStrips[node.capacity].flags & JUI_TABS_COMPACT;
            node.intrinsic = {node.width ? node.width : width, node.controlHeight ? node.controlHeight : compact ? 28.f : tabHeight};
            return node.intrinsic;
        }
        if (node.kind == Kind::text && node.iconOnly && node.iconLength) {
            node.intrinsic = {node.width ? node.width : 16.f, 16};
            return node.intrinsic;
        }
        const bool choice = node.kind == Kind::choice;
        const auto label = choice ? std::string_view(tree.text.c_str() + node.value, node.valueLength) : tree.displayLabel(node);
        node.intrinsic = text.measure(text.context, label.data(), uint32_t(label.size()), fontOf(node), 0);
        node.optionsWidth = 0;
        if (choice && !node.capacity) {
            // Packed options follow one another, each ending in '\0'.
            auto at = node.options;
            for (uint32_t i = 0; i < node.optionCount && at < tree.text.size(); ++i) {
                const char *option = tree.text.c_str() + at;
                const auto bytes = uint32_t(std::strlen(option));
                node.optionsWidth = std::max(node.optionsWidth,
                    text.measure(text.context, option, bytes, fontOf(node), 0).width);
                at += bytes + 1;
            }
        }
        if (paddedText(node.kind)) {
            node.intrinsic.width += 2 * node.padX;
            node.intrinsic.height += 2 * node.padY;
        }
        if (node.kind == Kind::button) {
            node.intrinsic.width += 22;
            const bool option = node.options == Node::choiceOption;
            // A stylesheet height (compact toolbars) replaces the built-in minimum.
            node.intrinsic.height = node.controlHeight ? node.controlHeight : std::max(option ? 28.f : buttonHeight,
                                             node.intrinsic.height + (option ? 6.f : 10.f));
            // An icon takes a square of the button's text height before the label.
            if (node.iconLength) {
                const auto side = std::clamp(node.intrinsic.height - 10, 12.f, 20.f);
                node.intrinsic.width = node.iconOnly ? node.intrinsic.height : node.intrinsic.width + side + 6;
            }
        }
        if (node.kind == Kind::value) {
            node.intrinsic.width += 24;
            node.intrinsic.height = std::max(valueHeight, node.intrinsic.height + 12);
        }
        if (node.kind == Kind::checkbox) {
            node.intrinsic.width += checkboxLabelInset;
            node.intrinsic.height = std::max(checkboxMinimumHeight, node.intrinsic.height + 4);
        }
        // Fields and choices take a stylesheet height as buttons do above.
        if (node.controlHeight && node.kind != Kind::button) node.intrinsic.height = node.controlHeight;
        if (node.kind == Kind::input || node.kind == Kind::choice)
            node.intrinsic = {std::max(140.f, node.intrinsic.width + 2 * inputInset + (choice ? 18.f : 0.f)),
                              node.controlHeight ? node.controlHeight : node.multiline ? textAreaHeight : inputHeight};
    } else {
        uint32_t count = 0, column = 0;
        Size size{};
        float lineHeight = 0, cellWidth = 0;
        for (auto child = node.first; child != none; child = tree.nodes[child].next) {
            const auto item = measureNode(tree, child, text);
            if (node.flow == Flow::stack) {
                size.width = std::max(size.width, item.width);
                size.height = std::max(size.height, item.height);
            } else if (node.flow == Flow::row) {
                size.width += item.width + (count ? node.gap : 0);
                size.height = std::max(size.height, item.height);
            } else if (node.flow == Flow::grid) {
                const auto span = std::min(tree.nodes[child].span, node.columns);
                cellWidth = std::max(cellWidth, (item.width - (span - 1) * node.gap) / span);
                if (column + span > node.columns) {
                    size.height += lineHeight + node.gap;
                    lineHeight = 0;
                    column = 0;
                }
                column += span;
                lineHeight = std::max(lineHeight, item.height);
            } else {
                size.width = std::max(size.width, item.width);
                size.height += item.height + (count ? node.gap : 0);
            }
            ++count;
        }
        if (node.flow == Flow::grid && count) {
            const auto columns = float(node.columns);
            size.width = cellWidth * columns + (columns - 1) * node.gap;
            size.height += lineHeight;
        }
        if (heading(node)) {
            const auto title = text.measure(text.context, tree.label(node), node.length, fontOf(node), 0);
            size.width = std::max(size.width, title.width);
            size.height += heading(node);
        }
        if (node.kind == Kind::scroll) {
            size.width += scrollGutter;
            size.height = std::min(size.height, scrollPreferredHeight);
        }
        size.width += 2 * node.padX;
        size.height += 2 * node.padY;
        if (const auto *fixed = fixedExtent(tree, node); fixed && node.parent != none) {
            const auto flow = tree.nodes[node.parent].flow;
            if (flow == Flow::row) size.width = fixed->extent;
            else if (flow == Flow::column) size.height = fixed->extent;
        }
        node.intrinsic = size;
    }
    node.naturalWidth = node.intrinsic.width;
    if (node.width)
        node.intrinsic.width = node.width;
    return node.intrinsic;
}

float placeNode(Tree &tree, Index id, float x, float y, float width, bool fill, Layout text,
                float available = -1, bool stretchHeight = false);

// Mark fixed slots and the siblings sized by dividers. They are placed
// after intrinsic children and before the remaining space is shared.
bool markFixedTargets(Tree &tree, const Node &group) noexcept {
    bool any = false;
    for (auto child = group.first; child != none; child = tree.nodes[child].next) {
        auto &item = tree.nodes[child];
        const bool fixed = fixedExtent(tree, item) != nullptr;
        item.extent = fixed ? 0.f : -1.f;
        any |= fixed;
    }
    for (auto child = group.first; child != none; child = tree.nodes[child].next) {
        if (tree.nodes[child].kind != Kind::divider) continue;
        const auto target = dividerTarget(tree, child);
        if (target != none && tree.nodes[target].kind != Kind::divider) {
            tree.nodes[target].extent = 0;
            any = true;
        }
    }
    return any;
}

// Account for fixed slots first so dividers can reserve space for flexible
// siblings after the explicit slot extents have been assigned.
float assignFixedTargets(Tree &tree, const Node &group, float room) noexcept {
    float used = 0;
    for (auto child = group.first; child != none; child = tree.nodes[child].next) {
        auto &item = tree.nodes[child];
        const auto *size = fixedExtent(tree, item);
        if (!size) continue;
        item.extent = boundedExtent(size->extent, size->minimum, size->reserve, std::max(0.f, room - used));
        used += item.extent;
    }
    for (auto child = group.first; child != none; child = tree.nodes[child].next) {
        if (tree.nodes[child].kind != Kind::divider) continue;
        const auto target = dividerTarget(tree, child);
        if (target == none || tree.nodes[target].kind == Kind::divider) continue;
        auto &item = tree.nodes[target];
        if (fixedExtent(tree, item)) continue;
        item.extent = dividerExtent(tree.dividers[tree.nodes[child].capacity], std::max(0.f, room - used));
        used += item.extent;
    }
    return used;
}

void translateY(Tree &tree, Index id, float delta) noexcept {
    auto &node = tree.nodes[id];
    node.box.y += delta;
    for (auto child = node.first; child != none; child = tree.nodes[child].next)
        translateY(tree, child, delta);
}

float placeColumn(Tree &tree, const Node &group, float x, float y, float width, Layout text, float available) {
    float fixed = 0;
    unsigned count = 0, flexible = 0;
    const bool fixedTargets = markFixedTargets(tree, group);
    for (auto child = group.first; child != none; child = tree.nodes[child].next) {
        const auto &item = tree.nodes[child];
        if (item.extent >= 0) {} // Placed below, once the fixed items have taken their share.
        else if (available >= 0 && item.fill) ++flexible;
        else fixed += placeNode(tree, child, x, y + fixed + float(count) * group.gap, width, false, text);
        ++count;
    }
    const float gapHeight = count > 1 ? float(count - 1) * group.gap : 0.f;
    if (fixedTargets) {
        // Positions are settled by the pass below; only the sizes matter here.
        fixed += assignFixedTargets(tree, group, available >= 0 ? available - fixed - gapHeight : 1e9f);
        for (auto child = group.first; child != none; child = tree.nodes[child].next)
            if (tree.nodes[child].extent >= 0)
                placeNode(tree, child, x, y, width, true, text, tree.nodes[child].extent, true);
    }
    const float extra = std::max(0.f, available - fixed - gapHeight);
    const float offset = !flexible && group.alignEnd ? extra : 0.f;
    if (!flexible && !offset && !fixedTargets) return y + fixed + gapHeight;

    // Fixed children have already been laid out at their exact widths. Move
    // those boxes after distributing space, without remeasuring nested groups.
    const float share = flexible ? extra / flexible : 0.f;
    float bottom = y + offset;
    for (auto child = group.first; child != none; child = tree.nodes[child].next) {
        const auto &item = tree.nodes[child];
        if (child != group.first) bottom += group.gap;
        if (item.fill && item.extent < 0) {
            bottom += placeNode(tree, child, x, bottom, width, false, text, share, group.kind == Kind::container);
        } else {
            if (bottom != item.box.y) translateY(tree, child, bottom - item.box.y);
            bottom += item.box.height;
        }
    }
    return bottom;
}

// Weighted containers share placement and resize rules with native split
// controls. The gaps are ordinary focusable divider nodes.
float placeSplit(Tree &tree, const Node &group, const SplitGroup &split, float x, float y,
                 float width, float height, Layout text) {
    const bool row = group.flow == Flow::row;
    jui_split_layout(split.items, split.count, int(row ? width : height), split.gap);
    auto child = group.first;
    for (size_t i = 0; i < split.count; ++i) {
        const auto &item = split.items[i];
        if (i) {
            const auto &before = split.items[i - 1];
            const float start = float(before.offset + before.extent);
            const float gap = float(item.offset) - start;
            tree.nodes[child].box = row ? Rect{x + start, y, gap, height} : Rect{x, y + start, width, gap};
            child = tree.nodes[child].next;
        }
        const float offset = float(item.offset), extent = float(item.extent);
        placeNode(tree, child, x + (row ? offset : 0), y + (row ? 0 : offset),
                  row ? extent : width, true, text, row ? height : extent, true);
        child = tree.nodes[child].next;
    }
    return height;
}

// Clip and place children on logical coordinates. Grids share widths,
// while horizontal rows allocate available space among intrinsic widths.
float placeNode(Tree &tree, Index id, float x, float y, float width, bool fill, Layout text,
                float available, bool stretchHeight) {
    auto &node = tree.nodes[id];
    if ((node.width && (!node.fill || stretchHeight)) ||
        (!node.fill && !fill && !isGroup(node.kind) && node.kind != Kind::value && node.kind != Kind::input && node.kind != Kind::choice && !isList(node.kind)))
        width = std::min(width, node.intrinsic.width);
    if (node.kind == Kind::divider || node.kind == Kind::slot) {
        // Both span the cross axis. A divider across a column keeps its
        // thickness; everything else takes the height its parent assigns.
        const bool across = node.kind == Kind::divider && dividerHorizontal(tree, node);
        node.box = {x, y, std::max(0.f, width),
                    across ? node.intrinsic.height : available >= 0 ? available : node.intrinsic.height};
        return node.box.height;
    }
    node.box = {x, y, std::max(0.f, width), node.intrinsic.height};
    if (isList(node.kind)) {
        node.contentHeight = float(listModel(tree, node).count) * listModel(tree, node).row_height + listHeader(tree, node);
        if(listModel(tree,node).horizontal_scroll && listModel(tree,node).content_width>width-scrollGutter) node.contentHeight+=10;
        node.box.height = available >= 0 ? available : node.intrinsic.height;
        return node.box.height;
    }
    if (!isGroup(node.kind)) {
        node.wrapWidth = 0;
        const bool isCheckbox = node.kind == Kind::checkbox;
        const float usable = width - (isCheckbox ? checkboxLabelInset : 0) - (paddedText(node.kind) ? 2 * node.padX : 0);
        if ((node.kind == Kind::title || node.kind == Kind::text || isCheckbox) && node.length && usable >= 1 &&
            width < node.naturalWidth) {
            // Integral logical widths reuse wrapped runs across subpixel resizes.
            node.wrapWidth = float(int(usable));
            const auto size = text.measure(text.context, tree.label(node), node.length, fontOf(node), node.wrapWidth);
            node.box.height = isCheckbox ? std::max(checkboxMinimumHeight, size.height + 4) :
                size.height + (paddedText(node.kind) ? 2 * node.padY : 0);
        }
        if (stretchHeight && available >= 0) node.box.height = available;
        return node.box.height;
    }
    const auto paddingX = std::min(node.padX, width * .5f);
    const auto paddingY = available >= 0 ? std::min(node.padY, available * .5f) : node.padY;
    x += paddingX;
    width -= 2 * paddingX;
    const float contentTop = y + paddingY + heading(node);
    const float innerHeight = available >= 0 ? std::max(0.f, available - 2 * paddingY - heading(node)) : -1.f;
    float bottom = contentTop;
    if (const auto *split = splitGroup(tree, node)) {
        const float height = innerHeight >= 0 ? innerHeight : std::max(0.f, node.intrinsic.height - 2 * paddingY);
        bottom += placeSplit(tree, node, *split, x, contentTop, width, height, text);
    } else if (node.flow == Flow::row) {
        uint32_t count = 0, flexible = 0;
        float desired = 0, lineHeight = 0;
        const bool fixedTargets = markFixedTargets(tree, node);
        for (auto child = node.first; child != none; child = tree.nodes[child].next) {
            const auto &item = tree.nodes[child];
            if (item.extent >= 0) {} // Sized by assignFixedTargets below.
            else if (item.fill) ++flexible;
            else desired += item.intrinsic.width;
            ++count;
        }
        const float gap = count > 1 ? std::min(node.gap, width / float(count - 1)) : 0.f;
        const float usable = std::max(0.f, width - float(count ? count - 1 : 0) * gap);
        // Fixed targets consume the room left by intrinsic items.
        const float sized = fixedTargets ? assignFixedTargets(tree, node, usable - desired) : 0.f;
        const float room = std::max(0.f, usable - sized);
        const float scale = desired > room && desired > 0 ? room / desired : 1.f;
        desired += sized;
        if (node.alignEnd && !flexible)
            x += std::max(0.f, usable - desired);
        for (auto child = node.first; child != none; child = tree.nodes[child].next) {
            const auto &item = tree.nodes[child];
            const float cell = item.extent >= 0 ? item.extent :
                item.fill ? std::max(0.f, usable - desired) / flexible : item.intrinsic.width * scale;
            lineHeight = std::max(lineHeight, placeNode(tree, child, x, contentTop, cell, true, text, innerHeight));
            x += cell + gap;
        }
        // align-items: center/end places shorter items on the row's cross axis.
        if (node.items != Items::start) {
            for (auto child = node.first; child != none; child = tree.nodes[child].next) {
                const auto space = lineHeight - tree.nodes[child].box.height;
                if (space > 0) translateY(tree, child, node.items == Items::center ? std::floor(space * .5f) : space);
            }
        }
        bottom += lineHeight;
    } else if (node.flow == Flow::stack) {
        // Layers share the content box. Filled layers take all of it; others
        // keep their size and sit at the start, center or end on both axes.
        float lineHeight = innerHeight >= 0 ? innerHeight : 0;
        for (auto child = node.first; child != none; child = tree.nodes[child].next) {
            const auto &item = tree.nodes[child];
            const float cell = item.fill ? width : std::min(width, item.intrinsic.width);
            const float placed = placeNode(tree, child, x, contentTop, cell, item.fill, text,
                                           item.fill ? innerHeight : -1.f, item.fill && innerHeight >= 0);
            // Give a tall card bounded space so its filling body can scroll
            // while fixed actions stay inside the visible stack.
            const auto extent = !item.fill && innerHeight >= 0 && placed > innerHeight && item.kind == Kind::container
                ? placeNode(tree, child, x, contentTop, cell, false, text, innerHeight) : placed;
            lineHeight = std::max(lineHeight, extent);
        }
        for (auto child = node.first; child != none; child = tree.nodes[child].next) {
            auto &item = tree.nodes[child];
            if (item.fill || node.items == Items::start) continue;
            const float share = node.items == Items::center ? .5f : 1.f;
            const float dx = std::floor((width - item.box.width) * share), dy = std::floor((lineHeight - item.box.height) * share);
            translateY(tree, child, dy);
            const auto shiftX = [&](auto &&self, Index id) -> void {
                tree.nodes[id].box.x += dx;
                for (auto c = tree.nodes[id].first; c != none; c = tree.nodes[c].next) self(self, c);
            };
            if (dx > 0) shiftX(shiftX, child);
        }
        bottom += lineHeight;
    } else if (node.flow == Flow::grid) {
        const auto columns = float(node.columns);
        const float gap = node.columns > 1 ? std::min(node.gap, width / (columns - 1)) : 0.f;
        const float cell = std::max(0.f, (width - (columns - 1) * gap) / columns);
        uint32_t column = 0;
        float lineHeight = 0;
        for (auto child = node.first; child != none; child = tree.nodes[child].next) {
            const auto span = std::min(tree.nodes[child].span, node.columns);
            if (column + span > node.columns) {
                bottom += lineHeight + node.gap;
                lineHeight = 0;
                column = 0;
            }
            lineHeight = std::max(lineHeight, placeNode(tree, child,
                x + float(column) * (cell + gap), bottom, cell * span + gap * (span - 1), true, text));
            column += span;
        }
        bottom += lineHeight;
    } else if (node.kind == Kind::scroll) {
        const auto childWidth = std::max(0.f, width - scrollGutter);
        for (auto child = node.first; child != none; child = tree.nodes[child].next) {
            if (child != node.first)
                bottom += node.gap;
            bottom += placeNode(tree, child, x, bottom, childWidth, false, text);
        }
        node.contentHeight = bottom - y;
        // Wrapped labels are taller at their final width. Size an unassigned
        // viewport from that content while retaining the usual height cap.
        node.box.height = available >= 0 ? available : std::min(scrollPreferredHeight, node.contentHeight);
        return node.box.height;
    } else {
        bottom = placeColumn(tree, node, x, contentTop, width, text, innerHeight);
    }
    // A generic container occupies its assigned height, including when empty.
    node.box.height = node.kind == Kind::container && available >= 0 ? available : bottom - y + paddingY;
    return node.box.height;
}
}

Size measureTree(Tree &tree, Layout text) {
    if (tree.nodes.empty())
        return {tree.padding * 2, tree.padding * 2};
    const auto content = measureNode(tree, 0, text);
    return {content.width + tree.padding * 2, content.height + tree.padding * 2};
}

void placeTree(Tree &tree, Size available, Layout text) {
    if (!tree.nodes.empty()) {
        const auto padding = tree.padding;
        placeNode(tree, 0, padding, padding, std::max(0.f, available.width - padding * 2), true, text,
                  std::max(0.f, available.height - padding * 2));
        clipTree(tree, available);
    }
}

float scrollGrip(const Node &node) noexcept {
    return std::min(node.box.height, std::max(14.f, node.box.height * node.box.height / node.contentHeight));
}

void clipTree(Tree &tree, Size available) noexcept {
    if (tree.nodes.empty())
        return;
    // Keep layout in content coordinates. Scroll changes only the retained
    // paint and hit-test positions, and use the same clip for both.
    const auto clipNode = [&](auto &&self, Index index, float shift, Rect parent) -> void {
        auto &node = tree.nodes[index];
        auto box = node.box;
        box.y -= shift;
        node.clip = intersection(box, parent);
        if (node.kind == Kind::container) {
            parent = intersection(inset(box, node.padY, node.padX), node.clip);
        } else if (isViewport(node.kind)) {
            const float limit = std::max(0.f, node.contentHeight - node.box.height);
            const float scroll = node.scrollPosition && std::isfinite(*node.scrollPosition) ?
                *node.scrollPosition : node.scroll;
            node.scroll = std::clamp(scroll, 0.f, limit);
            if (node.scrollPosition)
                *node.scrollPosition = node.scroll;
            shift += node.scroll;
            auto viewport = box;
            viewport.width = std::max(0.f, box.width - scrollGutter);
            parent = intersection(viewport, node.clip);
        }
        node.paintY = box.y;
        for (auto child = node.first; child != none; child = tree.nodes[child].next)
            self(self, child, shift, parent);
    };
    clipNode(clipNode, 0, 0, {0, 0, available.width, available.height});
}

// Later items draw on top (stack layers), so the last hit wins.
Index hitControl(const Tree &tree, float x, float y) noexcept {
    for (Index i = Index(tree.nodes.size()); i-- > 1;) {
        const auto &node = tree.nodes[i];
        if (node.interactive() && contains(node.clip, x, y))
            return i;
    }
    return none;
}

Index nextControl(const Tree &tree, Index from, bool backwards) noexcept {
    const auto count = Index(tree.nodes.size());
    if (count <= 1)
        return none;
    if (from >= count)
        from = backwards ? 1 : 0;
    for (Index i = 0; i < count; ++i) {
        from = backwards ? (from ? from - 1 : count - 1) : (from + 1) % count;
        if (tree.nodes[from].interactive())
            return from;
    }
    return none;
}
}
