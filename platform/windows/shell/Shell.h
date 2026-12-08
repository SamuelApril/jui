#pragma once
#include <windows.h>
#include <jui.h>
#include <string>
#include <oleacc.h>
#include "frames/FrameSchedule.h"

// The shell owns only its native host and caption GPU resources. Embedded
// content belongs to the caller, which must detach/destroy it before the shell.
struct JuiShell {
    JuiShellDesc desc{};
    std::wstring title;
    DWORD owner = GetCurrentThreadId();
    HWND window = nullptr, caption = nullptr, lastFocus = nullptr, focusTarget = nullptr;
    JgeDevice *device = nullptr;
    JgeSurface *surface = nullptr;
    jui::FrameSchedule frameSchedule;
    JuiPainter *painter = nullptr;
    JgeTexture *artwork = nullptr;
    IAccessible *accessible = nullptr;
    float artWidth = 0, artHeight = 0;
    UINT dpi = 96;
    uint32_t width = 0, height = 0, captionHeight = 0;
    int hovered = -1, pressed = -1;
    bool closing = false, destroying = false, notifying = false;
    bool captionDirty = true, captionPrepared = false;
    bool sizingLoop = false; // Between WM_ENTERSIZEMOVE and WM_EXITSIZEMOVE.
    JgeStatus graphicsStatus = JGE_OK;
    uint64_t presentedFrames = 0;
    ~JuiShell();
    int notify(uint32_t event) noexcept;
    void layout() noexcept;
    void restoreFocus() noexcept;
    void invalidate() noexcept;
    void paint() noexcept;
    JgeStatus drawCaption() noexcept;
    RECT button(int index) const noexcept;
    int buttonAt(POINT point) const noexcept;
    LRESULT hitTest(LPARAM param) const noexcept;
    void command(int index) noexcept;
    LRESULT accessibility(WPARAM) noexcept;
    void detachAccessibility() noexcept;
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM) noexcept;
};

namespace jui::shell {
JgeStatus ownerStatus(const JuiShell *) noexcept;
void maximizedClient(HWND, RECT &) noexcept;
}
