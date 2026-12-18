#include "host/Window.h"
#include "layout/Layout.h"
#include "Capture.h"
#include "FixturePointer.h"
int checkJss(HWND parent);
int checkNativeForms(HWND parent);
int checkNativeDataServices();
int checkNativeLists(HWND parent);
#include <Calculator.h>
#include <dwmapi.h>
#include <psapi.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #test); return 1; } } while (0)

namespace {
using Clock = std::chrono::steady_clock;

void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

void settle(HWND child) {
    for (int i = 0; i < 4; ++i) {
        UpdateWindow(child);
        DwmFlush();
        pump();
    }
}

struct Host {
    HWND hwnd = nullptr;
    JuiWindow *view = nullptr;
    ~Host() { jui_win32_destroy(view); if (hwnd) DestroyWindow(hwnd); }
};

jui::Rect control(const JuiWindow &view, const char *label) {
    for (const auto &node : view.view.nodes)
        if (node.click && std::strcmp(view.view.label(node), label) == 0)
            return node.box;
    return {};
}

LPARAM coordinate(const JuiWindow &view, const char *label) {
    const auto box = control(view, label);
    return MAKELPARAM(int((box.x + box.width / 2) * view.scale), int((box.y + box.height / 2) * view.scale));
}

void click(HWND window, LPARAM at) {
    SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, at);
    SendMessageW(window, WM_LBUTTONUP, 0, at);
}

void ignoreClick() {}

struct CheckState { bool checked = false; unsigned changes = 0; };
void onCheckbox() {
    auto &state = *static_cast<CheckState *>(jui_state());
    ++state.changes;
}

void styleRow() {
    jui_text("Plain");
    jui_button("Save", ignoreClick);
    jui_background("#245A4A");
    jui_text_color("#f80");
}

void styleGrid() {
    jui_button("Wide", ignoreClick);
    jui_span(2);
    jui_text("Next row");
}

void styleSection() {
    jui_row(styleRow);
    jui_gap(13);
    jui_background("#182a3a");
    jui_grid(2, styleGrid);
}

void styledScreen() {
    const JuiTheme colors{"#123", "#468", "#122436", "#eee", nullptr, nullptr, nullptr, nullptr};
    jui_theme(&colors);
    jui_title("Style");
    jui_section("Examples", styleSection);
    jui_value("42");
    jui_button("Default", ignoreClick);
    auto &state = *static_cast<CheckState *>(jui_state());
    jui_checkbox("Wrap this checkbox label when the window gets narrow", &state.checked);
    jui_width(160);
    jui_on_change(onCheckbox);
    jui_checkbox("Disabled", nullptr);
}

const jui::Node *find(const jui::Tree &tree, const char *label) {
    for (const auto &node : tree.nodes)
        if (node.length && std::strcmp(tree.label(node), label) == 0)
            return &node;
    return nullptr;
}

