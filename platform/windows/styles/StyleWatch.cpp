#include "StyleWatch.h"
#include <process.h>
#include <algorithm>
#include <cstdio>
#include <map>

namespace jui {
namespace {
std::wstring widen(std::string_view text) {
    if (text.empty()) return {};
    const auto count = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    std::wstring wide(size_t(count), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), wide.data(), count);
    for (auto &c : wide) if (c == L'/') c = L'\\';
    return wide;
}
bool isFile(const std::wstring &path) {
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}
std::wstring fullPath(const std::wstring &path) {
    const auto size = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!size) return path;
    std::wstring full(size, L'\0');
    const auto length = GetFullPathNameW(path.c_str(), size, full.data(), nullptr);
    full.resize(length);
    return full;
}
std::wstring folderOf(const std::wstring &path) {
    const auto slash = path.find_last_of(L"\\/");
    auto folder = slash == std::wstring::npos ? std::wstring(L".") : path.substr(0, slash);
    if (folder.size() == 2 && folder[1] == L':') folder += L'\\';
    return folder;
}
bool absolute(const std::wstring &path) {
    return (path.size() > 1 && path[1] == L':') || (!path.empty() && path[0] == L'\\');
}
std::wstring programFolder() {
    wchar_t module[32768];
    const auto length = GetModuleFileNameW(nullptr, module, 32768);
    return length && length < 32768 ? folderOf(std::wstring(module, length)) : std::wstring{};
}
// App paths: next to the program, then each parent folder (so a program in
// build/Debug finds the project's styles), then the current folder.
std::wstring locate(const std::wstring &path, const std::wstring &relativeTo) {
    if (absolute(path)) return isFile(path) ? fullPath(path) : std::wstring{};
    if (!relativeTo.empty()) {
        const auto candidate = fullPath(relativeTo + L'\\' + path);
        if (isFile(candidate)) return candidate;
    }
    if (auto folder = programFolder(); !folder.empty()) {
        for (int level = 0; level < 8 && !folder.empty(); ++level) {
            const auto candidate = fullPath(folder + L'\\' + path);
            if (isFile(candidate)) return candidate;
            const auto parent = folderOf(folder);
            if (parent == folder || parent.size() >= folder.size()) break;
            folder = parent;
        }
    }
    const auto here = fullPath(path);
    return isFile(here) ? here : std::wstring{};
}
struct Cached { FILETIME written{}; uint64_t size = 0; std::string text; bool valid = false; };
thread_local std::map<std::wstring, Cached> fileCache;
bool readFile(const std::wstring &path, std::string &text) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return false;
    const auto size = (uint64_t(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    auto &entry = fileCache[path];
    if (entry.valid && entry.size == size && CompareFileTime(&entry.written, &data.ftLastWriteTime) == 0) {
        text = entry.text;
        return true;
    }
    if (size > maxStyleBytes) return false;
    // An editor may hold the file for a moment while saving: retry briefly.
    for (int attempt = 0; attempt < 4; ++attempt) {
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            std::string bytes(size_t(size), '\0');
            DWORD read = 0;
            const bool ok = !size || (ReadFile(file, bytes.data(), DWORD(size), &read, nullptr) && read == size);
            CloseHandle(file);
            if (ok) {
                if (bytes.size() >= 3 && bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) bytes.erase(0, 3);
                entry = {data.ftLastWriteTime, size, bytes, true};
                text = std::move(bytes);
                return true;
            }
        }
        Sleep(15);
    }
    return false;
}

