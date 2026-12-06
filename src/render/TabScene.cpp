#include "Scene.h"
#include "layout/core/Tabs.h"
#include <algorithm>

namespace jui {
JgeStatus Scene::tabStrip(const Tree &tree, Index index) {
    const auto &node = tree.nodes[index];
    const Rect strip{node.box.x, node.paintY, node.box.width, node.box.height};
    const auto fill = node.hasBackground ? node.background : palette.window;
    const auto first = Index(vertices.size());
    rectangle(strip, fill, 0);
    if (first != vertices.size()) {
        controls[index] = {first, fill, palette.border, node.interactive(), node.stateBackground};
        controls[index].backgroundFirst = first;
    }
    const auto color = node.hasTextColor ? node.textColor : palette.text;
    const auto layout = tabLayout(tree, node);
    const auto text = [&](std::string_view value, Rect box, Color ink, bool center, Font font) -> JgeStatus {
        if (box.width <= 0 || value.empty()) return JGE_OK;
        const Label *label = nullptr;
        const auto status = labels.get(gpu.text, value, font, 0, label);
        if (status == JGE_OK) {
            const auto x = box.x + (center ? std::max(0.f, (box.width - label->size.width) * .5f) : 0.f);
            drawLabel(*label, box, x, box.y + (box.height - label->size.height) * .5f, ink);
        }
        return status;
    };
    const auto font = fontOf(node);
    auto detailFont = font;
    detailFont.size = std::max(6.f, font.size - 1);
    const auto icon = [&](uint32_t offset, uint32_t bytes, float left, Rect box, Color tint) {
        if (!bytes || box.width < tabIconSize) return;
        const Label *mask = nullptr;
        const auto pixels = uint32_t(tabIconSize * scale + .5f);
        if (pixels && labels.icon({tree.icons.data() + offset, bytes}, pixels, mask) == JGE_OK)
            drawLabel(*mask, box, left, box.y + (box.height - mask->size.height) * .5f, tint);
    };
    float x = strip.x;
    for (auto i = layout.first; i < layout.end; ++i) {
        const auto &tab = tabItem(tree, node, i);
        Rect box{x, strip.y, std::min(tab.width * layout.scale, strip.x + layout.usable - x), strip.height};
        if (box.width <= 0) break;
        x += box.width;
        const auto ink = tabEnabled(tree, node, i) ? color : palette.disabledText;
        if (i == node.value) {
            rectangle(box, palette.button, 0);
            rectangle({box.x, box.y + box.height - 2, box.width, 2}, palette.focus, 0);
        }
        const auto close = tabClosable(tree, node, i) ? tabCloseBounds(box) : Rect{};
        float left = box.x + tabPadding;
        float right = box.x + box.width - tabPadding - close.width;
        if (tab.iconBytes) {
            icon(tab.icon, tab.iconBytes, left, {left, box.y, right - left, box.height},
                 tab.iconRgba && tabEnabled(tree, node, i) ? Color(tab.iconRgba) : ink);
            left += tabIconSize + tabIconGap;
        }
        if (tab.glyphBytes && right - left >= tabIconSize) {
            right -= tabIconSize;
            icon(tab.glyph, tab.glyphBytes, right, {right, box.y, tabIconSize, box.height},
                 tab.glyphRgba && tabEnabled(tree, node, i) ? Color(tab.glyphRgba) : ink);
            right -= tabIconGap;
        }
        if (const auto status = text({tree.text.data() + tab.label, tab.bytes},
                {left, box.y, std::min(tab.labelWidth, right - left), box.height}, ink, false, font);
            status != JGE_OK) return status;
        if (tab.detailBytes) {
            const auto detailLeft = left + tab.labelWidth + tabDetailGap;
            if (const auto status = text({tree.text.data() + tab.detail, tab.detailBytes},
                    {detailLeft, box.y, right - detailLeft, box.height}, ink, false, detailFont);
                status != JGE_OK) return status;
        }
        if (close.width) {
            if (const auto status = text("\xc3\x97", close, ink, true, font); status != JGE_OK) return status;
        }
    }
    if (layout.overflow.width) {
        rectangle(layout.overflow, palette.button, 0);
        return text("\xe2\x80\xa6", layout.overflow, node.enabled ? color : palette.disabledText, true, font);
    }
    return JGE_OK;
}
}
