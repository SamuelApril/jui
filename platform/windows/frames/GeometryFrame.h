#pragma once

#include <windows.h>

// Geometry frames: one interactive layout change (a divider step, a window
// resize step, a drawer drag) becomes one composed frame.
//
// Each JUI drawing window owns a separate flip-model swap chain. Moving or
// sizing an HWND takes effect at the compositor's next frame, but the new
// contents only arrive after that window's scheduled paint. Between the two,
// DWM shows the old buffer at the new rectangle: text and scrollbars appear
// to shake. A geometry frame closes that gap the way Flutter's Windows
// embedder does (it blocks WM_SIZE until a frame of the new size exists):
//
//   1. An aligned frame first waits for the compositor (DwmFlush), so the
//      whole step starts at the beginning of a refresh interval.
//   2. Layout and child placement run as before. Every host or canvas whose
//      client size changes enlists its HWND instead of scheduling a paint.
//   3. When the outermost frame ends, each enlisted window renders and
//      presents synchronously (frameMessage), waiting briefly for its DXGI
//      frame permit. Geometry and pixels then reach the same composition.
//
// Frames nest; only the outermost one aligns and presents. A window that
// cannot present in time falls back to its normal scheduled paint.
namespace jui::geometry {

// Begin a frame. `aligned` waits for the compositor once (pointer-driven
// gestures); keyboard steps and programmatic placement pass false.
void begin(bool aligned) noexcept;
// End a frame. The outermost end presents every enlisted window.
void end() noexcept;
// True while a frame is open on this thread.
bool active() noexcept;
// Record that `window` changed size inside the current frame. Returns false
// when no frame is open, in which case the caller schedules its own paint.
bool enlist(HWND window) noexcept;
// The private message sent to each enlisted window when the frame ends. A
// window that handles it renders and presents before returning.
UINT frameMessage() noexcept;
// Bound for waiting on a DXGI frame permit inside a geometry frame.
constexpr DWORD permitWaitMs = 40;

struct Scope {
    explicit Scope(bool aligned) noexcept { begin(aligned); }
    ~Scope() { end(); }
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;
};

}