struct Composer {
    ComposedStyles &out;
    std::vector<std::wstring> stack;
    int depth = 0;
    void append(std::string_view text, uint32_t name, uint32_t line) {
        auto &source = out.source;
        if (source.empty()) out.lines.push_back({name, line});
        else if (source.back() != '\n') { source += '\n'; out.lines.push_back({name, line}); }
        else out.lines.back() = {name, line};
        for (const char c : text) {
            source += c;
            if (c == '\n') out.lines.push_back({name, ++line});
        }
    }
    bool fail(uint32_t name, uint32_t line, const std::string &message) {
        if (out.error.empty())
            out.error = out.names[name] + (line ? ":" + std::to_string(line) : std::string()) + ": " + message;
        return false;
    }
    uint32_t addName(const std::string &name, const std::wstring &file) {
        out.names.push_back(name);
        if (!file.empty() && std::find(out.files.begin(), out.files.end(), file) == out.files.end())
            out.files.push_back(file);
        return uint32_t(out.names.size() - 1);
    }
    // Copy one source, replacing each @import "file"; with that file's text.
    bool include(std::string_view text, uint32_t name, const std::wstring &folder) {
        size_t start = 0, i = 0;
        uint32_t line = 1, startLine = 1;
        bool statement = true; // At the start of a rule or statement.
        while (i < text.size()) {
            const char c = text[i];
            if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
                const auto end = text.find("*/", i + 2);
                const auto stop = end == std::string_view::npos ? text.size() : end + 2;
                line += uint32_t(std::count(text.begin() + i, text.begin() + stop, '\n'));
                i = stop;
                continue;
            }
            if (c == '"' || c == '\'') {
                const auto end = text.find(c, i + 1);
                i = end == std::string_view::npos ? text.size() : end + 1;
                statement = false;
                continue;
            }
            if (c == '\n') { ++line; ++i; continue; }
            if (c == '@' && statement && text.substr(i, 7) == "@import") {
                const auto importLine = line;
                size_t j = i + 7;
                while (j < text.size() && (text[j] == ' ' || text[j] == '\t')) ++j;
                bool url = false;
                if (text.substr(j, 4) == "url(") { url = true; j += 4; }
                if (j >= text.size() || (text[j] != '"' && text[j] != '\''))
                    return fail(name, importLine, "write @import \"file.jss\";");
                const auto quote = text[j];
                const auto close = text.find(quote, j + 1);
                if (close == std::string_view::npos) return fail(name, importLine, "unfinished @import path");
                const std::string path(text.substr(j + 1, close - j - 1));
                j = close + 1;
                if (url) { if (j < text.size() && text[j] == ')') ++j; else return fail(name, importLine, "missing ) after url(\"...\""); }
                while (j < text.size() && (text[j] == ' ' || text[j] == '\t')) ++j;
                if (j < text.size() && text[j] == ';') ++j;
                append(text.substr(start, i - start), name, startLine);
                if (!file(path, folder, name, importLine)) return false;
                i = start = j;
                startLine = line;
                continue;
            }
            if (c == '{' || c == '}' || c == ';') statement = true;
            else if (c != ' ' && c != '\t' && c != '\r') statement = false;
            ++i;
        }
        append(text.substr(start), name, startLine);
        return true;
    }
    bool file(const std::string &path, const std::wstring &folder, uint32_t from, uint32_t fromLine) {
        const auto found = locate(widen(path), folder);
        if (found.empty())
        {
            // A missing file is reported and watched where it would appear,
            // so creating it later loads it.
            const auto wide = widen(path);
            for (const auto &place : {absolute(wide) ? fullPath(wide) : std::wstring{},
                                      !absolute(wide) && !folder.empty() ? fullPath(folder + L'\\' + wide) : std::wstring{},
                                      !absolute(wide) && folder.empty() ? fullPath(wide) : std::wstring{},
                                      !absolute(wide) && folder.empty() && !programFolder().empty()
                                          ? fullPath(programFolder() + L'\\' + wide) : std::wstring{}})
                if (!place.empty() && std::find(out.files.begin(), out.files.end(), place) == out.files.end())
                    out.files.push_back(place);
            if (from == UINT32_MAX) {
                out.names.push_back(path);
                fail(uint32_t(out.names.size() - 1), 0,
                     "file not found (looked next to the program, in its parent folders and in the current folder)");
            } else {
                fail(from, fromLine, "cannot find \"" + path + "\"");
            }
            return true;
        }
        if (std::find(stack.begin(), stack.end(), found) != stack.end())
            return fail(from, fromLine, "\"" + path + "\" imports itself");
        // A file imported twice (for example by two pages) is included once.
        if (std::find(out.files.begin(), out.files.end(), found) != out.files.end()) return true;
        if (depth > 16) return fail(from, fromLine, "imports are nested too deeply");
        std::string text;
        const auto name = addName(path, found);
        if (!readFile(found, text)) return fail(name, 0, "cannot read the file (a stylesheet holds at most 256 KiB)");
        stack.push_back(found);
        ++depth;
        const bool ok = include(text, name, folderOf(found));
        --depth;
        stack.pop_back();
        return ok;
    }
};
}

