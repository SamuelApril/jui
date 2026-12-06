#pragma once

#include <jui.h>
#include <windows.h>

namespace jui::input {
struct Target {
    HWND window;
    JuiWin32Input &state;
    JuiInputSink sink;
    void *context;
    intptr_t &result;

    bool emit(const JuiInputEvent &event) const { return sink(context, &event); }
};

uint32_t modifiers() noexcept;
bool pointer(const Target &, UINT, WPARAM, LPARAM);
bool text(const Target &, UINT, WPARAM, LPARAM);
void endComposition(const Target &);
}
