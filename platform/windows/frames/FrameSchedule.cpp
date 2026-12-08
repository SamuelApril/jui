#include "FrameSchedule.h"
#include "FramePerf.h"
#include "backends/d3d11/FrameWait.h"

namespace jui {
namespace {
WPARAM nextTicket() noexcept {
    // A resize or hide can leave an already-posted message in the queue.
    // Tickets also distinguish a new window that reuses an HWND.
    thread_local WPARAM ticket = 0;
    if (!++ticket)
        ++ticket;
    return ticket;
}

}

void FrameSchedule::invalidate(HWND window) const noexcept {
    if (window && !pending())
        InvalidateRect(window, nullptr, FALSE);
}

JgeStatus FrameSchedule::timer(HWND window, uint32_t delay, Mode mode) noexcept {
    const auto ticket = nextTicket();
    if (!SetTimer(window, ticket, delay, nullptr))
        return JGE_PLATFORM_ERROR;
    ticket_ = ticket;
    mode_ = mode;
    return JGE_OK;
}

JgeStatus FrameSchedule::request(HWND window, uint32_t delay) noexcept {
    perf::event(perf::Event::request);
    if (!window)
        return JGE_INVALID_ARGUMENT;
    // New damage coalesces while DXGI owns the next wake. An immediate
    // caller can still advance an explicitly requested future callback.
    if (pending() && (mode_ != Mode::delayed || delay)) {
        perf::event(perf::Event::coalesced);
        return JGE_OK;
    }
    if (delay) {
        const auto status = timer(window, delay, Mode::delayed);
        if (status == JGE_OK) perf::event(perf::Event::delayedWake);
        return status;
    }
    const auto ticket = nextTicket();
    if (!PostMessageW(window, message, ticket, 0))
        return JGE_PLATFORM_ERROR;
    if (mode_ == Mode::delayed)
        KillTimer(window, ticket_);
    ticket_ = ticket;
    mode_ = Mode::posted;
    perf::event(perf::Event::directWake);
    return JGE_OK;
}

JgeStatus FrameSchedule::retry(HWND window, JgeSurface *surface) noexcept {
    perf::event(perf::Event::retry);
    if (!window)
        return JGE_INVALID_ARGUMENT;
    if (pending()) {
        perf::event(perf::Event::retryCoalesced);
        return JGE_OK;
    }
    if (surface) {
        const auto ticket = nextTicket();
        const auto status = jge::d3d11::queueFrameWake(surface, window, message, ticket);
        if (status == JGE_OK) {
            waiting_ = surface;
            ticket_ = ticket;
            mode_ = Mode::frame;
            perf::event(perf::Event::dxgiWake);
            return JGE_OK;
        }
        if (status != JGE_NOT_READY)
            return status;
    }
    // An operation such as Present can be busy with a permit already held.
    // A fresh DXGI signal is then unavailable. Back off before trying again.
    const auto status = timer(window, USER_TIMER_MINIMUM, Mode::retry);
    if (status == JGE_OK) perf::event(perf::Event::timerRetry);
    return status;
}

bool FrameSchedule::dispatch(HWND window, UINT received, WPARAM ticket) noexcept {
    if (ticket != ticket_ || !pending()) {
        perf::event(perf::Event::staleTicket);
        return false;
    }
    if (mode_ == Mode::retry || mode_ == Mode::delayed) {
        if (received != WM_TIMER)
            return false;
        KillTimer(window, ticket);
    } else if (received != message) {
        return false;
    }
    clear();
    perf::event(perf::Event::dispatch);
    return true;
}

bool FrameSchedule::resumePaint() noexcept {
    // The worker invalidates the region if its posted message cannot queue.
    // An exposure can also service an already-completed wait first.
    if (!waiting_ || !jge::d3d11::frameWakeCompleted(waiting_))
        return false;
    clear();
    return true;
}

void FrameSchedule::cancel(HWND window) noexcept {
    if (waiting_)
        jge::d3d11::cancelFrameWake(waiting_);
    if (window && (mode_ == Mode::retry || mode_ == Mode::delayed))
        KillTimer(window, ticket_);
    clear();
}

void FrameSchedule::clear() noexcept {
    waiting_ = nullptr;
    ticket_ = 0;
    mode_ = Mode::idle;
}

}