bool composeStyles(const std::string &key, ComposedStyles &out) noexcept {
    try {
        out = {};
        Composer composer{out};
        for (size_t at = 0; at < key.size();) {
            const auto end = key.find('\0', at);
            const auto entry = std::string_view(key).substr(at, (end == std::string::npos ? key.size() : end) - at);
            at = end == std::string::npos ? key.size() : end + 1;
            if (entry.empty()) continue;
            const auto body = entry.substr(1);
            if (entry[0] == 'f') {
                if (!composer.file(std::string(body), {}, UINT32_MAX, 0)) return false;
            } else {
                const auto name = composer.addName("jui_style", {});
                if (!composer.include(body, name, {})) return false;
            }
        }
        if (out.source.size() > maxStyleBytes) {
            out.error = "stylesheets: more than 256 KiB of styles in one window";
            return false;
        }
        return true;
    } catch (...) {
        out.error = "stylesheets: out of memory";
        return false;
    }
}

std::string describeStyleError(const ComposedStyles &styles, const JuiStyleDiagnostic &error) {
    std::string where = "stylesheet";
    if (error.line && error.line <= styles.lines.size()) {
        const auto [name, line] = styles.lines[error.line - 1];
        where = styles.names[name] + ":" + std::to_string(line);
        if (error.column) where += ":" + std::to_string(error.column);
    }
    return where + ": " + error.message;
}

StyleWatch::~StyleWatch() {
    if (stop) SetEvent(stop);
    if (thread) { WaitForSingleObject(thread, INFINITE); CloseHandle(thread); }
    if (stop) CloseHandle(stop);
}
bool StyleWatch::open(HWND target, const std::vector<std::wstring> &files) noexcept {
    try {
        for (const auto &file : files) {
            const auto folder = folderOf(file);
            if (std::find(directories.begin(), directories.end(), folder) == directories.end() &&
                directories.size() < MAXIMUM_WAIT_OBJECTS - 1)
                directories.push_back(folder);
        }
        if (directories.empty()) return true;
        window = target;
        stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stop) return false;
        thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 64 * 1024, entry, this,
            STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
        return thread != nullptr;
    } catch (...) { return false; }
}
unsigned __stdcall StyleWatch::entry(void *self) noexcept { static_cast<StyleWatch *>(self)->run(); return 0; }
void StyleWatch::run() noexcept {
    HANDLE waits[MAXIMUM_WAIT_OBJECTS]{stop};
    DWORD count = 1;
    for (const auto &folder : directories) {
        const auto change = FindFirstChangeNotificationW(folder.c_str(), FALSE,
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (change != INVALID_HANDLE_VALUE) waits[count++] = change;
    }
    for (;;) {
        const auto signaled = WaitForMultipleObjects(count, waits, FALSE, INFINITE);
        if (signaled == WAIT_OBJECT_0 || signaled < WAIT_OBJECT_0 || signaled >= WAIT_OBJECT_0 + count) break;
        FindNextChangeNotification(waits[signaled - WAIT_OBJECT_0]);
        // Let the editor finish saving, then tell the window once.
        if (WaitForSingleObject(stop, 60) == WAIT_OBJECT_0) break;
        PostMessageW(window, styleReadyMessage, 0, 0);
    }
    for (DWORD i = 1; i < count; ++i) FindCloseChangeNotification(waits[i]);
}
}