int checkStyles(Host &host) {
    // Mount a new view in the same test host and check the colors after
    // presentation. Layout assertions also catch settings escaping a group.
    jui_win32_destroy(host.view);
    CheckState state;
    const JuiWin32View desc{sizeof(desc), JUI_ABI_VERSION, host.hwnd, styledScreen, &state};
    CHECK(jui_win32_mount(&desc, &host.view) == JUI_OK);
    const auto child = static_cast<HWND>(jui_win32_hwnd(host.view));
    const auto scale = host.view->scale;
    settle(child);
    Capture frame;
    CHECK(frame.read(child));
    CHECK(frame.rgb(3, 3) == 0x112233);
    const auto &tree = host.view->view;
    const auto *title = find(tree, "Style");
    const auto *section = find(tree, "Examples");
    const auto *plain = find(tree, "Plain");
    const auto *save = find(tree, "Save");
    const auto *wide = find(tree, "Wide");
    const auto *next = find(tree, "Next row");
    const auto *value = find(tree, "42");
    const auto *standard = find(tree, "Default");
    CHECK(title && section && plain && save && wide && next && value && standard);
    CHECK(title->box.y < section->box.y && section->box.y < plain->box.y);
    CHECK(plain->box.y == save->box.y && save->box.x - plain->box.x - plain->box.width == 13);
    CHECK(wide->span == 2 && wide->box.width == section->box.width);
    CHECK(next->box.y > wide->box.y && next->box.x == wide->box.x);
    const auto colorAt = [&](const jui::Node *node) {
        return frame.rgb(unsigned((node->box.x + 7) * scale), unsigned((node->box.y + 8) * scale));
    };
    CHECK(colorAt(save) == 0x245a4a);
    CHECK(colorAt(value) == 0x122436);
    CHECK(colorAt(standard) == 0x446688);
    CHECK(frame.rgb(unsigned((section->box.x + section->box.width - 12) * scale),
                    unsigned((save->box.y + 8) * scale)) == 0x182a3a);
    unsigned orange = 0;
    for (unsigned y = unsigned(save->box.y * scale); y < unsigned((save->box.y + save->box.height) * scale); ++y) {
        for (unsigned x = unsigned(save->box.x * scale); x < unsigned((save->box.x + save->box.width) * scale); ++x) {
            const auto rgb = frame.rgb(x, y);
            orange += (rgb >> 16) > 200 && ((rgb >> 8) & 255) > 115 && (rgb & 255) < 55;
        }
    }
    CHECK(orange > 10);
    const auto *checkbox = find(tree, "Wrap this checkbox label when the window gets narrow");
    const auto *disabled = find(tree, "Disabled");
    CHECK(checkbox && disabled && !disabled->interactive());
    CHECK(checkbox->wrapWidth > 0 && checkbox->box.height >= 2 * jui::checkboxMinimumHeight);
    const auto box = checkbox->box;
    const auto checkX = unsigned((box.x + 6) * scale), checkY = unsigned((box.y + 9) * scale);
    CHECK(frame.rgb(checkX, checkY) == 0x122436);
    click(child, MAKELPARAM(checkX, checkY));
    SendMessageW(child, WM_MOUSELEAVE, 0, 0);
    settle(child);
    CHECK(state.checked && state.changes == 1 && frame.read(child));
    CHECK(frame.rgb(checkX, checkY) == 0x60a5fa);
    SendMessageW(child, WM_KEYDOWN, VK_SPACE, 0);
    SendMessageW(child, WM_KEYUP, VK_SPACE, 0);
    CHECK(!state.checked && state.changes == 2);

    jui::Palette palette{};
    JuiTheme invalid{};
    invalid.text_color = "#wrong";
    CHECK(!jui::applyTheme(&invalid, palette) && palette == jui::Palette{});
    jui::Color hex = 0;
    CHECK(jui::parseColor("#1a2F", hex) && hex == 0x11aa22ff);
    CHECK(jui::parseColor("#109b8800", hex) && hex == 0x109b8800);
    CHECK(!jui::parseColor("#12345", hex));
    return 0;
}

struct Form {
    char value[16]{};
    float offset = 0;
    int updates = 0;
};
Form &form() { return *static_cast<Form *>(jui_state()); }
void inputChanged() { ++form().updates; }
void formContents() {
    for (auto i = 0; i < 18; ++i)
        jui_button("Scroll item", ignoreClick);
    jui_button("Last item", ignoreClick);
}
void formView() {
    jui_input("Search", form().value, sizeof(form().value));
    jui_on_change(inputChanged);
    jui_scroll(formContents);
    jui_scroll_position(&form().offset);
    jui_fill();
    jui_button("Close", jui_close);
}

int checkForm(Host &host) {
    jui_win32_destroy(host.view);
    Form state;
    const JuiWin32View desc{sizeof(desc), JUI_ABI_VERSION, host.hwnd, formView, &state};
    CHECK(jui_win32_mount(&desc, &host.view) == JUI_OK);
    const auto window = static_cast<HWND>(jui_win32_hwnd(host.view));
    const auto field = find(host.view->view, "Search");
    CHECK(field && field->interactive());
    jui_win32_focus(host.view, 0);
    SendMessageW(window, WM_CHAR, L'a', 0);
    SendMessageW(window, WM_UNICHAR, 0xe9, 0);
    CHECK(std::strcmp(state.value, "a\xc3\xa9") == 0 && state.updates == 2);
    SendMessageW(window, WM_KEYDOWN, VK_BACK, 0);
    CHECK(std::strcmp(state.value, "a") == 0 && state.updates == 3);
    SendMessageW(window, WM_KEYDOWN, VK_HOME, 0);
    SendMessageW(window, WM_CHAR, L'b', 0);
    CHECK(std::strcmp(state.value, "ba") == 0 && state.updates == 4);
    const auto *last = find(host.view->view, "Last item");
    const auto *close = find(host.view->view, "Close");
    CHECK(last && !last->clip.height && close && close->clip.height > 0);
    const auto footerY = close->clip.y;
    POINT pointer{int(last->box.x * host.view->scale + 10), int(100 * host.view->scale)};
    ClientToScreen(window, &pointer);
    SendMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), MAKELPARAM(pointer.x, pointer.y));
    CHECK(state.offset > 0 && close->clip.y == footerY);
    const auto lastId = jui::Index(last - host.view->view.nodes.data());
    host.view->focused = lastId;
    host.view->focusChanged();
    CHECK(last->clip.height >= last->box.height - .1f && close->clip.y == footerY);
    settle(window);
    Capture pixels;
    CHECK(pixels.read(window));
    const auto scale = host.view->scale;
    CHECK(pixels.rgb(unsigned((last->clip.x + 8) * scale), unsigned((last->clip.y + 10) * scale)) == 0x2c2c32);
    jui_win32_destroy(host.view);
    host.view = nullptr;
    return 0;
}
}

