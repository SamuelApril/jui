#include <jui.h>
#include <windows.h>
#include <atomic>
#include <deque>
#include <mutex>
#include <new>

namespace {
constexpr wchar_t windowClass[] = L"Jui.Dispatch";
constexpr UINT dispatchMessage = WM_APP + 1;
constexpr UINT_PTR dispatchTimer = 1;
constexpr size_t capacity = 256;
// Posted messages precede input, paint and timer messages in a normal pump.
// Give those lower-priority messages an opportunity during sustained backlog.
constexpr unsigned postedBurstLimit = 8;
constexpr unsigned waitBurstLimit = 4;
enum class Wake { none, posted, timer };
struct Task {
    JuiDispatchTask run;
    void *state;
    JuiDispatchTask dispose;
};
void dispose(Task task) noexcept {
    try { if (task.dispose) task.dispose(task.state); }
    catch (...) {}
}
}

struct JuiHandleWait {
    JuiDispatch *dispatch;
    JuiDispatchTask callback;
    void *context;
    PTP_WAIT wait = nullptr;
    JuiHandleWait *next = nullptr; // Protected by dispatch->mutex.
    bool armed = false;            // Owner thread only.

    static void CALLBACK ready(PTP_CALLBACK_INSTANCE, void *, PTP_WAIT, TP_WAIT_RESULT) noexcept;
};

struct JuiDispatch {
    DWORD thread = GetCurrentThreadId();
    std::atomic_uint refs{1};
    std::mutex mutex;
    std::deque<Task> queue;
    JuiHandleWait *readyWaits = nullptr, *readyTail = nullptr;
    HWND window = nullptr;
    Wake scheduled = Wake::none;
    unsigned postedBurst = 0, waitBurst = 0;

    // The lock covers admission and wakeup, so close cannot recycle the
    // destination HWND while another thread is posting.
    bool wake() {
        // Yield through the timer only when this pump has input or paint
        // waiting behind the posted backlog; otherwise the timer would add a
        // 10-16 ms gap for nothing. GetQueueStatus reads the calling thread,
        // so only the owner thread's continuation can take this branch.
        if (postedBurst >= postedBurstLimit && GetCurrentThreadId() == thread &&
            HIWORD(GetQueueStatus(QS_INPUT | QS_PAINT)) &&
            SetTimer(window, dispatchTimer, USER_TIMER_MINIMUM, nullptr)) {
            scheduled = Wake::timer;
            return true;
        }
        if (PostMessageW(window, dispatchMessage, 0, 0)) {
            scheduled = Wake::posted;
            return true;
        }
        if (SetTimer(window, dispatchTimer, USER_TIMER_MINIMUM, nullptr)) {
            scheduled = Wake::timer;
            return true;
        }
        scheduled = Wake::none;
        return false;
    }

    void receive(Wake received) {
        bool first = true;
        for (;;) {
            Task task{};
            bool canYield;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (!window) return;
                if (first) {
                    // A leftover message of the other wake type is not ours.
                    if (scheduled != received) return;
                    if (received == Wake::timer) {
                        KillTimer(window, dispatchTimer);
                        postedBurst = 0;
                    } else if (postedBurst < postedBurstLimit) {
                        ++postedBurst;
                    } else if (!HIWORD(GetQueueStatus(QS_INPUT | QS_PAINT))) {
                        postedBurst = 0; // Nothing waited; start a new burst.
                    }
                    scheduled = Wake::none;
                    first = false;
                } else if (scheduled != Wake::none) {
                    // A producer or nested pump scheduled work while we ran
                    // the fallback callback. Do not consume its wake here.
                    return;
                }
                if (readyWaits && (queue.empty() || waitBurst < waitBurstLimit)) {
                    auto *wait = readyWaits;
                    readyWaits = wait->next;
                    if (!readyWaits) readyTail = nullptr;
                    wait->next = nullptr;
                    wait->armed = false;
                    task = {wait->callback, wait->context, nullptr};
                    if (waitBurst < waitBurstLimit) ++waitBurst;
                } else {
                    if (queue.empty()) {
                        postedBurst = waitBurst = 0;
                        return;
                    }
                    task = queue.front();
                    queue.pop_front();
                    waitBurst = 0;
                }
                // Publish the next wake before running user code. A callback
                // can enter a nested dialog loop that also needs completions.
                // An empty queue needs no continuation; the next producer
                // will wake it in the usual way.
                if (queue.empty() && !readyWaits) {
                    postedBurst = waitBurst = 0;
                    canYield = true;
                } else {
                    canYield = wake();
                }
            }
            try { task.run(task.state); } catch (...) {}
            dispose(task);
            // Only drain synchronously if neither wake mechanism succeeded.
            if (canYield) return;
        }
    }

    static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM word, LPARAM param) noexcept {
        if (message == WM_NCCREATE) {
            const auto create = reinterpret_cast<const CREATESTRUCTW *>(param);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        } else if (message == dispatchMessage || (message == WM_TIMER && word == dispatchTimer)) {
            auto *target = jui_dispatch_retain(reinterpret_cast<JuiDispatch *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)));
            if (target) {
                try { target->receive(message == WM_TIMER ? Wake::timer : Wake::posted); } catch (...) {}
                jui_dispatch_release(target);
            }
            return 0;
        }
        return DefWindowProcW(hwnd, message, word, param);
    }
};

