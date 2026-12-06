// Text quality sample: draws fixed lines through a JUI canvas and records the
// composed window, so JUI's text can be compared with another renderer's
// capture of the same lines at the same font, size and colors.
//
//   JuicerJuiTextSample <output.bmp> [opaque|translucent] [family] [px] [rrggbb text] [rrggbb background]
//
// Opaque backgrounds get subpixel text when the monitor has ClearType on;
// "translucent" clears with alpha below 1 to record the grayscale path.
//
// Needs an interactive desktop: the capture reads composed screen pixels.
#include <jui.h>
#include "Capture.h"
#include <objbase.h>
#include <cstdlib>
#include <cstdio>
#include <string>

namespace {
using namespace jui::drawing;
const char *lines[] = {
    "The quick brown fox jumps over the lazy dog 0123456789",
    "const auto layout = tabLayout(tree, node); // {}[]()<>;:,.",
    "if (status != JGE_OK) return status; 1Il|O0o @#$%^&*~",
    "Window::paint() noexcept -> settle(child); x = y + 42;",
};
struct Sample {
    std::string family = "Consolas";
    float px = 15;
    uint32_t ink = 0xbfbdb6, paper = 0x0d1016;
    Text font;
    bool prepared = false;
};
JgeColor channels(uint32_t rgb) {
    return {float((rgb >> 16) & 255) / 255, float((rgb >> 8) & 255) / 255, float(rgb & 255) / 255, 1};
}
JgeStatus draw(void *state, const JuiCanvasDraw *frame) {
    auto &sample = *static_cast<Sample *>(state);
    if (!sample.prepared) {
        sample.font.setFont(sample.family.c_str(), sample.px);
        sample.prepared = true;
    }
    Paint paint(*frame);
    paint.fillRect({0, 0, double(frame->pixel_width) / frame->scale, double(frame->pixel_height) / frame->scale},
                   Color::rgb(sample.paper));
    double y = 10;
    for (const auto *line : lines) {
        const auto label = sample.font.label(line);
        if (label.layout) paint.text(label.layout.get(), {10, y}, Color::rgb(sample.ink));
        y += 24; // Zed's line pitch at 15 px
    }
    return paint.status();
}
void pump(int milliseconds) {
    const auto end = GetTickCount64() + uint64_t(milliseconds);
    MSG message;
    while (GetTickCount64() < end) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        Sleep(5);
    }
}
} // namespace

int main(int argc, char **argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: JuicerJuiTextSample out.bmp [gray|lcd] [family] [px] [ink] [paper]\n"); return 2; }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Sample sample;
    const bool opaque = argc < 3 || std::string(argv[2]) != "translucent";
    if (argc > 3) sample.family = argv[3];
    if (argc > 4) sample.px = float(std::atof(argv[4]));
    if (argc > 5) sample.ink = uint32_t(std::strtoul(argv[5], nullptr, 16));
    if (argc > 6) sample.paper = uint32_t(std::strtoul(argv[6], nullptr, 16));

    WNDCLASSW type{};
    type.lpfnWndProc = DefWindowProcW;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"JuiTextSample";
    RegisterClassW(&type);
    HWND host = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, type.lpszClassName, L"JUI text sample",
        WS_POPUP | WS_VISIBLE, 40, 40, 620, 120, nullptr, nullptr, type.hInstance, nullptr);
    if (!host) return 3;
    JuiCanvasViewDesc desc{sizeof(desc), JUI_ABI_VERSION, &sample, draw};
    desc.clear = channels(sample.paper);
    if (!opaque) desc.clear.a = .999f;
    JuiCanvas *canvas = nullptr;
    if (jui_win32_canvas_view(host, &desc, &canvas) != JGE_OK) return 4;
    jui_canvas_view_fit(canvas);
    jui_canvas_view_show(canvas, true);
    jui_canvas_view_request(canvas);
    pump(700);
    JuiCanvasInfo info{sizeof(info), JUI_ABI_VERSION};
    jui_canvas_view_info(canvas, &info);
    std::printf("frames=%llu lcd=%d cleartype=%.2f geometry=%d gamma=%.2f contrast=%.2f grayscale_contrast=%.2f scale=%.2f\n",
        static_cast<unsigned long long>(info.frames), int(info.lcd), info.text.cleartype_level,
        int(info.text.pixel_geometry), info.text.gamma, info.text.contrast, info.text.grayscale_contrast, info.scale);
    Capture frame;
    const bool ok = frame.read(static_cast<HWND>(jui_win32_canvas_window(canvas))) && frame.save(argv[1]);
    jui_canvas_destroy(canvas);
    DestroyWindow(host);
    return ok ? 0 : 5;
}
