#include <jui.h>
#include <windows.h>
#include <algorithm>
#include <chrono>

namespace jui::filesystem {

bool FileLock::tryLock(uint32_t timeoutMilliseconds) {
    if (handle_) return true;
    if (path_.empty() || path_.find('\0') != path_.npos) {
        error_ = {ERROR_INVALID_PARAMETER, std::system_category()};
        return false;
    }
    const auto path = systemPath(path_);
    const auto file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error_ = {int(GetLastError()), std::system_category()};
        return false;
    }
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMilliseconds);
    OVERLAPPED range{};
    for (;;) {
        if (LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &range)) {
            handle_ = file;
            error_.clear();
            return true;
        }
        const auto error = GetLastError();
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (error != ERROR_LOCK_VIOLATION || left <= 0) {
            CloseHandle(file);
            error_ = {int(error), std::system_category()};
            return false;
        }
        // A bounded retry keeps the caller in control of the wait.
        Sleep(DWORD(std::min<int64_t>(left, 10)));
    }
}

void FileLock::unlock() noexcept {
    if (const auto file = std::exchange(handle_, nullptr)) {
        OVERLAPPED range{};
        UnlockFileEx(file, 0, 1, 0, &range);
        CloseHandle(file);
    }
}

} // namespace jui::filesystem
