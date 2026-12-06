#include "host/Window.h"
#include "layout/core/Tabs.h"
#include "layout/Layout.h"
#include <cmath>

namespace {
constexpr uint32_t closePart = 1u << 30;
constexpr uint32_t overflowPart = closePart * 2;
}

uint32_t JuiWindow::tabPart(jui::Index index, float x, float y) const noexcept {
    if (index >= view.nodes.size()) return jui::none;
    const auto &node = view.nodes[index];
    if (node.kind != jui::Kind::tabs || !node.interactive() || !jui::contains(node.clip, x, y))
        return jui::none;
    const auto layout = jui::tabLayout(view, node);
    if (jui::contains(layout.overflow, x, y)) return overflowPart;
    const auto tab = jui::tabAt(view, node, layout, x, y);
    if (!jui::tabEnabled(view, node, tab)) return jui::none;
    if (jui::tabClosable(view, node, tab) &&
        jui::contains(jui::tabCloseBounds(jui::tabBounds(view, node, layout, tab)), x, y))
        return closePart | tab;
    return tab;
}

void JuiWindow::activateTabPart(jui::Index index, uint32_t part) noexcept {
    if (part == overflowPart) openChoice(index);
    else if (part & closePart) closeTab(index, part & ~closePart);
    else selectChoice(index, part);
}

bool JuiWindow::moveTab(jui::Index index, uint32_t source, float x, float y) noexcept {
    const auto &node = view.nodes[index];
    const auto strip = view.tabStrips[node.capacity];
    if (!strip.move || source >= node.optionCount || std::abs(x - tabPressX) < 5.f) return false;
    const auto destination = jui::tabAt(view, node, jui::tabLayout(view, node), x, y);
    if (jui::tabEnabled(view, node, destination) && destination != source && !inCallback) {
        inCallback = true;
        jui::invokeTabMove(strip, source, destination, state, node.tag);
        inCallback = false;
        if (handle) refresh();
    }
    return true;
}

bool JuiWindow::tabsInput(const JuiInputEvent &event) noexcept {
    if (event.kind == JUI_INPUT_POINTER_UP && event.data.pointer.button == JUI_BUTTON_MIDDLE) {
        const float x = float(event.data.pointer.x) / scale, y = float(event.data.pointer.y) / scale;
        const auto index = jui::hitControl(view, x, y);
        if (index >= view.nodes.size()) return false;
        const auto &node = view.nodes[index];
        if (node.kind != jui::Kind::tabs) return false;
        const auto tab = jui::tabAt(view, node, jui::tabLayout(view, node), x, y);
        if (jui::tabClosable(view, node, tab)) closeTab(index, tab);
        return true;
    }
    if (event.kind != JUI_INPUT_KEY_DOWN || focused >= view.nodes.size()) return false;
    const auto &node = view.nodes[focused];
    if (node.kind != jui::Kind::tabs || !node.interactive()) return false;
    const auto &key = event.data.key;
    const bool system = key.flags & JUI_KEY_SYSTEM;
    if ((!system && key.key == VK_F4) || (key.key == VK_DOWN && (event.modifiers & JUI_MOD_ALT))) {
        if (!jui::tabLayout(view, node).overflow.width) return false;
        openChoice(focused);
        return true;
    }
    if (system) return false;
    if (key.key == VK_DELETE && jui::tabClosable(view, node, node.value)) {
        closeTab(focused, node.value);
        return true;
    }
    if (key.key != VK_LEFT && key.key != VK_RIGHT && key.key != VK_HOME && key.key != VK_END) return false;
    const auto count = int(node.optionCount);
    const bool back = key.key == VK_LEFT || key.key == VK_END;
    const auto step = back ? -1 : 1;
    auto index = node.value < node.optionCount ? int(node.value) : (back ? 0 : count - 1);
    if (key.key == VK_HOME) index = count - 1;
    if (key.key == VK_END) index = 0;
    for (int n = 0; n < count; ++n) {
        index = (index + step + count) % count;
        if (jui::tabEnabled(view, node, uint32_t(index))) {
            selectChoice(focused, uint32_t(index));
            break;
        }
    }
    return true;
}
