#pragma once

#include <windows.h>

namespace jui {
// Compare against the actual HWND rather than assuming that the last requested
// rectangle was applied, or that another host has not moved the child since.
inline UINT childPlacementFlags(HWND child, int x, int y, int width, int height, UINT flags) noexcept {
    constexpr UINT unchanged = SWP_NOMOVE | SWP_NOSIZE;
    RECT rect{};
    if ((flags & unchanged) != unchanged && GetWindowRect(child, &rect)) {
        SetLastError(ERROR_SUCCESS);
        if (MapWindowPoints(nullptr, GetParent(child), reinterpret_cast<POINT *>(&rect), 2) ||
            GetLastError() == ERROR_SUCCESS) {
            if (rect.left == x && rect.top == y) flags |= SWP_NOMOVE;
            if (rect.right - rect.left == width && rect.bottom - rect.top == height) flags |= SWP_NOSIZE;
        }
    }
    const bool visible = (GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) != 0;
    if (visible) flags &= ~SWP_SHOWWINDOW;
    else flags &= ~SWP_HIDEWINDOW;
    return flags;
}

// Used only by placement paths that preserve sibling order and activation.
inline bool childPlacementNeeded(UINT flags) noexcept {
    constexpr UINT unchanged = SWP_NOMOVE | SWP_NOSIZE;
    return (flags & unchanged) != unchanged || (flags & (SWP_SHOWWINDOW | SWP_HIDEWINDOW));
}
}
