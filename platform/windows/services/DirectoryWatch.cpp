#include <jui.h>
#include <windows.h>
#include <array>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {
std::wstring wide(const char *text) {
    const auto size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
    if (size < 2) return {};
    std::wstring path(size_t(size), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, path.data(), size) != size) return {};
    path.resize(size_t(size - 1));
    return path;
}
std::string utf8(const std::wstring &path) {
    const auto size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.data(), int(path.size()),
        nullptr, 0, nullptr, nullptr);
    if (!size) return {};
    std::string result(size_t(size), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.data(), int(path.size()),
        result.data(), size, nullptr, nullptr) != size) return {};
    return result;
}
}

// Only the wait callback reads the IO buffer. It coalesces filenames and
// hands them to the UI before the next round of document checks.
struct JuiDirectoryWatch final {
    JuiDirectoryWatch(const std::wstring &path, const JuiDirectoryWatchDesc &desc)
        : updates_(std::make_shared<Updates>(desc.changed, desc.state)),
          owner_(jui_dispatch_retain(desc.dispatch)), recursive_(desc.recursive) {
        folder_ = CreateFileW(path.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (folder_ == INVALID_HANDLE_VALUE) return;
        pending_.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (pending_.hEvent) wait_ = CreateThreadpoolWait(notice, this, nullptr);
        if (wait_) arm();
    }
    ~JuiDirectoryWatch() {
        {
            const std::lock_guard<std::mutex> lock(ioMutex_);
            stopping_ = true;
            if (wait_) SetThreadpoolWait(wait_, nullptr, nullptr);
        }
        if (wait_) {
            WaitForThreadpoolWaitCallbacks(wait_, TRUE);
            CloseThreadpoolWait(wait_);
        }
        if (folder_ != INVALID_HANDLE_VALUE) {
            if (armed_) {
                CancelIoEx(folder_, &pending_);
                DWORD discarded;
                GetOverlappedResult(folder_, &pending_, &discarded, TRUE);
            }
            CloseHandle(folder_);
        }
        if (pending_.hEvent) CloseHandle(pending_.hEvent);
        jui_dispatch_release(owner_);
    }
    bool owningThread() const { return thread_ == GetCurrentThreadId(); }
    bool watching() {
        const std::lock_guard<std::mutex> lock(ioMutex_);
        return armed_;
    }
private:
    struct Updates {
        Updates(JuiDirectoryChanged callback, void *p) : change(callback), state(p) {}
        std::mutex mutex;
        JuiDirectoryChanged change;
        void *state;
        std::set<std::wstring> files;
        bool posted = false, all = false;
    };

    std::shared_ptr<Updates> updates_;
    JuiDispatch *owner_;
    const bool recursive_;
    const DWORD thread_ = GetCurrentThreadId();
    std::mutex ioMutex_;
    HANDLE folder_ = INVALID_HANDLE_VALUE;
    PTP_WAIT wait_ = nullptr;
    OVERLAPPED pending_{};
    alignas(DWORD) std::array<char, 8192> buffer_;
    bool stopping_ = false, armed_ = false;

    void arm() {
        ResetEvent(pending_.hEvent);
        armed_ = ReadDirectoryChangesW(folder_, buffer_.data(), DWORD(buffer_.size()), recursive_,
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE |
            FILE_NOTIFY_CHANGE_CREATION | FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_DIR_NAME, nullptr, &pending_, nullptr) != FALSE;
        if (armed_) SetThreadpoolWait(wait_, pending_.hEvent, nullptr);
    }
    static void CALLBACK notice(PTP_CALLBACK_INSTANCE, void *state, PTP_WAIT, TP_WAIT_RESULT) noexcept {
        try { static_cast<JuiDirectoryWatch *>(state)->receive(); } catch (...) {}
    }
    void receive() {
        bool post = false;
        {
            const std::lock_guard<std::mutex> read(ioMutex_);
            if (stopping_ || !armed_) return;
            DWORD bytes = 0;
            const auto ready = GetOverlappedResult(folder_, &pending_, &bytes, FALSE) != FALSE;
            armed_ = false;
            auto &updates = *updates_;
            const std::lock_guard<std::mutex> lock(updates.mutex);
            try {
                updates.all |= !ready || !bytes || bytes > buffer_.size();
                constexpr size_t header = offsetof(FILE_NOTIFY_INFORMATION, FileName);
                for (size_t offset = 0; !updates.all && offset < bytes;) {
                    const auto *entry = reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(buffer_.data() + offset);
                    if (bytes - offset < header || entry->FileNameLength % sizeof(wchar_t) ||
                        entry->FileNameLength > bytes - offset - header) {
                        updates.all = true;
                        break;
                    }
                    updates.files.emplace(entry->FileName, entry->FileNameLength / sizeof(wchar_t));
                    if (updates.files.size() > 64) updates.all = true;
                    const auto next = entry->NextEntryOffset;
                    if (!next) break;
                    if (next < header || next % alignof(DWORD) || next >= bytes - offset) {
                        updates.all = true;
                        break;
                    }
                    offset += next;
                }
            } catch (...) { updates.all = true; }
            if (updates.all) updates.files.clear();
            if (!updates.posted && (updates.all || !updates.files.empty())) {
                updates.posted = true;
                post = true;
            }
            arm();
        }
        if (post && !queueNotice()) {
            const std::lock_guard<std::mutex> lock(updates_->mutex);
            updates_->posted = false;
        }
    }
    bool queueNotice() {
        using Weak = std::weak_ptr<Updates>;
        auto *ticket = new (std::nothrow) Weak(updates_);
        if (!ticket) return false;
        const auto queued = jui_dispatch_post(owner_, [](void *state) {
            if (auto updates = static_cast<Weak *>(state)->lock()) deliver(*updates);
        }, ticket, [](void *state) { delete static_cast<Weak *>(state); });
        if (queued == JGE_OK) return true;
        delete ticket;
        return false;
    }
    static void deliver(Updates &updates) {
        std::set<std::wstring> files;
        bool all;
        {
            const std::lock_guard<std::mutex> lock(updates.mutex);
            files.swap(updates.files);
            all = std::exchange(updates.all, false);
            updates.posted = false;
        }
        std::vector<std::string> paths;
        std::vector<JuiDirectoryChange> changes;
        if (!all) {
            paths.reserve(files.size());
            changes.reserve(files.size());
            for (const auto &file : files) {
                paths.push_back(utf8(file));
                if (paths.back().empty()) { all = true; break; }
                changes.push_back({paths.back().data(), paths.back().size()});
            }
        }
        updates.change(updates.state, all ? nullptr : changes.data(), all ? 0 : changes.size(), all);
    }
};

JgeStatus jui_directory_watch(const JuiDirectoryWatchDesc *desc, JuiDirectoryWatch **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION ||
        !desc->path || !desc->changed || !jui_win32_dispatch_window(desc->dispatch)) return JGE_INVALID_ARGUMENT;
    try {
        const auto path = wide(desc->path);
        if (path.empty()) return JGE_INVALID_ARGUMENT;
        auto watcher = std::make_unique<JuiDirectoryWatch>(path, *desc);
        if (!watcher->watching()) return JGE_PLATFORM_ERROR;
        *out = watcher.release();
        return JGE_OK;
    } catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
    catch (...) { return JGE_PLATFORM_ERROR; }
}
bool jui_directory_watch_active(JuiDirectoryWatch *watcher) {
    return watcher && watcher->owningThread() && watcher->watching();
}
void jui_directory_watch_destroy(JuiDirectoryWatch *watcher) {
    if (watcher && watcher->owningThread()) delete watcher;
}
