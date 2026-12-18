#pragma once

#include <windows.h>
#include "style/Stylesheet.h"
#include <string>
#include <vector>

namespace jui {
constexpr UINT styleReadyMessage = WM_APP + 0x2a0;
// Watches the folders of every file a window's stylesheets read and posts
// styleReadyMessage after a change. The UI thread re-reads and re-parses;
// the worker only sleeps on change notifications.
class StyleWatch {
    HWND window = nullptr;
    HANDLE stop = nullptr, thread = nullptr;
    std::vector<std::wstring> directories;
    void run() noexcept;
    static unsigned __stdcall entry(void *self) noexcept;
public:
    ~StyleWatch();
    bool open(HWND target, const std::vector<std::wstring> &files) noexcept;
};

// The stylesheets one declaration pass asked for, combined into one source.
struct ComposedStyles {
    std::string source;
    std::vector<std::wstring> files;            // Every file read, imports included.
    std::vector<std::string> names;             // Display names, parallel to files (+ inline sources).
    std::vector<std::pair<uint32_t, uint32_t>> lines; // Per source line: name index, line in that file.
    std::string error;                          // "file:line: message" when composing failed.
};
// key: entries of 'f' + path or 's' + inline source, each ending in '\0'.
bool composeStyles(const std::string &key, ComposedStyles &out) noexcept;
// Turn a parser diagnostic into "file:line:column: message".
std::string describeStyleError(const ComposedStyles &styles, const JuiStyleDiagnostic &error);
}
