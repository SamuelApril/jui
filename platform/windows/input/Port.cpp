#include "Input.h"
#include <commctrl.h>
#include <imm.h>
#include <new>

struct JuiInputPort {
    HWND window;
    JuiInputPortSink sink;
    void *context;
    uint32_t flags;
    JuiWin32Input input;
    HCURSOR cursor = nullptr;
    bool hideCursor = false;
    DWORD owner = GetCurrentThreadId();
    unsigned calling = 0;
    bool retired = false;
};

namespace {
bool owner(const JuiInputPort *port) noexcept {
    return port && port->owner == GetCurrentThreadId();
}

LRESULT CALLBACK nativeInput(HWND window, UINT message, WPARAM word, LPARAM param, UINT_PTR id, DWORD_PTR context) {
    auto &port = *reinterpret_cast<JuiInputPort *>(context);
    // A handler can close the document or host. Keep state alive until Win32
    // unwinds the last nested callback, including ReleaseCapture messages.
    ++port.calling;
    struct Dispatch {
        JuiInputPort &port;
        ~Dispatch() { if (!--port.calling && port.retired) delete &port; }
    } dispatch{port};
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, nativeInput, id);
        port.window = nullptr;
        return DefSubclassProc(window, message, word, param);
    }
    if (message == WM_SETCURSOR && LOWORD(param) == HTCLIENT) {
        if (port.hideCursor) { SetCursor(nullptr); return TRUE; }
        auto cursor = port.cursor;
        if (!cursor && (port.flags & JUI_PORT_IBEAM)) {
            static const auto beam = LoadCursorW(nullptr, IDC_IBEAM);
            cursor = beam;
        }
        if (cursor) { SetCursor(cursor); return TRUE; }
    }
    const bool focus = message == WM_SETFOCUS || message == WM_KILLFOCUS;
    const bool key = focus || (message >= WM_KEYFIRST && message <= WM_KEYLAST) ||
        (message >= WM_IME_STARTCOMPOSITION && message <= WM_IME_COMPOSITION) || message == WM_IME_SETCONTEXT;
    if (!port.retired && (port.flags & (key ? JUI_PORT_KEYS : JUI_PORT_POINTER))) {
        intptr_t value = 0;
        const auto sink = [](void *context, const JuiInputEvent *event) {
            auto &bound = *static_cast<JuiInputPort *>(context);
            return !bound.retired && bound.window && bound.sink(bound.context, &bound, event);
        };
        // A terminal can consume Alt-prefixed text while the system keeps
        // Alt+Space and platform accelerators.
        const auto decoded = message == WM_SYSCHAR && word != ' ' && (port.flags & JUI_PORT_SYSTEM_TEXT) ?
            WM_CHAR : message;
        const bool handled = jui_win32_input_message(&port.input, window, decoded, word, param, sink, &port, &value);
        // The host still needs focus messages for activation and bookkeeping.
        if (handled && !focus) return LRESULT(value);
        if (port.retired || !port.window) return 0;
    }
    return DefSubclassProc(window, message, word, param);
}
}

JgeStatus jui_win32_input_bind(const JuiInputPortDesc *desc, JuiInputPort **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION || !desc->window || !desc->sink ||
        !(desc->flags & (JUI_PORT_KEYS | JUI_PORT_POINTER)) || desc->text_mode > JUI_INPUT_INLINE_IME)
        return JGE_INVALID_ARGUMENT;
    const auto window = static_cast<HWND>(desc->window);
    if (GetWindowThreadProcessId(window, nullptr) != GetCurrentThreadId()) return JGE_WRONG_THREAD;
    auto *port = new (std::nothrow) JuiInputPort{window, desc->sink, desc->context, desc->flags,
        {sizeof(JuiWin32Input), JUI_ABI_VERSION, desc->text_mode, 0, false, false,
         (desc->flags & JUI_PORT_LOGICAL_KEYS) != 0}};
    if (!port) return JGE_OUT_OF_MEMORY;
    if (!SetWindowSubclass(window, nativeInput, reinterpret_cast<UINT_PTR>(port), reinterpret_cast<DWORD_PTR>(port))) {
        delete port;
        return JGE_PLATFORM_ERROR;
    }
    *out = port;
    return JGE_OK;
}

void jui_input_unbind(JuiInputPort *port) {
    if (!owner(port) || port->retired) return;
    port->retired = true;
    if (port->window) {
        RemoveWindowSubclass(port->window, nativeInput, reinterpret_cast<UINT_PTR>(port));
        if ((port->flags & JUI_PORT_POINTER) && GetCapture() == port->window) ReleaseCapture();
    }
    if (!port->calling) delete port;
}

