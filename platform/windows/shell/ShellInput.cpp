#include "Shell.h"
#include "frames/GeometryFrame.h"
#include "backends/d3d11/FrameWait.h"
#include <windowsx.h>
#include <shellapi.h>
#include <algorithm>

JuiResizeFrame jui_win32_resize_frame(uint32_t dpi) {
    if (!dpi) return {};
    // Caption padding is shared by the horizontal and vertical sizing borders.
    const auto padding = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    return {GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + padding,
            GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + padding};
}

namespace jui::shell {
void maximizedClient(HWND window, RECT &client) noexcept {
    const auto [x, y] = jui_win32_resize_frame(GetDpiForWindow(window));
    client.left += x; client.right -= x; client.top += y; client.bottom -= y;
    MONITORINFO info{sizeof info};
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info)) return;
    client.left = std::max(client.left, info.rcWork.left); client.right = std::min(client.right, info.rcWork.right);
    client.top = std::max(client.top, info.rcWork.top); client.bottom = std::min(client.bottom, info.rcWork.bottom);
    // Preserve the auto-hidden taskbar reveal edge, as in the former Qt shell.
    APPBARDATA bar{sizeof bar}; bar.rc = info.rcMonitor;
    for (UINT edge : {ABE_LEFT, ABE_TOP, ABE_RIGHT, ABE_BOTTOM}) {
        bar.uEdge = edge;
        if (!SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &bar)) continue;
        if (edge == ABE_LEFT && client.left == info.rcMonitor.left) client.left += 2;
        if (edge == ABE_TOP && client.top == info.rcMonitor.top) client.top += 2;
        if (edge == ABE_RIGHT && client.right == info.rcMonitor.right) client.right -= 2;
        if (edge == ABE_BOTTOM && client.bottom == info.rcMonitor.bottom) client.bottom -= 2;
    }
}
}
RECT JuiShell::button(int index) const noexcept {
    const auto px = [this](int value) { return MulDiv(value, int(dpi), 96); };
    const int right = int(width) - px(8 + (2 - index) * 34);
    const int top = (int(captionHeight) - px(28)) / 2;
    return {right - px(34), top, right, top + px(28)};
}
int JuiShell::buttonAt(POINT point) const noexcept {
    for (int i = 0; i < 3; ++i) { const auto r = button(i); if (PtInRect(&r, point)) return i; }
    return -1;
}
LRESULT JuiShell::hitTest(LPARAM param) const noexcept {
    const POINT screen{GET_X_LPARAM(param), GET_Y_LPARAM(param)};
    if (!IsZoomed(window)) {
        RECT frame{}; GetWindowRect(window, &frame);
        const auto [x, y] = jui_win32_resize_frame(dpi);
        const bool l = screen.x < frame.left + x, r = screen.x >= frame.right - x;
        const bool t = screen.y < frame.top + y, b = screen.y >= frame.bottom - y;
        if (t && (l || r)) return l ? HTTOPLEFT : HTTOPRIGHT;
        if (b && (l || r)) return l ? HTBOTTOMLEFT : HTBOTTOMRIGHT;
        if (l || r) return l ? HTLEFT : HTRIGHT;
        if (t || b) return t ? HTTOP : HTBOTTOM;
    }
    POINT local = screen; ScreenToClient(window, &local);
    const int index = buttonAt(local);
    if (index >= 0) { constexpr LRESULT hits[]{HTMINBUTTON, HTMAXBUTTON, HTCLOSE}; return hits[index]; }
    return local.y < LONG(captionHeight) ? HTCAPTION : HTCLIENT;
}
void JuiShell::command(int index) noexcept {
    if (!IsWindowEnabled(window)) return;
    if (index == 0) ShowWindow(window, SW_MINIMIZE);
    else if (index == 1) ShowWindow(window, IsZoomed(window) ? SW_RESTORE : SW_MAXIMIZE);
    else if (index == 2) PostMessageW(window, WM_CLOSE, 0, 0);
}
// Until the GPU frames arrive, the shell and caption show the theme's
// window color instead of whatever the system left in a new surface (white).
static LRESULT eraseDark(HWND hwnd, WPARAM dc) {
    uint32_t color = 0x111214ff;
    jui_theme_color("window", &color);
    jui_win32_fill_background(hwnd, reinterpret_cast<void *>(dc), color);
    return 1;
}

