#include <jui.h>
#include "../services/DragData.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <memory>

namespace {
struct Clipboard {
    bool open;
    explicit Clipboard(HWND owner) noexcept : open(OpenClipboard(owner) != FALSE) {}
    ~Clipboard() { if (open) CloseClipboard(); }
};

template<class T> struct LockedMemory {
    HGLOBAL allocation;
    T *data = allocation ? static_cast<T *>(GlobalLock(allocation)) : nullptr;
    ~LockedMemory() { if (data) GlobalUnlock(allocation); }
};
using LockedText = LockedMemory<wchar_t>;
using ClipboardMemory = std::unique_ptr<void, decltype(&GlobalFree)>;

ClipboardMemory copyBlock(const void *data, size_t size) {
    ClipboardMemory memory(GlobalAlloc(GMEM_MOVEABLE, size), GlobalFree);
    const LockedMemory<void> block{memory.get()};
    if (!block.data) return {nullptr, GlobalFree};
    std::memcpy(block.data, data, size);
    return memory;
}

constexpr auto maxLength = size_t((std::numeric_limits<int>::max)());
}

bool jui_clipboard_has_text(void) {
    return IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE;
}

int jui_clipboard_write_text(void *owner, const char *utf8, size_t bytes) {
    if (!owner || bytes >= maxLength || (bytes && (!utf8 || std::memchr(utf8, 0, bytes))))
        return JUI_INVALID_VIEW;
    const auto units = bytes ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, int(bytes), nullptr, 0) : 0;
    if (bytes && !units) return JUI_INVALID_VIEW;
    // CF_UNICODETEXT uses CRLF. Count the extra units from the UTF-8 bytes,
    // then expand backwards in the same movable block after conversion.
    size_t extra = 0;
    for (size_t i = 0; i < bytes; ++i) {
        if (utf8[i] == '\n' && (!i || utf8[i - 1] != '\r')) ++extra;
        if (utf8[i] == '\r' && (i + 1 == bytes || utf8[i + 1] != '\n')) ++extra;
    }
    const auto length = size_t(units) + extra;
    if (length >= maxLength) return JUI_INVALID_VIEW;
    auto allocation = GlobalAlloc(GMEM_MOVEABLE, (length + 1) * sizeof(wchar_t));
    if (!allocation) return JUI_PLATFORM_ERROR;
    bool ready = false;
    {
        LockedText text{allocation};
        if (text.data && (!units || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, int(bytes), text.data, units) == units)) {
            text.data[length] = 0;
            for (size_t source = size_t(units), target = length; source && source != target;) {
                const auto next = text.data[--source];
                if (next == L'\r' && text.data[target] != L'\n') text.data[--target] = L'\n';
                text.data[--target] = next;
                if (next == L'\n' && (!source || text.data[source - 1] != L'\r')) text.data[--target] = L'\r';
            }
            ready = true;
        }
    }
    if (ready) {
        const Clipboard clipboard(static_cast<HWND>(owner));
        if (clipboard.open && EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, allocation))
            return JUI_OK; // Windows takes ownership after publishing it.
    }
    GlobalFree(allocation);
    return JUI_PLATFORM_ERROR;
}

int jui_clipboard_read_text(void *owner, size_t max_bytes, bool single_line,
                            JuiClipboardTextSink sink, void *context) {
    if (!max_bytes || !sink) return JUI_INVALID_VIEW;
    max_bytes = std::min(max_bytes, maxLength - 1);
    try {
        std::array<char, 512> inlineText; // "small" is a macro in rpcndr.h.
        std::unique_ptr<char[]> large;
        auto *output = inlineText.data();
        size_t bytes = 0;
        {
            const Clipboard clipboard(static_cast<HWND>(owner));
            if (!clipboard.open) return JUI_PLATFORM_ERROR;
            auto allocation = GetClipboardData(CF_UNICODETEXT);
            if (!allocation) return JUI_PLATFORM_ERROR;
            const LockedText text{allocation};
            if (!text.data) return JUI_PLATFORM_ERROR;
            // Each normalized byte can take at most two clipboard units (CRLF).
            const auto limit = std::min({GlobalSize(allocation) / sizeof(wchar_t), max_bytes * 2 + 1, maxLength});
            size_t units = 0, crlf = 0;
            for (; units < limit && text.data[units]; ++units) {
                if (single_line && (text.data[units] < L' ' || text.data[units] == 127)) break;
                if (units && text.data[units - 1] == L'\r' && text.data[units] == L'\n') ++crlf;
            }
            if (units == limit) return JUI_INVALID_VIEW;
            if (units) {
                const auto length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data, int(units), nullptr, 0, nullptr, nullptr);
                if (!length || size_t(length) - crlf > max_bytes) return JUI_INVALID_VIEW;
                if (size_t(length) > inlineText.size()) {
                    large.reset(new char[size_t(length)]);
                    output = large.get();
                }
                if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data, int(units), output, length, nullptr, nullptr) != length)
                    return JUI_PLATFORM_ERROR;
                // Compact in place and preserve a lone CR as an LF separator.
                for (int i = 0; i < length; ++i) {
                    if (output[i] == '\r') {
                        if (i + 1 < length && output[i + 1] == '\n') continue;
                        output[i] = '\n';
                    }
                    output[bytes++] = output[i];
                }
            }
        }
        return sink(context, output, bytes) ? JUI_OK : JUI_CANCELLED;
    } catch (...) {
        return JUI_PLATFORM_ERROR;
    }
}

