#pragma once

#include <jui.h>
#include <windows.h>
#include <atomic>

namespace jge::d3d11 {

// DXGI's wait consumes a frame permit. Keep the result until the surface's
// owner takes it, even if the posted wake arrives during a visibility change.
class FrameWait {
public:
    enum class Result : uint8_t { pending, signaled, timeout, failed };

    ~FrameWait() { close(); }
    JgeStatus arm(HANDLE event, HWND window, UINT message, WPARAM ticket) noexcept;
    bool armed() const noexcept { return armed_; }
    bool completed() const noexcept;
    Result take() noexcept;
    bool cancel() noexcept;
    void close() noexcept;

private:
    struct Notification {
        HWND window;
        UINT message;
        WPARAM ticket;
    };

    static void CALLBACK notify(PTP_CALLBACK_INSTANCE, void *, PTP_WAIT, TP_WAIT_RESULT) noexcept;

    Notification notification_{};
    PTP_WAIT wait_ = nullptr;
    std::atomic<Result> result_{Result::pending};
    bool armed_ = false;
};

// Private bridge used by JUI. The swap chain handle and the frame permit stay
// inside JGE. These functions run on the surface's owner thread.
JgeStatus queueFrameWake(JgeSurface *surface, HWND window, UINT message, WPARAM ticket) noexcept;
bool frameWakeCompleted(const JgeSurface *surface) noexcept;
void cancelFrameWake(JgeSurface *surface) noexcept;
// Geometry frames present synchronously: take the frame permit now, waiting
// at most `timeoutMs` for DXGI to release the previous frame. Cancels any
// armed wake first. JGE_NOT_READY means the permit did not arrive in time.
JgeStatus awaitFramePermit(JgeSurface *surface, DWORD timeoutMs) noexcept;

}
