#include "ProcessLaunch.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>

namespace jui {
namespace {
using process::Handle;
using process::Pipe;
constexpr DWORD chunkSize = 8192;

bool disconnected(DWORD error) {
    return error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA || error == ERROR_PIPE_NOT_CONNECTED ||
           error == ERROR_HANDLE_EOF;
}

struct Capture {
    std::array<char, chunkSize> buffer;
    Pipe pipe; // Cancel pending I/O before destroying its buffer.
    std::string &bytes;
    size_t limit;
    bool &truncated;
    bool tail;

    DWORD arm() {
        const auto error = pipe.begin(true, buffer.data(), chunkSize);
        if (!disconnected(error)) return error;
        pipe.parent.reset();
        return ERROR_SUCCESS;
    }
    DWORD collect() {
        DWORD count = 0;
        const auto error = pipe.take(count);
        if (disconnected(error)) {
            pipe.parent.reset();
            return ERROR_SUCCESS;
        }
        if (error) return error;
        const auto available = limit - bytes.size();
        truncated |= count > available;
        if (tail && count > available) {
            if (count >= limit) bytes.assign(buffer.data() + count - limit, limit);
            else {
                bytes.erase(0, count - available);
                bytes.append(buffer.data(), count);
            }
        } else bytes.append(buffer.data(), std::min(size_t(count), available));
        return arm();
    }
};

struct ErrorPreview {
    std::mutex mutex;
    std::string bytes;
    void update(const std::string &visible, bool replace) {
        const std::lock_guard<std::mutex> lock(mutex);
        if (replace) bytes = visible;
        else if (visible.size() > bytes.size()) bytes.append(visible, bytes.size(), std::string::npos);
    }
};

struct Child {
    Handle job, process;
    ~Child() {
        job.reset();
        // Closing the job requests termination. Allow the primary command
        // to release its files before reporting cancellation to the caller.
        if (process) WaitForSingleObject(process.get(), 1000);
    }
};

ProcessResult execute(ProcessOptions options, HANDLE interrupt, ErrorPreview *preview) {
    ProcessResult result;
    const auto fail = [&](ProcessStatus status, DWORD error = ERROR_SUCCESS) {
        result.status = status;
        result.system_error = error;
        return std::move(result);
    };
    const auto start = GetTickCount64();
    if (interrupt && WaitForSingleObject(interrupt, 0) == WAIT_OBJECT_0)
        return fail(ProcessStatus::cancelled);

    Capture output{{}, {}, result.output, options.output_limit, result.output_truncated, options.capture_tail};
    Capture error{{}, {}, result.error, options.error_limit, result.error_truncated, options.capture_tail};
    Pipe input;
    if (const auto code = output.pipe.open(true)) return fail(ProcessStatus::launch_failed, code);
    if (const auto code = error.pipe.open(true)) return fail(ProcessStatus::launch_failed, code);
    if (options.input.empty()) {
        SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
        const auto nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     &inheritable, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (nul == INVALID_HANDLE_VALUE) return fail(ProcessStatus::launch_failed, GetLastError());
        input.child.reset(nul);
    } else if (const auto code = input.open(false)) {
        return fail(ProcessStatus::launch_failed, code);
    }

    Child launched;
    auto &job = launched.job;
    auto &child = launched.process;
    if (const auto code = process::launch(options, input.child.get(), output.pipe.child.get(),
                                          error.pipe.child.get(), job, child))
        return fail(code == ERROR_INVALID_PARAMETER ? ProcessStatus::invalid_argument : ProcessStatus::launch_failed, code);
    input.child.reset();
    output.pipe.child.reset();
    error.pipe.child.reset();
    if (const auto code = output.arm()) return fail(ProcessStatus::io_failed, code);
    if (const auto code = error.arm()) return fail(ProcessStatus::io_failed, code);

    size_t written = 0;
    const auto send = [&]() -> DWORD {
        if (written == options.input.size()) { input.parent.reset(); return ERROR_SUCCESS; }
        const auto count = DWORD(std::min(size_t(chunkSize), options.input.size() - written));
        const auto code = input.begin(false, options.input.data() + written, count);
        if (!disconnected(code)) return code;
        input.parent.reset(); // A child is allowed to close stdin early.
        return ERROR_SUCCESS;
    };
    if (const auto code = send()) return fail(ProcessStatus::io_failed, code);

    const auto ready = [](const Pipe &pipe) {
        return pipe.pending && WaitForSingleObject(pipe.ready.get(), 0) == WAIT_OBJECT_0;
    };
    while (child || output.pipe.pending || error.pipe.pending || input.pending) {
        const auto elapsed = GetTickCount64() - start;
        if (options.timeout_ms && elapsed >= options.timeout_ms) return fail(ProcessStatus::timed_out);
        const auto timeout = options.timeout_ms ? DWORD(options.timeout_ms - elapsed) : INFINITE;
        HANDLE events[5]{};
        DWORD count = 0;
        if (interrupt) events[count++] = interrupt;
        if (child) events[count++] = child.get();
        for (const auto *pipe : {&output.pipe, &error.pipe, &input})
            if (pipe->pending) events[count++] = pipe->ready.get();
        const auto signaled = WaitForMultipleObjects(count, events, FALSE, timeout);
        if (signaled == WAIT_FAILED) return fail(ProcessStatus::io_failed, GetLastError());
        if (signaled == WAIT_TIMEOUT) return fail(ProcessStatus::timed_out);
        if (interrupt && WaitForSingleObject(interrupt, 0) == WAIT_OBJECT_0)
            return fail(ProcessStatus::cancelled);
        if (child && WaitForSingleObject(child.get(), 0) == WAIT_OBJECT_0) {
            DWORD code = 0;
            if (!GetExitCodeProcess(child.get(), &code)) return fail(ProcessStatus::io_failed, GetLastError());
            result.exit_code = code;
            child.reset();
            // Descendants can retain pipe ends after their parent exits.
            // Close the job before waiting for the remaining buffered bytes.
            job.reset();
        }
        if (ready(output.pipe)) {
            if (const auto code = output.collect()) return fail(ProcessStatus::io_failed, code);
            if (result.output_truncated && options.terminate_on_limit) return fail(ProcessStatus::output_limit);
        }
        if (ready(error.pipe)) {
            if (const auto code = error.collect()) return fail(ProcessStatus::io_failed, code);
            if (preview) preview->update(result.error, options.capture_tail && result.error_truncated);
        }
        if (ready(input)) {
            DWORD bytes = 0;
            const auto code = input.take(bytes);
            if (disconnected(code)) input.parent.reset();
            else {
                if (code || !bytes) return fail(ProcessStatus::io_failed, code ? code : ERROR_WRITE_FAULT);
                written += bytes;
                if (const auto next = send()) return fail(ProcessStatus::io_failed, next);
            }
        }
    }
    return fail(ProcessStatus::exited);
}

ProcessResult runProcess(ProcessOptions options, HANDLE interrupt = nullptr, ErrorPreview *preview = nullptr) noexcept {
    try { return execute(std::move(options), interrupt, preview); }
    catch (...) {
        ProcessResult result;
        result.system_error = ERROR_NOT_ENOUGH_MEMORY;
        return result;
    }
}
}

struct Process::State {
    Handle interrupt{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle finished{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::unique_ptr<JuiDispatch, decltype(&jui_dispatch_release)> dispatch;
    Completion completion;
    ErrorPreview preview;
    std::atomic_bool alive{true};

    State(JuiDispatch *owner, Completion callback)
        : dispatch(jui_dispatch_retain(owner), jui_dispatch_release), completion(std::move(callback)) {}

    struct Work {
        std::shared_ptr<State> state;
        ProcessOptions options;
        ProcessResult result;
    };
    static void CALLBACK run(PTP_CALLBACK_INSTANCE instance, void *context) noexcept {
        CallbackMayRunLong(instance);
        auto work = std::unique_ptr<Work>(static_cast<Work *>(context));
        const auto state = work->state;
        auto *preview = work->options.observe_error ? &state->preview : nullptr;
        work->result = runProcess(std::move(work->options), state->interrupt.get(), preview);
        SetEvent(state->finished.get());
        while (state->alive.load(std::memory_order_acquire)) {
            const auto queued = jui_dispatch_post(state->dispatch.get(), [](void *data) {
                auto &finished = *static_cast<Work *>(data);
                if (finished.state->alive.load(std::memory_order_acquire)) {
                    auto callback = std::move(finished.state->completion);
                    if (callback) callback(std::move(finished.result));
                }
            }, work.get(), [](void *data) { delete static_cast<Work *>(data); });
            if (queued == JGE_OK) { work.release(); return; }
            if (queued != JGE_LIMIT) return;
            // The dispatch queue is bounded; retry while its owner is alive.
            Sleep(5);
        }
    }
};

ProcessResult Process::run(ProcessOptions options) { return runProcess(std::move(options)); }

Process::Process(std::shared_ptr<State> state) : state_(std::move(state)) {}
Process::~Process() {
    state_->alive.store(false, std::memory_order_release);
    cancel();
}
std::unique_ptr<Process> Process::start(ProcessOptions options, JuiDispatch *owner, Completion callback) {
    if (!callback || !jui_win32_dispatch_window(owner)) return {};
    auto state = std::make_shared<State>(owner, std::move(callback));
    if (!state->interrupt || !state->finished) return {};
    auto handle = std::unique_ptr<Process>(new Process(state));
    auto work = std::make_unique<State::Work>();
    work->state = std::move(state);
    work->options = std::move(options);
    if (!TrySubmitThreadpoolCallback(State::run, work.get(), nullptr)) return {};
    work.release();
    return handle;
}
void Process::cancel() { SetEvent(state_->interrupt.get()); }
bool Process::waitForExit(uint32_t timeout_ms) const {
    return WaitForSingleObject(state_->finished.get(), timeout_ms) == WAIT_OBJECT_0;
}
std::string Process::errorOutput() const {
    const std::lock_guard<std::mutex> lock(state_->preview.mutex);
    return state_->preview.bytes;
}
}