bool jui_input_capture(JuiInputPort *port, bool enabled) {
    if (!owner(port) || !port->window || port->retired || !(port->flags & JUI_PORT_POINTER)) return false;
    const auto window = port->window;
    if (!enabled) return GetCapture() != window || ReleaseCapture();
    SetCapture(window);
    return GetCapture() == window;
}

bool jui_input_cursor(JuiInputPort *port, JuiCursor shape) {
    if (!owner(port) || !port->window || port->retired || !(port->flags & JUI_PORT_POINTER)) return false;
    LPCWSTR name = nullptr;
    switch (shape) {
    case JUI_CURSOR_DEFAULT: break;
    case JUI_CURSOR_ARROW: name = IDC_ARROW; break;
    case JUI_CURSOR_IBEAM: name = IDC_IBEAM; break;
    case JUI_CURSOR_HAND: name = IDC_HAND; break;
    case JUI_CURSOR_MOVE: name = IDC_SIZEALL; break;
    case JUI_CURSOR_RESIZE_VERTICAL: name = IDC_SIZENS; break;
    case JUI_CURSOR_RESIZE_HORIZONTAL: name = IDC_SIZEWE; break;
    case JUI_CURSOR_CROSSHAIR: name = IDC_CROSS; break;
    case JUI_CURSOR_WAIT: name = IDC_WAIT; break;
    case JUI_CURSOR_PROGRESS: name = IDC_APPSTARTING; break;
    case JUI_CURSOR_NOT_ALLOWED: name = IDC_NO; break;
    case JUI_CURSOR_GRAB: name = IDC_HAND; break;
    case JUI_CURSOR_GRABBING: name = IDC_SIZEALL; break;
    case JUI_CURSOR_HELP: name = IDC_HELP; break;
    case JUI_CURSOR_HIDDEN: break;
    case JUI_CURSOR_RESIZE_NE_SW: name = IDC_SIZENESW; break;
    case JUI_CURSOR_RESIZE_NW_SE: name = IDC_SIZENWSE; break;
    case JUI_CURSOR_SPLIT_HORIZONTAL: name = IDC_SIZEWE; break;
    case JUI_CURSOR_SPLIT_VERTICAL: name = IDC_SIZENS; break;
    default: return false;
    }
    const auto next = name ? LoadCursorW(nullptr, name) : nullptr;
    if (name && !next) return false;
    const bool hidden = shape == JUI_CURSOR_HIDDEN;
    if (next == port->cursor && hidden == port->hideCursor) return true;
    port->cursor = next;
    port->hideCursor = hidden;
    // Apply immediately during capture, or while the pointer is over this port.
    POINT point{};
    const auto window = port->window;
    const auto hovered = GetCursorPos(&point) ? WindowFromPoint(point) : nullptr;
    if (GetCapture() == window || hovered == window || (hovered && IsChild(window, hovered))) {
        if (next || hidden) SetCursor(next);
        else SendMessageW(window, WM_SETCURSOR, reinterpret_cast<WPARAM>(window), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
    }
    return true;
}

bool jui_input_caret(JuiInputPort *port, int32_t x, int32_t y, int32_t width, int32_t height) {
    return owner(port) && !port->retired && jui_win32_input_caret(port->window, x, y, width, height);
}

bool jui_input_focus(JuiInputPort *port) {
    if (!owner(port) || !port->window || port->retired || !(port->flags & JUI_PORT_KEYS)) return false;
    const auto window = port->window;
    if (GetFocus() != window) SetFocus(window);
    return GetFocus() == window;
}

bool jui_input_focused(const JuiInputPort *port) {
    return owner(port) && port->window && !port->retired && GetFocus() == port->window;
}

bool jui_input_cancel_composition(JuiInputPort *port) {
    if (!owner(port) || !port->window || port->retired || !port->input.composing) return false;
    const auto window = port->window;
    const auto context = ImmGetContext(window);
    if (!context) return false;
    const bool canceled = ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0) != FALSE;
    ImmReleaseContext(window, context);
    return canceled;
}

int jui_input_wheel_units(bool horizontal) {
    UINT units = 3;
    SystemParametersInfoW(horizontal ? SPI_GETWHEELSCROLLCHARS : SPI_GETWHEELSCROLLLINES, 0, &units, 0);
    return units == WHEEL_PAGESCROLL ? -1 : int(units);
}
