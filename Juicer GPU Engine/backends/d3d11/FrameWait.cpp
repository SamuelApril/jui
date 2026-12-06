#include "FrameWait.h"

namespace jge::d3d11 {

void CALLBACK FrameWait::notify(PTP_CALLBACK_INSTANCE, void *context, PTP_WAIT, TP_WAIT_RESULT result) noexcept {
    auto &self = *static_cast<FrameWait *>(context);
    // Copy the destination before publishing completion. The owner can arm
    // this object again as soon as it consumes the result.
    const auto destination = self.notification_;
    self.result_.store(result == WAIT_OBJECT_0 ? Result::signaled :
                       result == WAIT_TIMEOUT ? Result::timeout : Result::failed, std::memory_order_release);
    if (!PostMessageW(destination.window, destination.message, destination.ticket, 0))
        InvalidateRect(destination.window, nullptr, FALSE);
}

JgeStatus FrameWait::arm(HANDLE event, HWND window, UINT message, WPARAM ticket) noexcept {
    if (!wait_) {
        wait_ = CreateThreadpoolWait(notify, this, nullptr);
        if (!wait_)
            return JGE_PLATFORM_ERROR;
    }
    notification_ = {window, message, ticket};
    result_.store(Result::pending, std::memory_order_relaxed);
    armed_ = true;
    // Recheck device health if a stalled or removed device stops signaling.
    // Ordinary frame pacing wakes directly on the DXGI handle.
    constexpr LONGLONG healthTimeout = -10'000'000LL; // One second in 100 ns units.
    LARGE_INTEGER due{};
    due.QuadPart = healthTimeout;
    FILETIME deadline{due.LowPart, DWORD(due.HighPart)};
    SetThreadpoolWait(wait_, event, &deadline);
    return JGE_OK;
}

bool FrameWait::completed() const noexcept {
    return armed_ && result_.load(std::memory_order_acquire) != Result::pending;
}

FrameWait::Result FrameWait::take() noexcept {
    const auto result = result_.load(std::memory_order_acquire);
    if (result != Result::pending)
        armed_ = false;
    return result;
}

bool FrameWait::cancel() noexcept {
    if (!armed_)
        return false;
    SetThreadpoolWait(wait_, nullptr, nullptr);
    // A queued callback may already own the DXGI grant. Collect it before
    // stopping this wait while keeping the swap chain alive.
    WaitForThreadpoolWaitCallbacks(wait_, FALSE);
    armed_ = false;
    return result_.load(std::memory_order_acquire) == Result::signaled;
}

void FrameWait::close() noexcept {
    if (!wait_)
        return;
    SetThreadpoolWait(wait_, nullptr, nullptr);
    WaitForThreadpoolWaitCallbacks(wait_, TRUE);
    CloseThreadpoolWait(wait_);
    armed_ = false;
    wait_ = nullptr;
}

}
