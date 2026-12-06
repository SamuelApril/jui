#pragma once

#include "host/Window.h"

namespace JuiTest {
// Synthetic moves have no real pointer in the client area. Route the same
// normalized event without starting Win32 tracking against the desktop cursor.
inline bool hover(JuiWindow &window, int x, int y) {
    JuiInputEvent event{};
    event.kind = JUI_INPUT_POINTER_MOVE;
    event.data.pointer.x = x;
    event.data.pointer.y = y;
    event.data.pointer.device = JUI_POINTER_MOUSE;
    event.data.pointer.flags = JUI_POINTER_PRIMARY | JUI_POINTER_IN_RANGE;
    return window.routeInput(event);
}
}