int main(int argc, char **argv) {
    if (const auto data = checkNativeDataServices()) return data;
    if (!GetSystemMetrics(SM_CMONITORS))
        return 77;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Host host;
    if (argc == 2 && std::strcmp(argv[1], "--forms") == 0) {
        // Exercise native form contracts without relying on screen pixel
        // sampling or performance thresholds in the calculator fixture.
        host.hwnd = CreateWindowExW(0, L"STATIC", L"JUI form owner", WS_OVERLAPPEDWINDOW,
            40, 56, 440, 360, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        CHECK(host.hwnd);
        ShowWindow(host.hwnd, SW_SHOWNOACTIVATE);
        return checkNativeForms(host.hwnd);
    }
    JuiCalculator calc;
    jui_calculator_init(&calc);
    const auto dpi = GetDpiForSystem();
    host.hwnd = CreateWindowExW(WS_EX_TOPMOST, L"STATIC", L"JUI hardware verification", WS_POPUP | WS_CLIPCHILDREN,
        40, 56, MulDiv(JUI_CALCULATOR_WIDTH, dpi, 96), MulDiv(JUI_CALCULATOR_HEIGHT, dpi, 96),
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(host.hwnd);
    const JuiWin32View desc{sizeof(desc), JUI_ABI_VERSION, host.hwnd, jui_calculator_screen, &calc};
    const auto mounted = jui_win32_mount(&desc, &host.view);
    if (mounted == JUI_GPU_UNAVAILABLE)
        return 77;
    CHECK(mounted == JUI_OK);
    JuiStylesheet *sheet = nullptr;
    CHECK(jui_calculator_stylesheet(&sheet) == JUI_OK);
    const auto styled = jui_win32_set_stylesheet(host.view, sheet);
    jui_stylesheet_release(sheet);
    CHECK(styled == JUI_OK);
    const auto child = static_cast<HWND>(jui_win32_hwnd(host.view));
    CHECK(child);
    ShowWindow(host.hwnd, SW_SHOWNOACTIVATE);
    settle(child);
    JgeDeviceInfo device{sizeof(device), JGE_ABI_VERSION};
    CHECK(jge_device_info(host.view->graphics->device, &device) == JGE_OK);
    CHECK(device.adapter == JGE_ADAPTER_HARDWARE);
    Capture initial, frame;
    CHECK(initial.read(child));
    // Record the first composed frame now so a later failure still leaves a
    // capture for text and color review; the final frame replaces it.
    if (argc > 1) CHECK(initial.save(argv[1]));
    CHECK(initial.rgb(3, 3) == 0x18181b);
    const auto seven = control(*host.view, "7");
    const unsigned cx = unsigned((seven.x + 7) * host.view->scale);
    const unsigned cy = unsigned((seven.y + 8) * host.view->scale);
    CHECK(initial.rgb(cx, cy) == 0x2c2c32);
    CHECK(JuiTest::hover(*host.view, int(cx), int(cy)));
    settle(child);
    CHECK(frame.read(child));
    CHECK(frame.rgb(cx, cy) == 0x39393f);

    // Hover leaves the value untouched. A click outside its original
    // button cancels the operation. Tab moves to the next enabled control.
    CHECK(std::strcmp(calc.display, "0") == 0);
    SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, coordinate(*host.view, "7"));
    SendMessageW(child, WM_LBUTTONUP, 0, coordinate(*host.view, "8"));
    CHECK(std::strcmp(calc.display, "0") == 0);
    click(child, coordinate(*host.view, "7"));
    SendMessageW(child, WM_KEYDOWN, VK_TAB, 0);
    SendMessageW(child, WM_KEYDOWN, VK_SPACE, 0);
    SendMessageW(child, WM_KEYDOWN, VK_SPACE, 1L << 30);
    SendMessageW(child, WM_KEYUP, VK_SPACE, 0);
    CHECK(std::strcmp(calc.display, "78") == 0);

    // Measure event dispatch for 200 action events. Presentation is checked
    // separately since these synthetic events are delivered without waits.
    double longest = 0, total = 0;
    for (int i = 0; i < 40; ++i) {
        for (const char *key : {"C", "7", "+", "8", "="}) {
            const auto at = coordinate(*host.view, key);
            const auto start = Clock::now();
            click(child, at);
            const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            total += elapsed;
            longest = std::max(longest, elapsed);
        }
        CHECK(std::strcmp(calc.display, "15") == 0);
    }
    SendMessageW(child, WM_MOUSELEAVE, 0, 0);
    settle(child);
    CHECK(frame.read(child));
    unsigned changed = 0, foreground = 0;
    const auto scale = host.view->scale;
    for (unsigned y = unsigned(20 * scale); y < unsigned(64 * scale); ++y) {
        for (unsigned x = unsigned(200 * scale); x < unsigned(284 * scale); ++x) {
            const auto color = frame.rgb(x, y);
            changed += color != initial.rgb(x, y);
            foreground += ((color >> 16) & 255) > 170;
        }
    }
    CHECK(changed > 20 && foreground > 20);
    if (argc > 1)
        CHECK(frame.save(argv[1]));
    JgeResourceStats resources{sizeof(resources), JGE_ABI_VERSION};
    PROCESS_MEMORY_COUNTERS_EX memory{sizeof(memory)};
    CHECK(jge_device_resource_stats(host.view->graphics->device, &resources) == JGE_OK);
    CHECK(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory), sizeof(memory)));
    std::printf("%s %.0f%% | 200 mouse actions avg %.3f ms max %.3f ms | "
                "JGE vertex %llu B coverage texture %llu B | resident %.2f MiB private %.2f MiB\n",
        device.name, scale * 100, total / 200, longest,
        static_cast<unsigned long long>(resources.vertex_bytes), static_cast<unsigned long long>(resources.texture_bytes),
        double(memory.WorkingSetSize) / 1048576, double(memory.PrivateUsage) / 1048576);

    SetWindowPos(host.hwnd, nullptr, 0, 0, int(350 * scale), int(310 * scale), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(jui_win32_fit(host.view) == JUI_OK);
    settle(child);
    CHECK(frame.read(child) && frame.width == uint32_t(350 * scale) && frame.rgb(3, 3) == 0x18181b);
    // Exercise the same DPI message handler at 150%, independent of the
    // desktop's physical monitor configuration.
    constexpr int highDpi = 144;
    SendMessageW(child, WM_DPICHANGED, MAKELPARAM(highDpi, highDpi), 0);
    CHECK(SetWindowPos(host.hwnd, nullptr, 0, 0, MulDiv(JUI_CALCULATOR_WIDTH, highDpi, 96),
        MulDiv(JUI_CALCULATOR_HEIGHT, highDpi, 96), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
    CHECK(jui_win32_fit(host.view) == JUI_OK);
    settle(child);
    const auto scaled = control(*host.view, "7");
    CHECK(frame.read(child) && frame.width == uint32_t(MulDiv(JUI_CALCULATOR_WIDTH, highDpi, 96)));
    CHECK(frame.rgb(unsigned((scaled.x + 7) * 1.5f), unsigned((scaled.y + 8) * 1.5f)) == 0x2c2c32);
    click(child, coordinate(*host.view, "7"));
    CHECK(std::strcmp(calc.display, "7") == 0);
    const auto styleResult = checkStyles(host);
    if (styleResult) return styleResult;
    const auto form = checkForm(host);
    if (form) return form;
    const auto native = checkNativeForms(host.hwnd);
    if(native) return native;
    const auto lists=checkNativeLists(host.hwnd);
    return lists ? lists : checkJss(host.hwnd);
}
