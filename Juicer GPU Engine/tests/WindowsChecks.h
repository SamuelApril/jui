#pragma once

#include "Surface.h"
#include <cstdio>
#include <cstdlib>

inline void check(bool result, const char *expression, int line) {
    if (!result) {
        std::fprintf(stderr, "%d: %s\n", line, expression);
        std::exit(1);
    }
}
#define CHECK(condition) check(bool(condition), #condition, __LINE__)

inline void pump() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

template<class Operation>
JgeStatus retry(Operation operation) {
    const auto start = GetTickCount64();
    do {
        pump();
        const auto result = operation();
        if (result != JGE_NOT_READY)
            return result;
        Sleep(1);
    } while (GetTickCount64() - start < 3000);
    return JGE_NOT_READY;
}
