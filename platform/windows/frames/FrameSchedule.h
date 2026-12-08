#pragma once

#include <jui.h>
#include <windows.h>

namespace jui {

// One pending wake per drawing window. The owner thread handles requests,
// resize and cancellation. The DXGI wait only posts a message to that owner.
class FrameSchedule {
public:
    static constexpr UINT message = WM_APP + 1;

    bool pending() const noexcept { return mode_ != Mode::idle; }
    void invalidate(HWND window) const noexcept;
    JgeStatus request(HWND window, uint32_t delay = 0, bool coalesceRoot = false) noexcept;
    JgeStatus retry(HWND window, JgeSurface *surface) noexcept;
    bool dispatch(HWND window, UINT received, WPARAM ticket) noexcept;
    bool resumePaint() noexcept;
    void cancel(HWND window) noexcept;

private:
    enum class Mode : uint8_t { idle, posted, rootPosted, frame, retry, delayed };
    JgeStatus timer(HWND window, uint32_t delay, Mode mode) noexcept;
    void clear() noexcept;

    JgeSurface *waiting_ = nullptr;
    WPARAM ticket_ = 0;
    Mode mode_ = Mode::idle;
};

}
