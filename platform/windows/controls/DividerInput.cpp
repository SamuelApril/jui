// Pointer and keyboard input for jui_divider. A drag or key press writes the
// app-owned extent and lays the existing tree out again. Workspace dividers
// consume the latest pointer extent at a monitor-derived target cadence.
#include "host/Window.h"
#include "frames/FramePerf.h"
#include "layout/Layout.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr float keyStep = 8, fineStep = 1;
using Clock = std::chrono::steady_clock;

// Sample once per gesture, not on the pointer hot path. This is the nominal
// display mode, not a compositor or DXGI frame-ready signal. Cap the layout
// cadence at 144 Hz until interactive layout costs have been measured.
std::chrono::microseconds dragInterval(HWND window) noexcept {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    const auto monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    DWORD hz = 60;
    if (monitor && GetMonitorInfoW(monitor, &info) &&
        EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) &&
        (mode.dmFields & DM_DISPLAYFREQUENCY) && mode.dmDisplayFrequency > 1)
        hz = std::clamp<DWORD>(mode.dmDisplayFrequency, 30, 144);
    return std::chrono::microseconds((1000000u + hz - 1) / hz);
}

UINT trailingDelay(Clock::duration remaining) noexcept {
    const auto ms = std::chrono::ceil<std::chrono::milliseconds>(remaining).count();
    return UINT(std::max<int64_t>(USER_TIMER_MINIMUM, ms));
}

// Pointer coordinate along the divider's axis in DIPs.
float along(const jui::Tree &view, const jui::Node &node, const JuiInputEvent &event, float scale) noexcept {
    return float(jui::dividerHorizontal(view, node) ? event.data.pointer.y : event.data.pointer.x) / scale;
}

// Moving the divider toward larger coordinates grows the item before it and
// shrinks the item after it.
float direction(const jui::Tree &view, const jui::Node &node) noexcept {
    return view.dividers[node.capacity].flags & JUI_DIVIDER_AFTER ? -1.f : 1.f;
}

const jui::SplitGroup *weighted(const jui::Tree &view, const jui::Node &node, const jui::Divider &divider) noexcept {
    return divider.boundary ? jui::splitGroup(view, view.nodes[node.parent]) : nullptr;
}

float shownExtent(const jui::Tree &view, jui::Index index) noexcept {
    const auto &node = view.nodes[index];
    const auto &divider = view.dividers[node.capacity];
    if (const auto *split = weighted(view, node, divider))
        return float(split->items[divider.boundary - 1].extent);
    if (const auto item = jui::dividerTarget(view, index); item < view.nodes.size())
        return jui::dividerHorizontal(view, node) ? view.nodes[item].box.height : view.nodes[item].box.width;
    return *divider.extent;
}
}

// Write a new extent, clamped by the divider's own limits only; layout
// applies the available space without rewriting the stored preference.
bool JuiWindow::batchedDivider() const noexcept {
    return dividerDrag < view.nodes.size() && view.nodes[dividerDrag].kind == jui::Kind::divider &&
        (view.dividers[view.nodes[dividerDrag].capacity].flags & JUI_DIVIDER_BATCHED);
}

