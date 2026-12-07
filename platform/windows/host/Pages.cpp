#include <jui.h>
#include "ChildPlacement.h"
#include <windows.h>
#include <cmath>
#include <climits>

namespace {
constexpr UINT placeFlags = SWP_NOACTIVATE | SWP_NOZORDER;
constexpr UINT hideFlags = placeFlags | SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE;

// Avoid sending nested window-position messages when a retained child has
// already received this rectangle from another layer of the layout.
bool placeChild(HWND child, int x, int y, int width, int height, UINT flags) noexcept {
    flags = jui::childPlacementFlags(child, x, y, width, height, flags);
    return !jui::childPlacementNeeded(flags) || SetWindowPos(child, nullptr, x, y, width, height, flags) != FALSE;
}

bool pageOf(HWND parent, HWND child, DWORD thread) noexcept {
    return GetWindowThreadProcessId(child, nullptr) == thread &&
        (GetWindowLongPtrW(child, GWL_STYLE) & WS_CHILD) && GetAncestor(child, GA_PARENT) == parent;
}
}

void *jui_win32_root(void *window) {
    const auto hwnd = static_cast<HWND>(window);
    return hwnd && GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId() ? GetAncestor(hwnd, GA_ROOT) : nullptr;
}

int jui_win32_to_screen(void *window, int32_t x, int32_t y, int32_t *screenX, int32_t *screenY) {
    auto hwnd = static_cast<HWND>(window);
    if (!screenX || !screenY || GetWindowThreadProcessId(hwnd, nullptr) != GetCurrentThreadId()) return JUI_INVALID_VIEW;
    const auto dpi = GetDpiForWindow(hwnd);
    if (!dpi) return JUI_PLATFORM_ERROR;
    const auto px = std::round(x * (dpi / 96.)), py = std::round(y * (dpi / 96.));
    if (px < LONG_MIN || px > LONG_MAX || py < LONG_MIN || py > LONG_MAX) return JUI_INVALID_VIEW;
    POINT point{LONG(px), LONG(py)};
    if (!ClientToScreen(hwnd, &point)) return JUI_PLATFORM_ERROR;
    *screenX = point.x; *screenY = point.y;
    return JUI_OK;
}

int jui_win32_pointer_location(void *window, int32_t *x, int32_t *y) {
    auto hwnd = static_cast<HWND>(window);
    if (!x || !y || GetWindowThreadProcessId(hwnd, nullptr) != GetCurrentThreadId()) return JUI_INVALID_VIEW;
    POINT point{};
    const auto dpi = GetDpiForWindow(hwnd);
    if (!dpi || !GetCursorPos(&point) || !ScreenToClient(hwnd, &point)) return JUI_PLATFORM_ERROR;
    *x = MulDiv(point.x, 96, dpi); *y = MulDiv(point.y, 96, dpi);
    return JUI_OK;
}

int jui_win32_client_extent(void *window, uint32_t *width, uint32_t *height, uint32_t *dpi) {
    const auto hwnd = static_cast<HWND>(window);
    if (!width || !height || !dpi || GetWindowThreadProcessId(hwnd, nullptr) != GetCurrentThreadId()) return JUI_INVALID_VIEW;
    RECT bounds{};
    const auto scale = GetDpiForWindow(hwnd);
    if (!scale || !GetClientRect(hwnd, &bounds)) return JUI_PLATFORM_ERROR;
    *width = uint32_t(bounds.right); *height = uint32_t(bounds.bottom); *dpi = scale;
    return JUI_OK;
}

int jui_win32_place_page(void *host, void *page, JgeRect area) {
    const auto parent = static_cast<HWND>(host), child = static_cast<HWND>(page);
    const auto thread = GetCurrentThreadId();
    if (GetWindowThreadProcessId(parent, nullptr) != thread || !pageOf(parent, child, thread) ||
        area.x > INT_MAX || area.y > INT_MAX || area.width > INT_MAX || area.height > INT_MAX) return JUI_INVALID_VIEW;
    return placeChild(child, int(area.x), int(area.y), int(area.width), int(area.height), placeFlags)
        ? JUI_OK : JUI_PLATFORM_ERROR;
}