bool jui_clipboard_has_files(void) {
    return IsClipboardFormatAvailable(CF_HDROP) != FALSE;
}

int jui_clipboard_read_files(void *owner, JuiClipboardFilesSink sink, void *context) {
    if (!sink) return JUI_INVALID_VIEW;
    try {
        std::vector<std::string> paths;
        DWORD effect = DROPEFFECT_COPY;
        DWORD sequence = 0;
        {
            const Clipboard clipboard(static_cast<HWND>(owner));
            if (!clipboard.open) return JUI_PLATFORM_ERROR;
            const auto data = GetClipboardData(CF_HDROP);
            if (!data) return JUI_CANCELLED;
            const auto size = GlobalSize(data);
            if (size > JUI_DRAG_MAX_BYTES) return JUI_INVALID_VIEW;
            const LockedMemory<const void> block{data};
            paths = JuiOle::unpackFileDrop(block.data, size, JUI_DRAG_MAX_BYTES);
            if (paths.empty()) return JUI_INVALID_VIEW;
            if (const auto format = JuiOle::preferredFormat()) {
                const auto data = GetClipboardData(format);
                if (data && GlobalSize(data) >= sizeof(effect)) {
                    const LockedMemory<const void> action{data};
                    if (action.data) std::memcpy(&effect, action.data, sizeof(effect));
                }
            }
            // Delayed rendering can update the sequence when a format is read.
            sequence = GetClipboardSequenceNumber();
        }
        std::vector<const char *> pointers;
        pointers.reserve(paths.size());
        for (const auto& path : paths) pointers.push_back(path.c_str());
        return sink(context, pointers.data(), pointers.size(), effect == DROPEFFECT_MOVE, sequence)
            ? JUI_OK : JUI_CANCELLED;
    } catch (...) {
        return JUI_PLATFORM_ERROR;
    }
}

int jui_clipboard_write_files(void *owner, const char *const *paths, size_t count,
                             bool cut, uint32_t expected_sequence) {
    if (!owner || (!count && !expected_sequence)) return JUI_INVALID_VIEW;
    try {
        ClipboardMemory files(nullptr, GlobalFree), preferred(nullptr, GlobalFree);
        UINT format = 0;
        if (count) {
            const auto data = JuiOle::packFileDrop(paths, count);
            if (data.empty()) return JUI_INVALID_VIEW;
            format = JuiOle::preferredFormat();
            if (!format) return JUI_PLATFORM_ERROR;
            files = copyBlock(data.data(), data.size());
            const DWORD effect = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
            preferred = copyBlock(&effect, sizeof(effect));
            if (!files || !preferred) return JUI_PLATFORM_ERROR;
        }
        const Clipboard clipboard(static_cast<HWND>(owner));
        if (!clipboard.open) return JUI_PLATFORM_ERROR;
        // Check while holding the clipboard, before any mutation.
        if (expected_sequence && GetClipboardSequenceNumber() != expected_sequence) return JUI_CANCELLED;
        if (!EmptyClipboard()) return JUI_PLATFORM_ERROR;
        if (!count) return JUI_OK;
        if (!SetClipboardData(CF_HDROP, files.get())) return JUI_PLATFORM_ERROR;
        files.release();
        if (!SetClipboardData(format, preferred.get())) return JUI_PLATFORM_ERROR;
        preferred.release();
        return JUI_OK;
    } catch (...) {
        return JUI_PLATFORM_ERROR;
    }
}