void JuiWindow::flushDividerLayout(bool force) noexcept {
    if (pendingDividerLayout == jui::none) {
        KillTimer(handle, dividerLayoutTimer);
        return;
    }
    const auto now = Clock::now();
    // A WM_TIMER already queued before KillTimer can arrive during another
    // batch. Do not allow it to bypass the new gesture's deadline.
    if (!force && now < dividerNextLayout &&
        SetTimer(handle, dividerLayoutTimer, trailingDelay(dividerNextLayout - now), nullptr)) return;
    KillTimer(handle, dividerLayoutTimer);
    const auto index = std::exchange(pendingDividerLayout, jui::none);
    if (index >= view.nodes.size() || view.nodes[index].kind != jui::Kind::divider) return;
    float extent = pendingDividerExtent;
    const auto &node = view.nodes[index];
    const auto &divider = view.dividers[node.capacity];
    if (const auto *split = weighted(view, node, divider)) {
        const auto before = split->items[divider.boundary - 1].extent;
        const auto after = split->items[divider.boundary].extent;
        const auto wanted = int32_t(std::lround(std::clamp(double(extent), 0.0, double(before) + after)));
        if (!jui_split_move(split->items, split->count, divider.boundary, wanted - before)) return;
    } else {
        const float upper = divider.maximum > 0 ? divider.maximum : 1e6f;
        extent = std::clamp(extent, divider.minimum, std::max(divider.minimum, upper));
        if (*divider.extent == extent) return;
        *divider.extent = extent;
    }
    // Pace from the start of a layout, not its end; a slow layout consumes
    // its own interval. Never accumulate missed intervals or catch up.
    dividerNextLayout = now + dividerInterval;
    jui::perf::event(jui::perf::Event::dividerChanged);
    jui::perf::Scope timing(jui::perf::Phase::dividerLayout);
    relayout();
    if (handle) accessibilityEvent(EVENT_OBJECT_LOCATIONCHANGE, index);
}

void JuiWindow::moveDivider(jui::Index index, float extent, bool batched) noexcept {
    jui::perf::event(jui::perf::Event::dividerMove);
    if (index >= view.nodes.size() || view.nodes[index].kind != jui::Kind::divider) return;
    // Keep the absolute desired extent, not a partially applied preference.
    // Weighted splits still have the old arranged extents until relayout.
    // Applying every intermediate move can leave stale preferred weights if
    // the pointer returns to the arranged position before a batch is flushed.
    const bool queued = pendingDividerLayout != jui::none;
    pendingDividerLayout = index;
    pendingDividerExtent = extent;
    if (!batched) {
        flushDividerLayout();
        return;
    }
    const auto now = Clock::now();
    if (now >= dividerNextLayout ||
        (!queued && !SetTimer(handle, dividerLayoutTimer, trailingDelay(dividerNextLayout - now), nullptr)))
        flushDividerLayout();
}

bool JuiWindow::dividerCursor() noexcept {
    const auto index = dividerDrag != jui::none ? dividerDrag : hovered;
    if (index >= view.nodes.size() || view.nodes[index].kind != jui::Kind::divider || !view.nodes[index].interactive())
        return false;
    SetCursor(LoadCursorW(nullptr, jui::dividerHorizontal(view, view.nodes[index]) ? IDC_SIZENS : IDC_SIZEWE));
    return true;
}

