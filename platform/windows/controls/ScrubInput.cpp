// Pointer, wheel and Escape input for jui_scrub: scrubby labels that adjust
// a value by dragging, as in Photoshop and Figma. The label itself is a plain
// text item; the app owns the value and maps steps to its units.
#include "host/Window.h"
#include "layout/Layout.h"
#include <cmath>

namespace {
constexpr float dipsPerStep = 2;
double factor(uint32_t modifiers) noexcept {
    return (modifiers & JUI_MOD_SHIFT) ? 10. : (modifiers & JUI_MOD_ALT) ? .1 : 1.;
}
// Whole steps (tenths with Alt), so a scrubbed 36px becomes 37px, not 36.5px.
double dragSteps(float dips, uint32_t modifiers) noexcept {
    const double raw = dips / dipsPerStep;
    if (modifiers & JUI_MOD_ALT) return std::trunc(raw) / 10.;
    return std::trunc(raw) * factor(modifiers);
}
}

// The top-most enabled scrubby label under a point in DIPs (clip is in
// window coordinates, so scrolled labels hit where they are drawn).
jui::Index JuiWindow::scrubAt(float x, float y) const noexcept {
    for (jui::Index i = jui::Index(view.nodes.size()); i-- > 1;) {
        const auto &node = view.nodes[i];
        if (node.scrub && node.enabled && node.scrub <= view.scrubs.size() &&
            x >= node.clip.x && y >= node.clip.y && x < node.clip.x + node.clip.width && y < node.clip.y + node.clip.height)
            return i;
    }
    return jui::none;
}

bool JuiWindow::scrubCursor() noexcept {
    if (!scrubPress.active && !scrubHover) return false;
    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
    return true;
}

bool JuiWindow::scrubInput(const JuiInputEvent &event) noexcept {
    const auto &pointer = event.data.pointer;
    const auto report = [this](double steps, uint32_t phase) {
        const auto press = scrubPress; // the callback may refresh the view
        if (press.change) press.change(press.state, press.tag, steps, phase);
    };
    switch (event.kind) {
    case JUI_INPUT_POINTER_MOVE: {
        if (scrubPress.active) {
            const double steps = dragSteps(float(pointer.x) / scale - scrubPress.x, event.modifiers);
            report(steps, JUI_SCRUB_MOVE);
            scrubCursor();
            return true;
        }
        const bool over = scrubAt(float(pointer.x) / scale, float(pointer.y) / scale) != jui::none;
        if (over != scrubHover) { scrubHover = over; if (over) scrubCursor(); }
        return false; // hover state for other controls continues
    }
    case JUI_INPUT_POINTER_LEAVE:
        scrubHover = false;
        return false;
    case JUI_INPUT_POINTER_DOWN: {
        if (pointer.button != JUI_BUTTON_LEFT) return false;
        const auto index = scrubAt(float(pointer.x) / scale, float(pointer.y) / scale);
        if (index == jui::none) return false;
        const auto &node = view.nodes[index];
        const auto &scrub = view.scrubs[node.scrub - 1];
        scrubPress = {scrub.change, scrub.state, node.tag, float(pointer.x) / scale, true};
        SetCapture(handle);
        scrubCursor();
        interaction();
        report(0, JUI_SCRUB_BEGIN);
        return true;
    }
    case JUI_INPUT_POINTER_UP: {
        if (!scrubPress.active || pointer.button != JUI_BUTTON_LEFT) return false;
        const double steps = dragSteps(float(pointer.x) / scale - scrubPress.x, event.modifiers);
        scrubPress.active = false;
        if (GetCapture() == handle) ReleaseCapture();
        interaction();
        report(steps, JUI_SCRUB_END);
        return true;
    }
    case JUI_INPUT_CAPTURE_LOST: case JUI_INPUT_CANCEL: {
        if (!scrubPress.active || pointer.id) return false;
        scrubPress.active = false;
        if (GetCapture() == handle) ReleaseCapture();
        report(0, JUI_SCRUB_CANCEL);
        return true;
    }
    case JUI_INPUT_KEY_DOWN:
        if (!scrubPress.active) return false;
        if (event.data.key.key == VK_ESCAPE) {
            scrubPress.active = false;
            if (GetCapture() == handle) ReleaseCapture();
            report(0, JUI_SCRUB_CANCEL);
        }
        return true; // keys do not reach other controls mid-scrub
    case JUI_INPUT_WHEEL: {
        if (scrubPress.active) return true;
        const auto index = scrubAt(float(pointer.x) / scale, float(pointer.y) / scale);
        if (index == jui::none || pointer.wheel_y == 0) return false;
        const auto &node = view.nodes[index];
        const auto &scrub = view.scrubs[node.scrub - 1];
        // Wheel up increases, as in Photoshop's fields.
        const double steps = (pointer.wheel_y > 0 ? 1. : -1.) * factor(event.modifiers);
        scrub.change(scrub.state, node.tag, steps, JUI_SCRUB_STEP);
        return true;
    }
    default:
        return false;
    }
}
