#pragma once
#include <jui.h>
#include <windows.h>

namespace jui::process {
struct CloseHandle {
    void operator()(void *handle) const { if (handle && handle != INVALID_HANDLE_VALUE) ::CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, CloseHandle>;

struct Pipe {
    Handle parent, child, ready;
    OVERLAPPED operation{};
    bool pending = false;
    ~Pipe();
    DWORD open(bool read);
    DWORD begin(bool read, char *buffer, DWORD bytes);
    DWORD take(DWORD &bytes);
};

// Keep process policy separate from the pipes. A job contains descendants so
// cancellation, timeout and output-limit cleanup cover the whole command.
DWORD launch(const ProcessOptions &, HANDLE input, HANDLE output, HANDLE error,
             Handle &job, Handle &process);
}
