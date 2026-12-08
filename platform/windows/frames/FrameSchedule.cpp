#include "FrameSchedule.h"
#include "FramePerf.h"
#include "backends/d3d11/FrameWait.h"
#include <commctrl.h>
#include <new>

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

// A root wake groups immediate managed-canvas damage, not GPU permits.
// Keep this bounded: a large collection of expensive draws must not turn
// into one uninterruptible window message. No canvas pointers are retained.
constexpr unsigned rootBatchCapacity = 4;
constexpr UINT_PTR rootSubclassId = 1;
struct RootWake {
    HWND window = nullptr;
    WPARAM ticket = 0;
    ULONG_PTR windowClass = 0;
};
struct RootBatch {
    RootWake wakes[rootBatchCapacity]{};
    unsigned count = 0;
    WPARAM ticket = 0;
};
UINT rootMessage() noexcept {
    static const UINT value = RegisterWindowMessageW(L"Juicer.Jui.FrameSchedule.RootWake");
    return value;
}
bool liveWake(const RootWake &wake) noexcept {
    // Do not send private messages to unrelated windows if an HWND was reused.
    // Reuse by the same JUI class is rejected by the existing frame ticket.
    return wake.windowClass &&
        GetWindowThreadProcessId(wake.window, nullptr) == GetCurrentThreadId() &&
        GetClassLongPtrW(wake.window, GCW_ATOM) == wake.windowClass;
}
void forwardWake(const RootWake &wake) noexcept {
    if (liveWake(wake) &&
        !PostMessageW(wake.window, FrameSchedule::message, wake.ticket, 0))
        InvalidateRect(wake.window, nullptr, FALSE);
}
LRESULT CALLBACK rootProcedure(HWND hwnd, UINT received, WPARAM word, LPARAM param,
                               UINT_PTR id, DWORD_PTR data) noexcept {
    auto *batch = reinterpret_cast<RootBatch *>(data);
    if (received == WM_NCDESTROY) {
        const auto pending = *batch;
        RemoveWindowSubclass(hwnd, rootProcedure, id);
        delete batch;
        // A canvas may have been reparented before its former root died.
        // Its own schedule still owns the ticket; forward rather than lose it.
        for (unsigned i = 0; i < pending.count; ++i) {
            const auto &wake = pending.wakes[i];
            if (liveWake(wake) && GetAncestor(wake.window, GA_ROOT) != hwnd)
                forwardWake(wake);
        }
        return DefSubclassProc(hwnd, received, word, param);
    }
    if (received != rootMessage())
        return DefSubclassProc(hwnd, received, word, param);
    if (!batch->ticket || word != batch->ticket) return 0;
    perf::Scope timing(perf::Phase::rootDispatch);

    // Detach the snapshot before calling clients. A draw may destroy the
    // root, reparent a sibling, or request another frame. Never access batch
    // again after dispatching the first child callback.
    const auto pending = *batch;
    batch->count = 0;
    batch->ticket = 0;
    LARGE_INTEGER start{}, frequency{};
    const bool timed = QueryPerformanceFrequency(&frequency) && QueryPerformanceCounter(&start);
    bool yield = false;
    for (unsigned i = 0; i < pending.count; ++i) {
        const auto &wake = pending.wakes[i];
        if (!liveWake(wake)) continue;
        if (yield || GetAncestor(wake.window, GA_ROOT) != hwnd) {
            perf::event(perf::Event::rootForward);
            if (yield) perf::event(perf::Event::rootYield);
            forwardWake(wake);
            continue;
        }
        SendMessageW(wake.window, FrameSchedule::message, wake.ticket, 0);
        LARGE_INTEGER now{};
        // A single draw can exceed this budget; do not compound it with
        // sibling draws. Remaining work goes back through the message queue.
        yield = !timed || !QueryPerformanceCounter(&now) ||
            now.QuadPart - start.QuadPart >= frequency.QuadPart / 500;
    }
    return 0;
}
bool queueRootWake(HWND window, WPARAM ticket) noexcept {
    const auto root = GetAncestor(window, GA_ROOT);
    const auto message = rootMessage();
    const auto windowClass = GetClassLongPtrW(window, GCW_ATOM);
    if (!root || root == window || !message || !windowClass ||
        GetWindowThreadProcessId(root, nullptr) != GetCurrentThreadId()) return false;
    DWORD_PTR data = 0;
    RootBatch *batch = nullptr;
    if (GetWindowSubclass(root, rootProcedure, rootSubclassId, &data)) {
        batch = reinterpret_cast<RootBatch *>(data);
    } else {
        batch = new (std::nothrow) RootBatch;
        if (!batch) return false;
        if (!SetWindowSubclass(root, rootProcedure, rootSubclassId, reinterpret_cast<DWORD_PTR>(batch))) {
            delete batch;
            return false;
        }
    }
    // Replace a cancelled/renewed ticket for this HWND in the pending batch.
    for (unsigned i = 0; i < batch->count; ++i) {
        if (batch->wakes[i].window == window) {
            batch->wakes[i] = {window, ticket, windowClass};
            return true;
        }
    }
    if (batch->count == rootBatchCapacity) return false;
    if (!batch->ticket) {
        const auto rootTicket = nextTicket();
        if (!PostMessageW(root, message, rootTicket, 0)) return false;
        batch->ticket = rootTicket;
    }
    batch->wakes[batch->count++] = {window, ticket, windowClass};
    return true;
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

JgeStatus FrameSchedule::request(HWND window, uint32_t delay, bool coalesceRoot) noexcept {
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
    const bool grouped = coalesceRoot && queueRootWake(window, ticket);
    if (!grouped && !PostMessageW(window, message, ticket, 0))
        return JGE_PLATFORM_ERROR;
    if (mode_ == Mode::delayed)
        KillTimer(window, ticket_);
    ticket_ = ticket;
    mode_ = grouped ? Mode::rootPosted : Mode::posted;
    perf::event(grouped ? perf::Event::rootWake : perf::Event::directWake);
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
    // Exposure can consume a grouped wake early. This is also the fallback
    // if forwarding that wake could not post a message. The old ticket is
    // harmless when the root batch eventually arrives.
    if (mode_ == Mode::rootPosted) {
        clear();
        return true;
    }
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