int jui_win32_fit_page(void *host, void *page) {
    const auto parent = static_cast<HWND>(host);
    const auto child = static_cast<HWND>(page);
    const auto thread = GetCurrentThreadId();
    if (GetWindowThreadProcessId(parent, nullptr) != thread || !pageOf(parent, child, thread))
        return JUI_INVALID_VIEW;
    RECT client{};
    return GetClientRect(parent, &client) &&
        placeChild(child, 0, 0, client.right, client.bottom, placeFlags)
        ? JUI_OK : JUI_PLATFORM_ERROR;
}

int jui_win32_select_page(void *host, void *previous, void *page) {
    const auto parent = static_cast<HWND>(host);
    const auto old = static_cast<HWND>(previous);
    const auto child = static_cast<HWND>(page);
    const auto thread = GetCurrentThreadId();
    if (GetWindowThreadProcessId(parent, nullptr) != thread ||
        (old && !pageOf(parent, old, thread)) || (child && !pageOf(parent, child, thread)))
        return JUI_INVALID_VIEW;
    if (!child)
        return !old || placeChild(old, 0, 0, 0, 0, hideFlags) ? JUI_OK : JUI_PLATFORM_ERROR;

    RECT client{};
    if (!GetClientRect(parent, &client)) return JUI_PLATFORM_ERROR;
    constexpr UINT showFlags = placeFlags | SWP_SHOWWINDOW;
    if (!old || old == child)
        return placeChild(child, 0, 0, client.right, client.bottom, showFlags) ? JUI_OK : JUI_PLATFORM_ERROR;

    // Both pages share the same parent. Apply the two visibility changes in
    // one window-position batch, without reparenting or borrowing focus.
    const auto oldFlags = jui::childPlacementFlags(old, 0, 0, 0, 0, hideFlags);
    const auto newFlags = jui::childPlacementFlags(child, 0, 0, client.right, client.bottom, showFlags);
    const bool hide = jui::childPlacementNeeded(oldFlags), show = jui::childPlacementNeeded(newFlags);
    if (!hide)
        return !show || SetWindowPos(child, nullptr, 0, 0, client.right, client.bottom, newFlags) ? JUI_OK : JUI_PLATFORM_ERROR;
    if (!show)
        return SetWindowPos(old, nullptr, 0, 0, 0, 0, oldFlags) ? JUI_OK : JUI_PLATFORM_ERROR;
    auto batch = BeginDeferWindowPos(2);
    if (batch) batch = DeferWindowPos(batch, old, nullptr, 0, 0, 0, 0, oldFlags);
    if (batch) batch = DeferWindowPos(batch, child, nullptr, 0, 0, client.right, client.bottom, newFlags);
    return batch && EndDeferWindowPos(batch) ? JUI_OK : JUI_PLATFORM_ERROR;
}

int jui_win32_lower(JuiWindow *window) {
    const auto handle = static_cast<HWND>(jui_win32_hwnd(window));
    if (!handle) return JUI_INVALID_VIEW;
    return SetWindowPos(handle, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)
        ? JUI_OK : JUI_PLATFORM_ERROR;
}

int jui_win32_raise_page(void *host, void *page) {
    const auto parent = static_cast<HWND>(host), child = static_cast<HWND>(page);
    if (GetWindowThreadProcessId(parent, nullptr) != GetCurrentThreadId() ||
        !pageOf(parent, child, GetCurrentThreadId())) return JUI_INVALID_VIEW;
    return SetWindowPos(child, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)
        ? JUI_OK : JUI_PLATFORM_ERROR;
}

int jui_win32_move_page(void *host, void *page, int32_t x, int32_t y, int32_t width, int32_t height) {
    const auto parent = static_cast<HWND>(host), child = static_cast<HWND>(page);
    if (width < 0 || height < 0 || GetWindowThreadProcessId(parent, nullptr) != GetCurrentThreadId() ||
        !pageOf(parent, child, GetCurrentThreadId())) return JUI_INVALID_VIEW;
    // Preserve the client contents of the page and its nested views during a move.
    return placeChild(child, x, y, width, height, placeFlags) ? JUI_OK : JUI_PLATFORM_ERROR;
}

