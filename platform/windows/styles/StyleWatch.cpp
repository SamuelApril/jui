#include "StyleWatch.h"
#include <process.h>
#include <cstdio>

namespace jui {
namespace {
struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    ~Handle() { if (value != INVALID_HANDLE_VALUE && value) CloseHandle(value); }
};
JuiStyleDiagnostic error(const char *message, DWORD code = 0) noexcept {
    JuiStyleDiagnostic result{};
    std::snprintf(result.message, sizeof(result.message), "%s (Win32 %lu)", message, code);
    return result;
}
bool readFile(const std::wstring &path, HANDLE stop, std::string &source, JuiStyleDiagnostic &failure) {
    Handle file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE) { failure = error("Cannot open JSS file", GetLastError()); return false; }
    LARGE_INTEGER length{};
    if (GetFileType(file.value) != FILE_TYPE_DISK || !GetFileSizeEx(file.value, &length) ||
        length.QuadPart < 0 || length.QuadPart > LONGLONG(maxStyleBytes)) {
        failure = error("JSS requires a regular file of at most 64 KiB"); return false;
    }
    source.resize(size_t(length.QuadPart));
    Handle event{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    if (!event.value) { failure = error("Cannot create JSS read event", GetLastError()); return false; }
    OVERLAPPED request{};
    request.hEvent = event.value;
    DWORD bytes = 0;
    const bool started = ReadFile(file.value, source.data(), DWORD(source.size()), &bytes, &request) != FALSE;
    if (!started && GetLastError() == ERROR_IO_PENDING) {
        const HANDLE waits[] = {stop, event.value};
        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
            CancelIoEx(file.value, &request);
            GetOverlappedResult(file.value, &request, &bytes, TRUE);
            failure = error("JSS read cancelled"); return false;
        }
    } else if (!started) { failure = error("Cannot read JSS file", GetLastError()); return false; }
    if (!GetOverlappedResult(file.value, &request, &bytes, FALSE) || bytes != source.size()) {
        failure = error("JSS file changed while reading", GetLastError()); return false;
    }
    LARGE_INTEGER after{};
    if (!GetFileSizeEx(file.value, &after) || after.QuadPart != length.QuadPart) {
        failure = error("JSS file size changed while reading"); return false;
    }
    return true;
}
}

StyleWatch::~StyleWatch() {
    if (stop) SetEvent(stop);
    if (thread) { WaitForSingleObject(thread, INFINITE); CloseHandle(thread); }
    if (stop) CloseHandle(stop);
    jui_stylesheet_release(pending);
}
bool StyleWatch::open(HWND target, const std::string &file) noexcept {
    try {
        const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, file.c_str(), -1, nullptr, 0);
        if (!count) return false;
        std::wstring wide(size_t(count), L'\0');
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, file.c_str(), -1, wide.data(), count)) return false;
        const auto full = GetFullPathNameW(wide.c_str(), 0, nullptr, nullptr);
        if (!full || full > 32768) return false;
        path.resize(full);
        const auto length = GetFullPathNameW(wide.c_str(), full, path.data(), nullptr);
        if (!length || length >= full) return false;
        path.resize(length);
        directory = path.substr(0, path.find_last_of(L"\\/"));
        // Keep the separator for a drive root (C:\ rather than drive-relative C:).
        if (directory.size() == 2 && directory[1] == L':') directory += L'\\';
        window = target;
        stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stop) return false;
        thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 128 * 1024, entry, this,
            STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
        return thread != nullptr;
    } catch (...) { return false; }
}
unsigned __stdcall StyleWatch::entry(void *self) noexcept { static_cast<StyleWatch *>(self)->run(); return 0; }
void StyleWatch::publish(JuiStylesheet *sheet, const JuiStyleDiagnostic &error) noexcept {
    std::lock_guard<std::mutex> lock(mutex);
    jui_stylesheet_release(pending);
    pending = sheet;
    diagnostic = error;
    if (!ready) {
        ready = true;
        PostMessageW(window, styleReadyMessage, 0, 0);
    }
}
bool StyleWatch::take(JuiStylesheet *&sheet, JuiStyleDiagnostic &error) noexcept {
    std::lock_guard<std::mutex> lock(mutex);
    if (!ready) return false;
    sheet = pending;
    pending = nullptr;
    error = diagnostic;
    ready = false;
    return true;
}
void StyleWatch::run() noexcept {
    const auto changes = FindFirstChangeNotificationW(directory.c_str(), FALSE,
        FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE);
    if (changes == INVALID_HANDLE_VALUE) {
        publish(nullptr, error("Cannot watch JSS directory", GetLastError())); return;
    }
    try {
        std::string previous;
        bool hadSource = false, failed = false;
        for (;;) {
            if (WaitForSingleObject(stop, 0) == WAIT_OBJECT_0) break;
            std::string source;
            JuiStyleDiagnostic failure{};
            bool read = false;
            // A save may briefly remove/lock the target. Retry only on this
            // worker; malformed source waits for another filesystem change.
            for (unsigned attempt = 0; attempt < 3 && !(read = readFile(path, stop, source, failure)); ++attempt)
                if (WaitForSingleObject(stop, 50) == WAIT_OBJECT_0) break;
            if (!read) { publish(nullptr, failure); failed = true; }
            else if (!hadSource || failed || source != previous) {
                JuiStylesheet *sheet = nullptr;
                failed = jui_stylesheet_parse(source.data(), source.size(), &sheet, &failure) != JUI_OK;
                publish(sheet, failure);
                previous.swap(source);
                hadSource = true;
            }
            const HANDLE waits[] = {stop, changes};
            if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) break;
            if (!FindNextChangeNotification(changes)) {
                publish(nullptr, error("JSS directory watch ended", GetLastError())); break;
            }
            if (WaitForSingleObject(stop, 75) == WAIT_OBJECT_0) break;
        }
    } catch (...) { publish(nullptr, error("JSS watcher allocation failed")); }
    FindCloseChangeNotification(changes);
}
}