LRESULT CALLBACK JuiShell::procedure(HWND hwnd, UINT message, WPARAM word, LPARAM param) noexcept {
    auto *s = reinterpret_cast<JuiShell *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto *creation = reinterpret_cast<const CREATESTRUCTW *>(param);
        s = static_cast<JuiShell *>(creation->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(s));
        if (!(creation->style & WS_CHILD)) s->window = hwnd;
    }
    if (!s) return DefWindowProcW(hwnd, message, word, param);
    if (hwnd != s->window) {
        // The caption surface contributes pixels; native hit testing stays on
        // the owner so Windows sees drag/resize/Snap regions on the real window.
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        if (message == WM_GETOBJECT && LONG(param) == OBJID_CLIENT) return s->accessibility(word);
        if (message == WM_ERASEBKGND) return eraseDark(hwnd, word);
        if (message == WM_PAINT) {
            PAINTSTRUCT p{};
            BeginPaint(hwnd, &p);
            EndPaint(hwnd, &p);
            if (!s->frameSchedule.resumePaint())
                s->captionDirty = true;
            if (!s->frameSchedule.pending())
                s->paint();
            return 0;
        }
        if (message == jui::geometry::frameMessage()) {
            // Present the caption with the frame that resized it.
            if (s->captionDirty && s->surface) {
                s->frameSchedule.cancel(hwnd);
                if (jge::d3d11::awaitFramePermit(s->surface, jui::geometry::permitWaitMs) == JGE_OK) s->paint();
                else s->frameSchedule.invalidate(hwnd);
            }
            return 0;
        }
        if (message == jui::FrameSchedule::message || message == WM_TIMER) {
            if (s->frameSchedule.dispatch(hwnd, message, word))
                s->paint();
            return 0;
        }
        if (message == WM_NCDESTROY) {
            s->frameSchedule.cancel(hwnd);
            s->caption = nullptr;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        return DefWindowProcW(hwnd, message, word, param);
    }
    if (s->desc.message && !s->destroying) {
        int handled = 0;
        const auto result = s->desc.message(s->desc.state, message, word, param, &handled);
        if (handled) return result;
    }
    switch (message) {
    case WM_GETOBJECT:
        if (LONG(param) == OBJID_TITLEBAR) return s->accessibility(word);
        break;
    case WM_NCCALCSIZE: {
        auto &r = word ? reinterpret_cast<NCCALCSIZE_PARAMS *>(param)->rgrc[0] : *reinterpret_cast<RECT *>(param);
        if (IsZoomed(hwnd)) jui::shell::maximizedClient(hwnd, r);
        else {
            // Keep native side/bottom sizing borders outside the embedded child
            // HWND. Otherwise that child receives their hit tests and resizing
            // only works in synthetic messages sent directly to the host.
            const auto [x, y] = jui_win32_resize_frame(GetDpiForWindow(hwnd));
            r.left += x; r.right -= x; r.bottom -= y;
        }
        return 0;
    }
    case WM_NCACTIVATE: s->invalidate(); return TRUE;
    case WM_ERASEBKGND: return eraseDark(hwnd, word);
    case WM_ENTERSIZEMOVE: s->sizingLoop = true; s->notify(JUI_SHELL_RESIZE_BEGIN); break;
    case WM_EXITSIZEMOVE: s->sizingLoop = false; s->notify(JUI_SHELL_RESIZE_END); break;
    case WM_SIZE: {
        // The application's layout and every child it places present as one
        // composed frame; a live window drag aligns it with the compositor.
        jui::geometry::Scope frame(s->sizingLoop && word != SIZE_MINIMIZED);
        s->layout();
        return 0;
    }
    case WM_SHOWWINDOW:
        if (word) s->invalidate();
        else s->frameSchedule.cancel(s->caption);
        break;
    case WM_GETMINMAXINFO: {
        auto *info = reinterpret_cast<MINMAXINFO *>(param);
        const auto dpi = GetDpiForWindow(hwnd);
        info->ptMinTrackSize = {MulDiv(int(s->desc.minimum_width), int(dpi), 96),
                               MulDiv(int(s->desc.minimum_height), int(dpi), 96)};
        return 0;
    }
    case WM_DPICHANGED: {
        const auto *r = reinterpret_cast<const RECT *>(param);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOACTIVATE | SWP_NOZORDER);
        s->layout(); return 0;
    }
    case WM_NCHITTEST: return s->hitTest(param);
    case WM_ACTIVATE:
        if (LOWORD(word) == WA_INACTIVE) { const HWND focus = GetFocus(); if (IsChild(hwnd, focus)) s->lastFocus = focus; }
        else { s->notify(JUI_SHELL_ACTIVATE); s->restoreFocus(); }
        s->invalidate(); break;
    case WM_SETFOCUS:
        s->notify(JUI_SHELL_ACTIVATE);s->restoreFocus();
        return 0;
    case WM_NCMOUSEMOVE: {
        POINT p{GET_X_LPARAM(param), GET_Y_LPARAM(param)}; ScreenToClient(hwnd, &p);
        const int hover = s->buttonAt(p);
        if (hover != s->hovered) { s->hovered = hover; s->invalidate(); }
        TRACKMOUSEEVENT tracking{sizeof tracking, TME_LEAVE | TME_NONCLIENT, hwnd, 0}; TrackMouseEvent(&tracking);
        break; // Default handling provides the Windows Snap Layout popup.
    }
    case WM_NCMOUSELEAVE: s->hovered = -1; s->invalidate(); break;
    case WM_NCLBUTTONDOWN: case WM_NCLBUTTONDBLCLK:
        if (word == HTMINBUTTON || word == HTMAXBUTTON || word == HTCLOSE) {
            s->pressed = word == HTMINBUTTON ? 0 : word == HTMAXBUTTON ? 1 : 2;
            s->hovered = s->pressed; SetCapture(hwnd); s->invalidate(); return 0;
        }
        break;
    case WM_MOUSEMOVE: case WM_LBUTTONUP:
        if (s->pressed >= 0) {
            const int hit = s->buttonAt({GET_X_LPARAM(param), GET_Y_LPARAM(param)});
            s->hovered = hit; s->invalidate();
            if (message == WM_LBUTTONUP) {
                const int pressed = s->pressed; s->pressed = -1; ReleaseCapture();
                if (hit == pressed) s->command(pressed);
            }
            return 0;
        }
        break;
    case WM_CANCELMODE: case WM_CAPTURECHANGED:
        s->pressed = -1; s->invalidate(); break;
    case WM_SYSCOMMAND:
        // A modal child blocks system-menu/keyboard commands as well as mouse
        // caption actions. Programmatic size/visibility APIs remain available.
        if (!IsWindowEnabled(hwnd)) return 0;
        break;
    case WM_CLOSE:
        if (s->closing || !IsWindowEnabled(hwnd)) return 0;
        s->closing = true;
        if (s->notify(JUI_SHELL_CLOSE_REQUEST)) { ShowWindow(hwnd, SW_HIDE); s->notify(JUI_SHELL_CLOSED); }
        else s->closing = false;
        return 0;
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0); s->window = nullptr; s->caption = nullptr; break;
    }
    return DefWindowProcW(hwnd, message, word, param);
}
