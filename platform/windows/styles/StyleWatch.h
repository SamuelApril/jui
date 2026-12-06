#pragma once

#include <windows.h>
#include "style/Stylesheet.h"
#include <mutex>

namespace jui {
constexpr UINT styleReadyMessage = WM_APP + 0x2a0;
// One worker exists only for an explicitly watched development stylesheet.
// The mailbox holds at most one generation and never owns a UI object pointer.
class StyleWatch {
    HWND window = nullptr;
    HANDLE stop = nullptr, thread = nullptr;
    std::wstring path, directory;
    std::mutex mutex;
    JuiStylesheet *pending = nullptr;
    JuiStyleDiagnostic diagnostic{};
    bool ready = false;
    void publish(JuiStylesheet *sheet, const JuiStyleDiagnostic &error) noexcept;
    void run() noexcept;
    static unsigned __stdcall entry(void *self) noexcept;
public:
    ~StyleWatch();
    bool open(HWND target, const std::string &file) noexcept;
    bool take(JuiStylesheet *&sheet, JuiStyleDiagnostic &error) noexcept;
};
}