int jui_win32_place_view(JuiWindow *view, JgeRect area, bool visible) {
    const auto child = static_cast<HWND>(jui_win32_hwnd(view));
    if (!child || !(GetWindowLongPtrW(child, GWL_STYLE) & WS_CHILD)) return JUI_INVALID_VIEW;
    if (!visible || !area.width || !area.height)
        return !(GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) ||
            SetWindowPos(child, nullptr, 0, 0, 0, 0, hideFlags) ? JUI_OK : JUI_PLATFORM_ERROR;
    if (area.x > INT_MAX || area.y > INT_MAX || area.width > INT_MAX || area.height > INT_MAX)
        return JUI_INVALID_VIEW;
    return placeChild(child, int(area.x), int(area.y), int(area.width), int(area.height), placeFlags | SWP_SHOWWINDOW) ? JUI_OK : JUI_PLATFORM_ERROR;
}

void *jui_win32_focused_window(void) { return GetFocus(); }

bool jui_win32_contains_window(void *parent, void *candidate) {
    const auto host = static_cast<HWND>(parent), child = static_cast<HWND>(candidate);
    return host && child && (host == child || IsChild(host, child));
}

bool jui_win32_owned_popup_focused(void *window) {
    const auto owner = static_cast<HWND>(jui_win32_root(window));
    const auto focused = static_cast<HWND>(jui_win32_root(GetFocus()));
    if (!owner || !focused || owner == focused || !(GetWindowLongPtrW(focused, GWL_STYLE) & WS_POPUP))
        return false;
    for (auto parent = GetWindow(focused, GW_OWNER); parent; parent = GetWindow(parent, GW_OWNER))
        if (parent == owner) return true;
    return false;
}

namespace {
POINT workOffset(HMONITOR monitor, HWND handle) {
    MONITORINFO info{sizeof(info)};
    if (!(GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) &&
        GetMonitorInfoW(monitor, &info))
        return {info.rcWork.left - info.rcMonitor.left, info.rcWork.top - info.rcMonitor.top};
    return {};
}
}

static int readPlacement(HWND handle, JuiWindowPlacement *out) {
    if (!out || !handle || (GetWindowLongPtrW(handle, GWL_STYLE) & WS_CHILD)) return JUI_INVALID_VIEW;
    WINDOWPLACEMENT placement{sizeof(placement)};
    if (!GetWindowPlacement(handle, &placement)) return JUI_PLATFORM_ERROR;
    const auto &rect = placement.rcNormalPosition;
    const auto offset = workOffset(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), handle);
    *out = {rect.left + offset.x, rect.top + offset.y, rect.right - rect.left, rect.bottom - rect.top,
            placement.showCmd == SW_SHOWMAXIMIZED || (placement.flags & WPF_RESTORETOMAXIMIZED) != 0};
    return JUI_OK;
}

static int restorePlacement(HWND handle, const JuiWindowPlacement *saved) {
    if (!handle || !saved || saved->width <= 0 || saved->height <= 0 ||
        (GetWindowLongPtrW(handle, GWL_STYLE) & WS_CHILD)) return JUI_INVALID_VIEW;
    if (saved->x > INT_MAX - saved->width || saved->y > INT_MAX - saved->height)
        return JUI_INVALID_VIEW;
    RECT rect{saved->x, saved->y, saved->x + saved->width, saved->y + saved->height};
    const auto offset = workOffset(MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST), handle);
    OffsetRect(&rect, -offset.x, -offset.y);
    WINDOWPLACEMENT placement{sizeof(placement)};
    placement.showCmd = saved->maximized ? SW_SHOWMAXIMIZED : SW_SHOWNOACTIVATE;
    placement.rcNormalPosition = rect;
    return SetWindowPlacement(handle, &placement) ? JUI_OK : JUI_PLATFORM_ERROR;
}

int jui_win32_window_placement(const JuiWindow *window, JuiWindowPlacement *out) {
    return readPlacement(static_cast<HWND>(jui_win32_hwnd(window)), out);
}
int jui_win32_restore_placement(JuiWindow *window, const JuiWindowPlacement *saved) {
    return restorePlacement(static_cast<HWND>(jui_win32_hwnd(window)), saved);
}
int jui_shell_window_placement(const JuiShell *shell, JuiWindowPlacement *out) {
    return readPlacement(static_cast<HWND>(jui_shell_hwnd(shell)), out);
}
int jui_shell_restore_placement(JuiShell *shell, const JuiWindowPlacement *saved) {
    return restorePlacement(static_cast<HWND>(jui_shell_hwnd(shell)), saved);
}