void CALLBACK JuiHandleWait::ready(PTP_CALLBACK_INSTANCE, void *context, PTP_WAIT, TP_WAIT_RESULT result) noexcept {
    if (result != WAIT_OBJECT_0) return;
    auto *wait = static_cast<JuiHandleWait *>(context);
    auto &dispatch = *wait->dispatch;
    std::lock_guard<std::mutex> lock(dispatch.mutex);
    if (!dispatch.window) return;
    // Each wait already owns a completion node. It can still publish when
    // the bounded worker task queue is full, without allocating on wakeup.
    wait->next = nullptr;
    if (dispatch.readyTail) dispatch.readyTail->next = wait;
    else dispatch.readyWaits = wait;
    dispatch.readyTail = wait;
    if (dispatch.scheduled == Wake::none) dispatch.wake();
}

JgeStatus jui_win32_dispatch_create(JuiDispatch **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    try {
        const auto module = GetModuleHandleW(nullptr);
        static const auto registered = [module] {
            WNDCLASSW descriptor{};
            descriptor.hInstance = module;
            descriptor.lpszClassName = windowClass;
            descriptor.lpfnWndProc = JuiDispatch::procedure;
            return RegisterClassW(&descriptor) != 0;
        }();
        if (!registered) return JGE_PLATFORM_ERROR;
        auto *dispatch = new JuiDispatch;
        dispatch->window = CreateWindowExW(0, windowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, module, dispatch);
        if (!dispatch->window) { delete dispatch; return JGE_PLATFORM_ERROR; }
        // The HWND owns a reference until the owner explicitly closes it.
        *out = jui_dispatch_retain(dispatch);
        return JGE_OK;
    } catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
    catch (...) { return JGE_PLATFORM_ERROR; }
}

JuiDispatch *jui_dispatch_retain(JuiDispatch *dispatch) {
    if (dispatch) dispatch->refs.fetch_add(1, std::memory_order_relaxed);
    return dispatch;
}
void jui_dispatch_release(JuiDispatch *dispatch) {
    if (dispatch && dispatch->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) delete dispatch;
}
void *jui_win32_dispatch_window(const JuiDispatch *dispatch) {
    return dispatch && dispatch->thread == GetCurrentThreadId() ? dispatch->window : nullptr;
}
void jui_dispatch_close(JuiDispatch *dispatch) {
    if (!jui_win32_dispatch_window(dispatch)) return;
    HWND window;
    {
        std::lock_guard<std::mutex> lock(dispatch->mutex);
        window = dispatch->window;
        dispatch->window = nullptr;
        dispatch->scheduled = Wake::none;
    }
    DestroyWindow(window);
    // Disposal can release other owned tasks. Each one runs outside the lock.
    while (!dispatch->queue.empty()) {
        const auto task = dispatch->queue.front();
        dispatch->queue.pop_front();
        dispose(task);
    }
    jui_dispatch_release(dispatch);
}
JgeStatus jui_dispatch_post(JuiDispatch *dispatch, JuiDispatchTask run, void *state, JuiDispatchTask disposeTask) {
    if (!dispatch || !run) return JGE_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(dispatch->mutex);
        if (!dispatch->window) return JGE_INVALID_ARGUMENT;
        if (dispatch->queue.size() >= capacity) return JGE_LIMIT;
        dispatch->queue.push_back({run, state, disposeTask});
        if (dispatch->scheduled != Wake::none || dispatch->wake()) return JGE_OK;
        dispatch->queue.pop_back();
        return JGE_PLATFORM_ERROR;
    } catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
    catch (...) { return JGE_PLATFORM_ERROR; }
}