bool JuiWindow::dividerInput(const JuiInputEvent &event) noexcept {
    switch (event.kind) {
    case JUI_INPUT_POINTER_DOWN: case JUI_INPUT_POINTER_DOUBLE_CLICK: {
        if (event.data.pointer.button != JUI_BUTTON_LEFT) return false;
        const auto x = float(event.data.pointer.x) / scale, y = float(event.data.pointer.y) / scale;
        const auto target = jui::hitControl(view, x, y);
        if (target == jui::none || view.nodes[target].kind != jui::Kind::divider) return false;
        const auto &node = view.nodes[target];
        hovered = focused = target;
        SetFocus(handle);
        if (event.kind == JUI_INPUT_POINTER_DOUBLE_CLICK) {
            interaction();
            action(target); // Reset.
            return true;
        }
        const auto &divider = view.dividers[node.capacity];
        if (const auto *split = weighted(view, node, divider)) {
            try {
                dividerWeights.resize(split->count);
            } catch (...) { return true; }
            for (size_t i = 0; i < split->count; ++i) dividerWeights[i] = split->items[i].preferred;
        }
        dividerDrag = target;
        if (batchedDivider()) {
            dividerInterval = dragInterval(handle);
            dividerNextLayout = Clock::now(); // Leading movement is immediate.
        }
        dividerPointer = along(view, node, event, scale);
        // Start from what is on screen when space has compressed a pane.
        dividerStart = shownExtent(view, target);
        SetCapture(handle);
        dividerGesture(target, true);
        dividerCursor();
        interaction();
        return true;
    }
    case JUI_INPUT_POINTER_MOVE: {
        if (dividerDrag >= view.nodes.size()) return false;
        const auto &node = view.nodes[dividerDrag];
        moveDivider(dividerDrag, dividerStart + (along(view, node, event, scale) - dividerPointer) * direction(view, node),
                    batchedDivider());
        dividerCursor();
        return true;
    }
    case JUI_INPUT_POINTER_UP: {
        if (dividerDrag == jui::none || event.data.pointer.button != JUI_BUTTON_LEFT) return false;
        if (batchedDivider()) {
            const auto &node = view.nodes[dividerDrag];
            moveDivider(dividerDrag, dividerStart + (along(view, node, event, scale) - dividerPointer) * direction(view, node), true);
            flushDividerLayout();
        }
        const auto index = std::exchange(dividerDrag, jui::none);
        if (GetCapture() == handle) ReleaseCapture();
        interaction();
        dividerGesture(index, false);
        dividerChanged(index);
        return true;
    }
    case JUI_INPUT_CANCEL:
    case JUI_INPUT_CAPTURE_LOST: {
        if (dividerDrag == jui::none || event.data.pointer.id) return false;
        // Another window took the mouse; keep the extent reached so far.
        flushDividerLayout();
        const auto index = std::exchange(dividerDrag, jui::none);
        if (GetCapture() == handle) ReleaseCapture();
        interaction();
        dividerGesture(index, false);
        dividerChanged(index);
        return true;
    }
    case JUI_INPUT_KEY_DOWN: {
        if (event.data.key.flags & JUI_KEY_SYSTEM) return false;
        const auto key = event.data.key.key;
        if (dividerDrag != jui::none) {
            if (key != VK_ESCAPE) return true;
            const bool batched = batchedDivider();
            const auto index = std::exchange(dividerDrag, jui::none);
            // Escape must not replay a queued pointer extent after restoring
            // the original weights or fixed extent.
            KillTimer(handle, dividerLayoutTimer);
            pendingDividerLayout = jui::none;
            const auto &node = view.nodes[index];
            const auto &divider = view.dividers[node.capacity];
            if (const auto *split = weighted(view, node, divider)) {
                for (size_t i = 0; i < split->count; ++i) split->items[i].preferred = dividerWeights[i];
                relayout();
            } else {
                moveDivider(index, dividerStart);
            }
            flushDividerLayout();
            if (GetCapture() == handle) ReleaseCapture();
            interaction();
            dividerGesture(index, false);
            if (batched) refresh();
            return true;
        }
        if (focused >= view.nodes.size() || view.nodes[focused].kind != jui::Kind::divider) return false;
        const auto &node = view.nodes[focused];
        const auto &divider = view.dividers[node.capacity];
        const bool horizontal = jui::dividerHorizontal(view, node);
        const float step = (event.modifiers & JUI_MOD_CONTROL) ? fineStep : keyStep;
        float extent = shownExtent(view, focused);
        const auto *split = weighted(view, node, divider);
        if ((horizontal && key == VK_UP) || (!horizontal && key == VK_LEFT))
            extent -= step * direction(view, node);
        else if ((horizontal && key == VK_DOWN) || (!horizontal && key == VK_RIGHT))
            extent += step * direction(view, node);
        else if (key == VK_HOME)
            extent = divider.minimum;
        else if (key == VK_END && split)
            extent = float(split->items[divider.boundary - 1].extent) + split->items[divider.boundary].extent;
        else if (key == VK_END && divider.maximum > 0)
            extent = divider.maximum;
        else
            return false;
        const auto index = focused;
        moveDivider(index, extent);
        dividerChanged(index);
        return true;
    }
    default:
        return false;
    }
}
