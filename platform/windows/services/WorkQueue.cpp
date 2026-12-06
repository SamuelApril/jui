#include <jui.h>
#include <windows.h>
#include <deque>
#include <mutex>

namespace jui {
struct WorkQueue::State {
    std::mutex mutex;
    std::deque<Task> ordinary, priority;
    PTP_POOL pool = nullptr;
    PTP_WORK work = nullptr;
    TP_CALLBACK_ENVIRON environment{};
    std::size_t outstanding = 0;
    bool background = false;

    explicit State(WorkPriority priority) : background(priority == WorkPriority::background) {
        pool = CreateThreadpool(nullptr);
        if (!pool) return;
        SetThreadpoolThreadMaximum(pool, 1);
        InitializeThreadpoolEnvironment(&environment);
        SetThreadpoolCallbackPool(&environment, pool);
        work = CreateThreadpoolWork(run, this, &environment);
    }
    ~State() {
        wait();
        if (work) CloseThreadpoolWork(work);
        if (pool) {
            DestroyThreadpoolEnvironment(&environment);
            CloseThreadpool(pool);
        }
    }
    void wait() noexcept {
        if (work) WaitForThreadpoolWorkCallbacks(work, FALSE);
    }
    static void CALLBACK run(PTP_CALLBACK_INSTANCE, void *state, PTP_WORK) noexcept {
        auto &self = *static_cast<State *>(state);
        {
            Task task;
            {
                std::lock_guard<std::mutex> lock(self.mutex);
                // clear() can leave callbacks whose jobs were dropped. Each
                // callback takes the oldest remaining job, so FIFO order holds.
                if (self.priority.empty() && self.ordinary.empty()) return;
                auto &next = self.priority.empty() ? self.ordinary : self.priority;
                task = std::move(next.front());
                next.pop_front();
            }
            // Background mode also lowers I/O and memory priority. The lane's
            // private pool thread leaves the mode before it returns.
            const bool lowered = self.background &&
                SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
            try { task(); } catch (...) {}
            if (lowered) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
        }
        std::lock_guard<std::mutex> lock(self.mutex);
        --self.outstanding;
    }
};

WorkQueue::WorkQueue(std::size_t capacity, WorkPriority priority) noexcept
    : capacity_(capacity), priority_(priority) {}
WorkQueue::~WorkQueue() = default;

bool WorkQueue::submit(Task task, bool preferred) noexcept {
    // The producer controls admission. The mutex also orders the worker's
    // selection so priority only affects work that has yet to start.
    if (!task || !capacity_) return false;
    try {
        if (!state_) state_ = std::make_unique<State>(priority_);
        if (!state_->work) return false;
        std::lock_guard<std::mutex> lock(state_->mutex);
        if (state_->outstanding == capacity_) return false;
        (preferred ? state_->priority : state_->ordinary).push_back(std::move(task));
        ++state_->outstanding;
        SubmitThreadpoolWork(state_->work);
        return true;
    } catch (...) { return false; }
}

void WorkQueue::wait() noexcept {
    if (state_) state_->wait();
}

void WorkQueue::clear() noexcept {
    if (!state_) return;
    std::deque<Task> ordinary, priority;
    {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->outstanding -= state_->ordinary.size() + state_->priority.size();
        ordinary.swap(state_->ordinary);
        priority.swap(state_->priority);
    }
    // Captured state is released outside the lock.
}

std::size_t WorkQueue::outstanding() const noexcept {
    if (!state_) return 0;
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->outstanding;
}
}
