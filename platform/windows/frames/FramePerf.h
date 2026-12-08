#pragma once

#include <windows.h>
#include <cstdint>
#include <cstdio>

namespace jui::perf {

// Opt-in, owner-thread-only diagnostics. No allocations, locks, clock reads
// or output in the disabled path after the first environment lookup.
// Timings are inclusive (nested phases must not be added together).
enum class Phase : unsigned {
    refresh, layout, arrange, slots, windowResize, windowPaint,
    windowTarget, windowRender, windowPresent,
    canvasLayout, canvasFrame, canvasTarget, canvasReady, canvasRecord,
    clientDraw, canvasSubmit, canvasPresent, rootDispatch, relayout, redraw, dividerLayout, count
};
enum class Event : unsigned {
    request, coalesced, directWake, rootWake, delayedWake, retry,
    retryCoalesced, dxgiWake, timerRetry, dispatch, staleTicket,
    rootForward, rootYield, windowBusy, canvasBusy, windowResizeError,
    canvasResizeError, windowPresentOk, canvasPresentOk, dividerMove, dividerChanged, nativePlacement, slotCallback, geometryDeferred, geometryReplay, windowDeviceRecovery, canvasDeviceRecovery, count
};
inline constexpr const char *phaseNames[] = {
    "refresh", "layout", "arrange", "slots", "window_resize", "window_paint",
    "window_target", "window_render", "window_present",
    "canvas_layout", "canvas_frame", "canvas_target", "canvas_ready", "canvas_record",
    "client_draw", "canvas_submit", "canvas_present", "root_dispatch", "relayout", "redraw", "divider_layout"
};
inline constexpr const char *eventNames[] = {
    "request", "coalesced", "direct_wake", "root_enqueue", "delayed_wake", "retry",
    "retry_coalesced", "dxgi_wake", "timer_retry", "dispatch", "ignored_dispatch",
    "root_forward", "root_yield", "window_busy", "canvas_busy", "window_resize_error",
    "canvas_resize_error", "window_present_ok", "canvas_present_ok", "divider_move", "divider_changed", "native_placement", "slot_callback", "geometry_deferred", "geometry_replay", "window_device_recovery", "canvas_device_recovery"
};
static_assert(sizeof(phaseNames) / sizeof(*phaseNames) == unsigned(Phase::count));
static_assert(sizeof(eventNames) / sizeof(*eventNames) == unsigned(Event::count));
inline int64_t frequency() noexcept {
    static const int64_t value = []() noexcept -> int64_t {
        wchar_t flag[2]{};
        LARGE_INTEGER rate{};
        return GetEnvironmentVariableW(L"JUI_PERF_TRACE", flag, 2) == 1 && flag[0] == L'1' &&
            QueryPerformanceFrequency(&rate) ? rate.QuadPart : 0;
    }();
    return value;
}
inline int64_t now() noexcept {
    LARGE_INTEGER value{};
    return QueryPerformanceCounter(&value) ? value.QuadPart : 0;
}
struct Timing {
    uint64_t calls = 0, ticks = 0, maximum = 0, slow = 0;
};
struct Counters {
    Timing timing[unsigned(Phase::count)]{};
    uint64_t events[unsigned(Event::count)]{};
    int64_t since = 0;
    unsigned depth = 0;
};
inline Counters &counters() noexcept {
    thread_local Counters value{};
    return value;
}
inline void event(Event id) noexcept {
    if (frequency()) ++counters().events[unsigned(id)];
}
inline void report(Counters &data, int64_t end, int64_t rate) noexcept {
    if (end - data.since < rate) return;
    // Snapshot/reset before output. Debugger I/O is deliberately outside
    // measured phases, but can still perturb the application when enabled.
    const auto snapshot = data;
    data = {};
    data.since = end;
    char line[256];
    const double ms = 1000. / double(rate);
    const auto tid = static_cast<unsigned long>(GetCurrentThreadId());
    for (unsigned i = 0; i < unsigned(Phase::count); ++i) {
        const auto &t = snapshot.timing[i];
        if (!t.calls) continue;
        std::snprintf(line, sizeof(line),
            "JUI_PERF thread=%lu phase=%s calls=%llu total_ms=%.3f max_ms=%.3f slow_60hz=%llu\n",
            tid, phaseNames[i], static_cast<unsigned long long>(t.calls),
            double(t.ticks) * ms, double(t.maximum) * ms, static_cast<unsigned long long>(t.slow));
        OutputDebugStringA(line);
    }
    for (unsigned i = 0; i < unsigned(Event::count); ++i) {
        if (!snapshot.events[i]) continue;
        std::snprintf(line, sizeof(line), "JUI_PERF thread=%lu event=%s count=%llu\n",
            tid, eventNames[i], static_cast<unsigned long long>(snapshot.events[i]));
        OutputDebugStringA(line);
    }
}
class Scope {
    Phase phase_;
    int64_t rate_ = frequency(), start_ = 0;
public:
    explicit Scope(Phase phase) noexcept : phase_(phase) {
        if (!rate_) return;
        start_ = now();
        auto &data = counters();
        if (!data.since) data.since = start_;
        ++data.depth;
    }
    ~Scope() noexcept {
        if (!rate_) return;
        const auto end = now();
        auto &data = counters();
        if (start_ && end >= start_) {
            const auto elapsed = uint64_t(end - start_);
            auto &t = data.timing[unsigned(phase_)];
            ++t.calls;
            t.ticks += elapsed;
            if (elapsed > t.maximum) t.maximum = elapsed;
            if (double(elapsed) * 60. >= double(rate_)) ++t.slow;
        }
        if (!--data.depth && end && data.since) report(data, end, rate_);
    }
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;
};
template<class Work> decltype(auto) measure(Phase phase, Work &&work) {
    Scope timing(phase);
    return work();
}

}
