// C++ owner-thread timer over jui_win32_after, and owner-scoped deferred
// calls over jui::post. The thread's shared dispatch
// window owns the OS timer, so callers need no window of their own. The
// dispatch reference and the timer record are acquired on first start.
#include <jui.h>
#include <windows.h>
#include <chrono>

namespace jui {
Timer::Timer(Task callback, uint32_t interval_ms, bool repeating) noexcept
    : callback_(std::move(callback)), interval_(interval_ms), repeating_(repeating) {}

Timer::~Timer() {
    if (timer_) jui_timer_destroy(timer_);
}

bool Timer::start() noexcept {
    if (!callback_) return false;
    if (!dispatch_) dispatch_ = uiDispatch();
    if (!dispatch_) return false;
    return jui_win32_after(jui_win32_dispatch_window(dispatch_.get()), &timer_, interval_, fire, this) == JGE_OK;
}

void Timer::stop() noexcept {
    if (timer_) jui_timer_cancel(timer_);
}

bool Timer::active() const noexcept {
    return jui_timer_pending(timer_);
}

void Timer::fire(void *state) noexcept {
    auto &self = *static_cast<Timer *>(state);
    // Rearm first. The callback may stop the timer or destroy its owner, so
    // nothing touches `self` after the call.
    if (self.repeating_) self.start();
    if (auto callback = self.callback_) {
        try { callback(); } catch (...) {}
    }
}

Deferred::~Deferred() {
    // A sender blocked on a full queue stops retrying, and queued wrappers
    // see the owner is gone when they run.
    if (alive_) alive_->closed.store(true, std::memory_order_relaxed);
    alive_.reset();
}

bool Deferred::prepare() noexcept {
    try {
        if (!alive_) alive_ = std::make_shared<Token>();
        if (!dispatch_) dispatch_ = uiDispatch();
        return bool(dispatch_);
    } catch (...) { return false; }
}

bool Deferred::post(Task task) noexcept {
    if (!task || !prepare()) return false;
    // The owner thread cannot wait for space: it is the thread that drains it.
    try {
        std::weak_ptr<Token> owner = alive_;
        return jui::post(dispatch_, [owner = std::move(owner), task = std::move(task)] {
            if (!owner.expired()) task();
        });
    } catch (...) { return false; }
}

Deferred::Sender Deferred::sender() noexcept {
    Sender sender;
    if (prepare()) {
        sender.owner_ = alive_;
        sender.dispatch_ = dispatch_;
    }
    return sender;
}

bool Deferred::Sender::post(Task task) const noexcept {
    if (!task || !dispatch_) return false;
    try {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        for (;;) {
            const auto owner = owner_.lock();
            if (!owner || owner->closed.load(std::memory_order_relaxed)) return false;
            if (jui::post(dispatch_, [weak = owner_, task] { if (!weak.expired()) task(); })) return true;
            // A full queue drains as the owner pumps messages. Give up if it
            // stays full, rather than block a worker the owner may wait for.
            if (std::chrono::steady_clock::now() >= deadline) return false;
            Sleep(5);
        }
    } catch (...) { return false; }
}
}