JgeStatus jui_win32_wait_create(JuiDispatch *dispatch, JuiDispatchTask callback, void *state, JuiHandleWait **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!jui_win32_dispatch_window(dispatch) || !callback) return JGE_INVALID_ARGUMENT;
    auto *wait = new (std::nothrow) JuiHandleWait{dispatch, callback, state};
    if (!wait) return JGE_OUT_OF_MEMORY;
    wait->wait = CreateThreadpoolWait(JuiHandleWait::ready, wait, nullptr);
    if (!wait->wait) {
        delete wait;
        return JGE_PLATFORM_ERROR;
    }
    jui_dispatch_retain(dispatch);
    *out = wait;
    return JGE_OK;
}

JgeStatus jui_win32_wait_arm(JuiHandleWait *wait, void *handle) {
    if (!wait || !handle || handle == INVALID_HANDLE_VALUE || !jui_win32_dispatch_window(wait->dispatch))
        return JGE_INVALID_ARGUMENT;
    jui_handle_wait_cancel(wait);
    wait->armed = true;
    SetThreadpoolWait(wait->wait, handle, nullptr);
    return JGE_OK;
}

bool jui_handle_wait_pending(const JuiHandleWait *wait) {
    return wait && jui_win32_dispatch_window(wait->dispatch) && wait->armed;
}

void jui_handle_wait_cancel(JuiHandleWait *wait) {
    if (!wait || wait->dispatch->thread != GetCurrentThreadId() || !wait->armed) return;
    SetThreadpoolWait(wait->wait, nullptr, nullptr);
    WaitForThreadpoolWaitCallbacks(wait->wait, TRUE);
    // A wait that completed before cancellation may still be waiting for UI delivery.
    auto &dispatch = *wait->dispatch;
    std::lock_guard<std::mutex> lock(dispatch.mutex);
    JuiHandleWait *previous = nullptr;
    auto **link = &dispatch.readyWaits;
    while (*link && *link != wait) {
        previous = *link;
        link = &previous->next;
    }
    if (*link) {
        *link = wait->next;
        if (dispatch.readyTail == wait) dispatch.readyTail = previous;
    }
    wait->next = nullptr;
    wait->armed = false;
}

void jui_handle_wait_destroy(JuiHandleWait *wait) {
    if (!wait || wait->dispatch->thread != GetCurrentThreadId()) return;
    jui_handle_wait_cancel(wait);
    CloseThreadpoolWait(wait->wait);
    jui_dispatch_release(wait->dispatch);
    delete wait;
}

namespace jui {
Dispatch uiDispatch() {
    struct Owner {
        Dispatch queue;
        ~Owner() { jui_dispatch_close(queue.get()); }
    };
    thread_local Owner owner;
    if (!owner.queue) {
        JuiDispatch *queue = nullptr;
        if (jui_win32_dispatch_create(&queue) != JGE_OK) return {};
        try { owner.queue = Dispatch(queue, jui_dispatch_release); }
        catch (...) { jui_dispatch_close(queue); throw; }
    }
    return owner.queue;
}

namespace {
bool postTask(JuiDispatch *queue, Task task, const std::atomic_bool *cancelled) noexcept {
    if (!queue || !task) return false;
    const auto state = new (std::nothrow) Task(std::move(task));
    if (!state) return false;
    // Only the worker-facing call retries admission. The owner must be able
    // to pump its message queue to free a slot.
    while (!cancelled || !cancelled->load(std::memory_order_relaxed)) {
        const auto status = jui_dispatch_post(queue,
            [](void *context) { (*static_cast<Task *>(context))(); }, state,
            [](void *context) { delete static_cast<Task *>(context); });
        if (status == JGE_OK) return true;
        if (status != JGE_LIMIT || !cancelled) break;
        Sleep(5);
    }
    delete state;
    return false;
}
}

bool post(const Dispatch &queue, Task task) noexcept {
    return postTask(queue.get(), std::move(task), nullptr);
}

void deliver(JuiDispatch *queue, const std::atomic_bool &cancelled, Task task) noexcept {
    postTask(queue, std::move(task), &cancelled);
}
}
