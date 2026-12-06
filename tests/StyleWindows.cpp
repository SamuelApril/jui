#include "host/Window.h"
#include "Capture.h"
#include "FixturePointer.h"
#include <dwmapi.h>
#include <chrono>
#include <cstring>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "JSS line %d: %s\n", __LINE__, #test); return 1; } } while (0)
namespace {
struct State {
    std::string path;
    char draft[128] = "unsaved";
    unsigned descriptions = 0, clicks = 0;
    bool watching = true;
};
void clicked() { ++static_cast<State *>(jui_state())->clicks; }
void screen() {
    auto &state = *static_cast<State *>(jui_state());
    ++state.descriptions;
    if (state.watching) jui_stylesheet(state.path.c_str());
    jui_input("Draft", state.draft, sizeof(state.draft));
    jui_class("draft");
    jui_button("Save", clicked);
    jui_class("primary");
    jui_button("Other", clicked);
    jui_text("Label");
    jui_class("label");
}
void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}
template<class Predicate> bool until(Predicate predicate) {
    const auto limit = GetTickCount64() + 4000;
    do { pump(); if (predicate()) return true; Sleep(5); } while (GetTickCount64() < limit);
    return false;
}
void settle(HWND hwnd) {
    for (unsigned i = 0; i < 4; ++i) { UpdateWindow(hwnd); DwmFlush(); pump(); }
}
struct Fixture {
    JuiWindow *window = nullptr;
    std::wstring path;
    ~Fixture() { jui_win32_destroy(window); if (!path.empty()) { DeleteFileW(path.c_str()); DeleteFileW((path + L".new").c_str()); } }
    bool write(const char *text, bool replace = false) const {
        const auto output = replace ? path + L".new" : path;
        const auto file = CreateFileW(output.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE,
            nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD bytes = 0;
        const bool wrote = WriteFile(file, text, DWORD(std::strlen(text)), &bytes, nullptr) && bytes == std::strlen(text);
        CloseHandle(file);
        return wrote && (!replace || MoveFileExW(output.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING));
    }
};
}
int checkJss(HWND parent) {
    Fixture fixture;
    wchar_t temp[MAX_PATH]{}, path[MAX_PATH]{};
    CHECK(GetTempPathW(MAX_PATH, temp) && GetTempFileNameW(temp, L"jss", 0, path));
    fixture.path = path;
    State state;
    const auto bytes = WideCharToMultiByte(CP_UTF8, 0, path, -1, nullptr, 0, nullptr, nullptr);
    state.path.resize(size_t(bytes));
    CHECK(WideCharToMultiByte(CP_UTF8, 0, path, -1, state.path.data(), bytes, nullptr, nullptr));
    state.path.pop_back();
    CHECK(fixture.write(".primary{background:#245a4a;}"));
    const JuiWin32View desc{sizeof(desc), JUI_ABI_VERSION, parent, screen, &state};
    CHECK(jui_win32_mount(&desc, &fixture.window) == JUI_OK);
    auto &window = *fixture.window;
    CHECK(until([&] { return window.styles && window.styles->info.generation == 1; }));
    CHECK(window.view.nodes[2].background == 0x245a4aff);
    settle(window.handle);
    Capture frame;
    CHECK(frame.read(window.handle));
    const auto color = [&] {
        const auto &box = window.view.nodes[2].box;
        return frame.rgb(unsigned((box.x + 8) * window.scale), unsigned((box.y + 9) * window.scale));
    };
    CHECK(color() == 0x245a4a);
    jui_win32_focus(&window, 0);
    SendMessageW(window.handle, WM_CHAR, '!', 0);
    const auto focused = window.focused, caret = window.caret, descriptions = state.descriptions;
    const auto box = window.view.nodes[2].box;
    const auto draft = std::string(state.draft);
    const auto generation = window.styles->info.generation;
    CHECK(fixture.write(".primary{background:#723456;}.primary:hover{background:#1234ab;}", true));
    CHECK(until([&] { return window.styles->info.generation > generation; }));
    CHECK(window.focused == focused && window.caret == caret && draft == state.draft && state.descriptions == descriptions);
    CHECK(window.view.nodes[2].box.y == box.y && window.view.nodes[2].box.width == box.width);
    JuiStyleInfo info{sizeof(info), JUI_ABI_VERSION};
    CHECK(jui_win32_style_info(&window, &info) == JUI_OK && info.restyled_nodes == 1 && info.layout_nodes == 0);
    settle(window.handle);
    CHECK(frame.read(window.handle) && color() == 0x723456);
    CHECK(JuiTest::hover(window, int((box.x + 8) * window.scale), int((box.y + 9) * window.scale)));
    settle(window.handle);
    CHECK(frame.read(window.handle) && color() == 0x1234ab);
    SendMessageW(window.handle, WM_MOUSELEAVE, 0, 0);
    const auto good = window.styles->info.generation;
    CHECK(fixture.write(".primary{background:broken;}"));
    CHECK(until([&] { return window.styles->info.diagnostic.message[0] != 0; }));
    CHECK(window.styles->info.generation == good && window.view.nodes[2].background == 0x723456ff);
    CHECK(DeleteFileW(path));
    Sleep(200);
    pump();
    CHECK(window.styles->info.generation == good);
    CHECK(fixture.write(".primary{width:190dp;background:#112233;} .label{background:#345;color:#fff;}"));
    CHECK(until([&] { return window.styles->info.generation > good; }));
    CHECK(window.view.nodes[2].width == 190 && window.styles->info.layout_nodes == 1);
    CHECK(window.focused == focused && window.caret == caret && state.descriptions == descriptions);
    const auto geometry = window.styles->info.generation;
    CHECK(fixture.write(""));
    CHECK(until([&] { return window.styles->info.generation > geometry; }));
    CHECK(!window.view.nodes[2].hasBackground && !window.view.nodes[2].width);

    // A nested native dialog can pump posted messages inside an application
    // callback. The mailbox must survive the owner-thread publication guard.
    const auto beforeNested = window.styles->info.generation;
    window.inCallback = true;
    CHECK(fixture.write(".primary{background:#456;}"));
    Sleep(180);
    pump();
    CHECK(window.styles->info.generation == beforeNested);
    window.inCallback = false;
    CHECK(jui_win32_refresh(&window) == JUI_OK);
    CHECK(until([&] { return window.styles->info.generation > beforeNested; }));

    // Manual editor buffers use the same typed generation without disk IO.
    state.watching = false;
    CHECK(jui_win32_refresh(&window) == JUI_OK && !window.styles->watch);
    const auto typing = [&] {
        double total = 0, maximum = 0;
        for (unsigned i = 0; i < 200; ++i) {
            const auto start = std::chrono::steady_clock::now();
            SendMessageW(window.handle, WM_CHAR, 'x', 0);
            SendMessageW(window.handle, WM_KEYDOWN, VK_BACK, 0);
            const double elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            total += elapsed;
            maximum = (std::max)(maximum, elapsed);
        }
        std::printf("JSS input dispatch, 200 insert/backspace pairs: mean %.4f ms max %.4f ms\n", total / 200, maximum);
    };
    std::printf("Without stylesheet: ");
    typing();
    JuiStylesheet *manual = nullptr;
    const char source[] = ".primary{background:#abcdef;}.draft:focus{background:#192838;}";
    CHECK(jui_stylesheet_parse(source, sizeof(source) - 1, &manual, nullptr) == JUI_OK);
    CHECK(jui_win32_set_stylesheet(&window, manual) == JUI_OK);
    jui_stylesheet_release(manual);
    CHECK(window.view.nodes[2].background == 0xabcdefff);
    CHECK(jui_win32_refresh(&window) == JUI_OK && window.view.nodes[2].background == 0xabcdefff);
    std::printf("With stylesheet: ");
    typing();
    CHECK(draft == state.draft);
    CHECK(jui_win32_set_stylesheet(&window, nullptr) == JUI_OK && !window.view.nodes[2].hasBackground);
    std::printf("JSS hardware: file reload, rename, invalid/deleted recovery, colors, hover, layout, draft/focus/caret and manual publication passed\n");
    return 0;
}
