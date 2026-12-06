#include <jui.h>
#include <windows.h>
#include <commctrl.h>
#include <new>

struct JuiTimer {
    HWND owner = nullptr;
    DWORD thread = GetCurrentThreadId();
    ULONGLONG due = 0;
    void (*callback)(void *) = nullptr;
    void *state = nullptr;
};

namespace {
LRESULT CALLBACK timerProc(HWND hwnd, UINT message, WPARAM word, LPARAM param, UINT_PTR id, DWORD_PTR data) {
    auto &timer = *reinterpret_cast<JuiTimer *>(data);
    if (message == WM_NCDESTROY) {
        jui_timer_cancel(&timer);
        RemoveWindowSubclass(hwnd, timerProc, id);
        timer.owner = nullptr;
    } else if (message == WM_TIMER && word == id) {
        // An old WM_TIMER may survive a cancel/rearm. Its arrival cannot fire
        // the new action before its own deadline.
        if (timer.callback && GetTickCount64() >= timer.due) {
            auto callback = timer.callback;
            auto state = timer.state;
            jui_timer_cancel(&timer);
            try { callback(state); } catch (...) {}
        }
        return 0;
    }
    return DefSubclassProc(hwnd, message, word, param);
}
}
bool jui_timer_pending(const JuiTimer *timer) {
    return timer && timer->thread == GetCurrentThreadId() && timer->callback;
}
void jui_timer_cancel(JuiTimer *timer) {
    if (!jui_timer_pending(timer)) return;
    if (timer->owner) KillTimer(timer->owner, reinterpret_cast<UINT_PTR>(timer));
    timer->callback = nullptr;
    timer->state = nullptr;
}
void jui_timer_destroy(JuiTimer *timer) {
    if (!timer || timer->thread != GetCurrentThreadId()) return;
    jui_timer_cancel(timer);
    if (timer->owner) RemoveWindowSubclass(timer->owner, timerProc, reinterpret_cast<UINT_PTR>(timer));
    delete timer;
}
JgeStatus jui_win32_after(void *owner, JuiTimer **slot, uint32_t delay, void (*callback)(void *), void *state) {
    const auto hwnd = static_cast<HWND>(owner);
    if (!slot || !hwnd || !callback || delay > USER_TIMER_MAXIMUM) return JGE_INVALID_ARGUMENT;
    if (GetWindowThreadProcessId(hwnd, nullptr) != GetCurrentThreadId() ||
        (*slot && (*slot)->thread != GetCurrentThreadId())) return JGE_WRONG_THREAD;
    if (!*slot) *slot = new (std::nothrow) JuiTimer;
    if (!*slot) return JGE_OUT_OF_MEMORY;
    auto &timer = **slot;
    const auto id = reinterpret_cast<UINT_PTR>(&timer);
    jui_timer_cancel(&timer);
    if (timer.owner != hwnd) {
        if (timer.owner) RemoveWindowSubclass(timer.owner, timerProc, id);
        timer.owner = nullptr;
        if (!SetWindowSubclass(hwnd, timerProc, id, id)) return JGE_PLATFORM_ERROR;
        timer.owner = hwnd;
    }
    if (!SetTimer(hwnd, id, delay, nullptr)) return JGE_PLATFORM_ERROR;
    timer.due = GetTickCount64() + delay;
    timer.callback = callback;
    timer.state = state;
    return JGE_OK;
}
