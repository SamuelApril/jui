#pragma once
#include <jui.h>
#include <windows.h>
#include <memory>

namespace jui {
// What lies behind a liquid-glass window: a live Windows Graphics Capture of
// its owner window on JUI's own Direct3D 11 device. Frames arrive on a
// capture thread, which only posts `message` to the glass window (coalesced);
// copying happens on the window's thread when it paints. Two frame buffers of
// the owner's size are the whole GPU cost, released when the window closes.
// Without Windows Graphics Capture (older Windows, a remote session) start
// fails and the slab shows its tint alone.
class OwnerCapture {
public:
    ~OwnerCapture();
    static std::unique_ptr<OwnerCapture> start(HWND owner, HWND glass, UINT message, JgeDevice *device) noexcept;
    // Copy the latest owner pixels under the glass window's client area into
    // target (BGRA8, client-sized). Pixels outside the owner become clear.
    // Returns false while no frame has arrived.
    bool copyUnder(HWND glass, JgeTexture *target) noexcept;
    void frameHandled() noexcept;

    struct State;
private:
    std::unique_ptr<State> state;
};
}
