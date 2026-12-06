#include "Input.h"
#include <windowsx.h>

namespace jui::input {
namespace {
uint32_t mouseButtons(WPARAM flags) noexcept {
    return ((flags & MK_LBUTTON) ? JUI_BUTTON_LEFT : 0u) |
           ((flags & MK_RBUTTON) ? JUI_BUTTON_RIGHT : 0u) |
           ((flags & MK_MBUTTON) ? JUI_BUTTON_MIDDLE : 0u) |
           ((flags & MK_XBUTTON1) ? JUI_BUTTON_BACK : 0u) |
           ((flags & MK_XBUTTON2) ? JUI_BUTTON_FORWARD : 0u);
}

bool modernPointer(const Target &target, UINT message, WPARAM word) {
    JuiInputEvent event{};
    event.modifiers = modifiers();
    event.data.pointer = {};
    auto &data = event.data.pointer;
    data.id = GET_POINTERID_WPARAM(word);
    data.pressure = -1.f;
    if (message == WM_POINTERCAPTURECHANGED) {
        event.kind = JUI_INPUT_CAPTURE_LOST;
        return target.emit(event);
    }
    POINTER_INFO info{};
    if (!GetPointerInfo(data.id, &info))
        return false;
    data.device = info.pointerType == PT_TOUCH ? JUI_POINTER_TOUCH :
                  info.pointerType == PT_PEN ? JUI_POINTER_PEN : JUI_POINTER_MOUSE;
    if (info.pointerFlags & POINTER_FLAG_PRIMARY) data.flags |= JUI_POINTER_PRIMARY;
    if (info.pointerFlags & POINTER_FLAG_INRANGE) data.flags |= JUI_POINTER_IN_RANGE;
    if (info.pointerFlags & POINTER_FLAG_INCONTACT) data.flags |= JUI_POINTER_IN_CONTACT;
    POINT point = info.ptPixelLocation;
    if (!ScreenToClient(target.window, &point))
        return false;
    data.x = point.x; data.y = point.y;
    const uint32_t masks[]{POINTER_FLAG_FIRSTBUTTON, POINTER_FLAG_SECONDBUTTON, POINTER_FLAG_THIRDBUTTON,
                           POINTER_FLAG_FOURTHBUTTON, POINTER_FLAG_FIFTHBUTTON};
    for (size_t i = 0; i < sizeof(masks) / sizeof(*masks); ++i)
        if (info.pointerFlags & masks[i])
            data.buttons |= 1u << i;
    if (info.ButtonChangeType != POINTER_CHANGE_NONE) {
        const auto index = (unsigned(info.ButtonChangeType) - 1u) / 2u;
        if (index < 5) data.button = 1u << index;
    }
    if (info.pointerType == PT_PEN) {
        POINTER_PEN_INFO pen{};
        if (GetPointerPenInfo(data.id, &pen) && (pen.penMask & PEN_MASK_PRESSURE))
            data.pressure = pen.pressure / 1024.f;
    } else if (info.pointerType == PT_TOUCH) {
        POINTER_TOUCH_INFO touch{};
        if (GetPointerTouchInfo(data.id, &touch) && (touch.touchMask & TOUCH_MASK_PRESSURE))
            data.pressure = touch.pressure / 1024.f;
    }
    if (info.pointerFlags & POINTER_FLAG_CANCELED)
        event.kind = JUI_INPUT_CANCEL;
    else if (message == WM_POINTERWHEEL || message == WM_POINTERHWHEEL) {
        event.kind = JUI_INPUT_WHEEL;
        (message == WM_POINTERWHEEL ? data.wheel_y : data.wheel_x) =
            float(GET_WHEEL_DELTA_WPARAM(word)) / WHEEL_DELTA;
    } else {
        switch (message) {
        case WM_POINTERDOWN: event.kind = JUI_INPUT_POINTER_DOWN; break;
        case WM_POINTERUP: event.kind = JUI_INPUT_POINTER_UP; break;
        case WM_POINTERENTER: event.kind = JUI_INPUT_POINTER_ENTER; break;
        case WM_POINTERLEAVE: event.kind = JUI_INPUT_POINTER_LEAVE; break;
        default: event.kind = JUI_INPUT_POINTER_MOVE; break;
        }
    }
    return target.emit(event);
}
}

bool pointer(const Target &target, UINT message, WPARAM word, LPARAM parameter) {
    JuiInputEvent event{};
    event.data.pointer = {};
    auto &data = event.data.pointer;
    data.device = JUI_POINTER_MOUSE;
    data.flags = JUI_POINTER_PRIMARY;
    data.pressure = -1.f;
    switch (message) {
    case WM_POINTERDOWN: case WM_POINTERUP: case WM_POINTERUPDATE: case WM_POINTERENTER:
    case WM_POINTERLEAVE: case WM_POINTERCAPTURECHANGED: case WM_POINTERWHEEL: case WM_POINTERHWHEEL:
        return modernPointer(target, message, word);
    case WM_CANCELMODE: event.kind = JUI_INPUT_CANCEL; break;
    case WM_CAPTURECHANGED: event.kind = JUI_INPUT_CAPTURE_LOST; break;
    case WM_MOUSELEAVE:
        target.state.tracking_mouse = false;
        event.kind = JUI_INPUT_POINTER_LEAVE;
        break;
    case WM_MOUSEMOVE: event.kind = JUI_INPUT_POINTER_MOVE; break;
    case WM_CONTEXTMENU: {
        event.kind = JUI_INPUT_CONTEXT_MENU;
        event.modifiers = modifiers();
        POINT point{GET_X_LPARAM(parameter), GET_Y_LPARAM(parameter)};
        if (point.x == -1 && point.y == -1) data.flags |= JUI_POINTER_KEYBOARD_MENU;
        else {
            if (!ScreenToClient(target.window, &point)) return false;
            data.x = point.x;
            data.y = point.y;
        }
        return target.emit(event);
    }
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: event.kind = JUI_INPUT_WHEEL; break;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN:
        event.kind = JUI_INPUT_POINTER_DOWN; break;
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: case WM_XBUTTONUP:
        event.kind = JUI_INPUT_POINTER_UP; break;
    case WM_LBUTTONDBLCLK: case WM_RBUTTONDBLCLK: case WM_MBUTTONDBLCLK: case WM_XBUTTONDBLCLK:
        event.kind = JUI_INPUT_POINTER_DOUBLE_CLICK; break;
    default: return false;
    }
    event.modifiers = modifiers();
    if (event.kind == JUI_INPUT_CANCEL || event.kind == JUI_INPUT_CAPTURE_LOST ||
        event.kind == JUI_INPUT_POINTER_LEAVE)
        return target.emit(event);
    data.flags |= JUI_POINTER_IN_RANGE;
    // Recorded mouse modifier bits belong to this event, even when the
    // corresponding key changed later in the message queue.
    event.modifiers &= ~(JUI_MOD_SHIFT | JUI_MOD_CONTROL);
    if (word & MK_SHIFT) event.modifiers |= JUI_MOD_SHIFT;
    if (word & MK_CONTROL) event.modifiers |= JUI_MOD_CONTROL;
    data.buttons = mouseButtons(word);
    POINT point{GET_X_LPARAM(parameter), GET_Y_LPARAM(parameter)};
    if (event.kind == JUI_INPUT_WHEEL) {
        if (!ScreenToClient(target.window, &point))
            return false;
        (message == WM_MOUSEWHEEL ? data.wheel_y : data.wheel_x) =
            float(GET_WHEEL_DELTA_WPARAM(word)) / WHEEL_DELTA;
    }
    data.x = point.x; data.y = point.y;
    if (message == WM_MOUSEMOVE && !target.state.tracking_mouse) {
        RECT bounds{};
        if (GetClientRect(target.window, &bounds) && PtInRect(&bounds, point)) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, target.window, 0};
            target.state.tracking_mouse = TrackMouseEvent(&track) != FALSE;
            if (target.state.tracking_mouse) {
                event.kind = JUI_INPUT_POINTER_ENTER;
                target.emit(event);
                event.kind = JUI_INPUT_POINTER_MOVE;
            }
        }
    }
    switch (message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK: data.button = JUI_BUTTON_LEFT; break;
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK: data.button = JUI_BUTTON_RIGHT; break;
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK: data.button = JUI_BUTTON_MIDDLE; break;
    case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_XBUTTONDBLCLK:
        data.button = GET_XBUTTON_WPARAM(word) == XBUTTON1 ? JUI_BUTTON_BACK : JUI_BUTTON_FORWARD;
        if (target.emit(event)) { target.result = TRUE; return true; }
        return false;
    }
    return target.emit(event);
}
}
