#pragma once
#include <jui.h>
#include <windows.h>
#include <memory>
#include "frames/FrameSchedule.h"

// One child window, schedule and shared device slot for either canvas mode.
// A raw canvas carries no scene, painter, text cache or view callbacks.
struct JuiCanvas {
    DWORD owner = GetCurrentThreadId();
    HWND hwnd = nullptr;
    std::shared_ptr<JgeDevice> device;
    JgeSurface *surface = nullptr;
    jui::FrameSchedule schedule;
    JuiCanvasFrame frame = nullptr;
    void *frameState = nullptr;
    unsigned dispatches = 0;
    bool retired = false;
    bool managed = false;
    bool interactive = false;

    virtual ~JuiCanvas();
    virtual bool message(UINT, WPARAM, LPARAM, LRESULT &) { return false; }
    virtual void detached() {}
    JgeStatus createWindow(void *parent);
    JgeStatus resizeSurface(uint32_t width, uint32_t height);
    void releaseSurface();
};

namespace jui {
// A synchronous callback may close a parent, hide a view or destroy its
// canvas. Defer freeing the handle until all nested callbacks have returned.
struct CanvasDispatch {
    JuiCanvas &canvas;
    explicit CanvasDispatch(JuiCanvas &value) : canvas(value) { ++canvas.dispatches; }
    ~CanvasDispatch() { if (!--canvas.dispatches && canvas.retired) delete &canvas; }
};
inline JgeStatus canvasOwner(const JuiCanvas *canvas) {
    if (!canvas) return JGE_INVALID_ARGUMENT;
    return canvas->owner == GetCurrentThreadId() ? JGE_OK : JGE_WRONG_THREAD;
}
}
