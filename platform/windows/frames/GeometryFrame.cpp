// Thread-local geometry frames. See GeometryFrame.h for the sequence.
#include "GeometryFrame.h"
#include "FramePerf.h"
#include "backends/d3d11/Composition.h"
#include <jui.h>
#include <dwmapi.h>
#include <algorithm>
#include <vector>

namespace jui::geometry {
namespace {
struct Frame {
    unsigned depth = 0;
    bool aligned = false;
    // Enlisted windows in placement order: parents before the children they
    // place, so an outer form never presents after its nested canvases.
    std::vector<HWND> windows;
};
thread_local Frame frame;
}

UINT frameMessage() noexcept {
    static const UINT message = RegisterWindowMessageW(L"JUI.GeometryFrame");
    return message;
}

void begin(bool aligned) noexcept {
    if (frame.depth++ == 0) {
        frame.aligned = false;
        frame.windows.clear();
        perf::event(perf::Event::geometryFrame);
        // Hold composition commits: every move and repaint of this frame is
        // published by the single Commit in end().
        jge::d3d11::composition::defer();
    }
    // Align at most once per frame, and only for the gesture that asks.
    if (aligned && !frame.aligned) {
        frame.aligned = true;
        // Start the step right after a composition so layout, placement and
        // every Present fit in one refresh interval. Without composition
        // (remote sessions without DWM), there is nothing to wait for.
        BOOL composed = FALSE;
        if (SUCCEEDED(DwmIsCompositionEnabled(&composed)) && composed) DwmFlush();
    }
}

bool active() noexcept { return frame.depth != 0; }

bool enlist(HWND window) noexcept {
    if (!frame.depth || !window) return false;
    if (std::find(frame.windows.begin(), frame.windows.end(), window) != frame.windows.end()) return true;
    try {
        frame.windows.push_back(window);
    } catch (...) {
        return false; // The caller falls back to its scheduled paint.
    }
    return true;
}

void end() noexcept {
    if (!frame.depth || --frame.depth) return;
    // Presenting can resize nothing in this frame; a window that changes
    // geometry while presenting schedules its own paint as usual.
    auto windows = std::move(frame.windows);
    frame.windows.clear();
    const auto message = frameMessage();
    for (const auto window : windows) {
        // A placement callback may have destroyed the window. Same-thread
        // SendMessage calls the window procedure directly. Hidden windows
        // still receive the message: each one keeps its damage pending (or
        // schedules it) exactly as an ordinary request would.
        if (!IsWindow(window)) continue;
        perf::event(perf::Event::geometryPresent);
        SendMessageW(window, message, 0, 0);
    }
    // Reuse the vector's storage for the next frame.
    windows.clear();
    if (frame.windows.empty()) frame.windows.swap(windows);
    // One atomic screen update: window geometry and every presented surface.
    jge::d3d11::composition::flush();
}

}

void jui_win32_geometry_begin(bool aligned) { jui::geometry::begin(aligned); }
void jui_win32_geometry_end(void) { jui::geometry::end(); }
