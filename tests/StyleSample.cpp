// JSS rendering sample: one screen declared with ordinary JUI calls and
// styled only by a stylesheet (radius, borders, shadows, gradients, opacity,
// typography, stack layers, blur and liquid glass). It records the composed
// window so the effects can be inspected or compared between changes.
//
//   JuicerJuiStyleSample <output.bmp> [stylesheet.jss]
//   JuicerJuiStyleSample --window <prefix> [stylesheet.jss]
//
// --window opens a top-level window with `window { backdrop: mica; }` and a
// button whose focus look has a 480ms linear transition. It captures
// <prefix>-rest.bmp, -mid.bmp (about halfway) and -end.bmp and prints the
// button's fill in each, so interpolation can be checked by value.
//
// Without a path it uses the built-in sheet below. Needs an interactive
// desktop: the capture reads composed screen pixels.
#include <jui.h>
#include "Capture.h"
#include <objbase.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace {
const char *sheet = R"(
:root {
    --window: #0e1014; --text: #e6e8ee; --muted: #9aa1ad; --accent: #3d6ea5; --focus: #8ab4e0;
    --glass-edge: #ffffff2e; --lift: 0 12dp 32dp;
}
.stage { layout: stack; padding: 0; align-items: center;
         background: linear-gradient(135deg, #3a1c71, #0f6e8c); }
.art { layout: column; gap: 10dp; padding: 22dp; fill: true; }
.blob { background: linear-gradient(90deg, #ff7a59, #ffd36e); radius: 40dp; width: 180dp; }
.blob.cool { background: linear-gradient(90deg, #42e695, #3bb2b8); width: 260dp; }
.headline { font-size: 34dp; font-weight: bold; color: #ffffff; }
.card { layout: column; gap: 8dp; padding: 18dp 20dp; width: 300dp; radius: 22dp;
        backdrop: glass(26dp); background: #ffffff14; border: 1dp var(--glass-edge);
        shadow: var(--lift) #0000007a; }
.card-title { font-size: 20dp; font-weight: semibold; color: #ffffff; }
.badge { background: #ffd36e33; color: #ffe3a3; radius: 9dp; padding: 2dp 8dp;
         font-size: 12dp; font-weight: semibold; }
.lens { layout: column; gap: 6dp; padding: 16dp 22dp; width: 250dp; radius: 30dp;
        backdrop: glass; background: #ffffff06; shadow: 0 10dp 26dp #00000059; }
.front { layout: row; gap: 14dp; align-items: center; padding: 0 14dp; }
.row { layout: row; gap: 8dp; align-items: center; }
.code { font: mono; color: #cfe7ff; }
button.primary { background: linear-gradient(180deg, #4f86c6, #3d6ea5); radius: 10dp; border: 1dp #ffffff26; }
button.primary:hover { background: #5b93d4; }
.ghost { opacity: 60%; }
)";
struct State { bool on = true; };
State state;
void noop() {}
void screen() {
    jui_window_padding(0);
    jui_container("stage");
      jui_container("art");
        jui_text("Liquid");          jui_class("headline");
        jui_text(" ");               jui_class("blob");
        jui_text(" ");               jui_class("blob cool");
        jui_text("Glass over a live scene"); jui_class("headline");
      jui_end();
      jui_fill();
      jui_container("front");
      jui_container("lens");
        jui_text("Clear glass");     jui_class("card-title");
        jui_text("backdrop: glass;  the scene bends at the rim"); jui_class("code");
      jui_end();
      jui_container("card");
        jui_container("row");
          jui_text("Juicer");        jui_class("card-title");
          jui_text("JSS v2");        jui_class("badge");
        jui_end();
        jui_text("Blur, refraction and a specular rim, declared in a stylesheet."); jui_class("ghost");
        jui_code("backdrop: glass(26dp);"); jui_class("code");
        jui_container("row");
          jui_button("Open", noop);  jui_class("primary");
          jui_checkbox("Vibrant", &state.on);
        jui_end();
      jui_end();
      jui_end();
    jui_end();
    jui_fill();
}
// Glass lab (--lab): clear liquid glass over dense, high-contrast content in
// Juicer's dark palette, which is where refraction, dispersion and the rim
// lighting have to hold up.
const char *labSheet = R"(
:root { --window: #111214; --text: #d9dce2; --muted: #a5aab5; }
.lab { layout: stack; padding: 0; background: #111214; }
.code { layout: column; gap: 2dp; padding: 14dp 18dp; fill: true; }
.ln { font: mono; color: #c9ced6; }
.kw { font: mono; color: #8ab4e0; }
.str { font: mono; color: #d7b97c; }
.hot { font: mono; color: #e0787a; }
.over { layout: row; fill: true; gap: 18dp; padding: 22dp; }
.side { layout: column; width: 190dp; padding: 16dp; gap: 10dp; radius: 26dp; backdrop: glass;
        background: #00000000; shadow: 0 10dp 26dp #00000052; }
.col { layout: column; fill: true; gap: 18dp; }
.bar { layout: row; padding: 14dp 20dp; radius: 26dp; backdrop: glass; background: #00000000;
       shadow: 0 8dp 22dp #00000047; }
.pill { layout: row; gap: 8dp; padding: 10dp 18dp; radius: 24dp; width: 230dp; backdrop: glass;
        background: #00000000; shadow: 0 10dp 26dp #00000066; }
.title { font-size: 22dp; font-weight: bold; color: #dce3e6; }
)";
void labScreen() {
    static const char *lines[][2] = {
        {"kw", "void JuiWindow::yieldActivation() noexcept {"},
        {"ln", "    if(!handle || parent || GetActiveWindow()!=handle) return;"},
        {"ln", "    for(auto owner=GetWindow(handle,GW_OWNER);owner;"},
        {"str", "        \"the nearest visible, enabled owner keeps activation\";"},
        {"ln", "        if(IsWindowVisible(owner) && IsWindowEnabled(owner)) {"},
        {"hot", "            SetActiveWindow(owner); return;  // 0xff3b30"},
        {"ln", "        }"},
        {"kw", "    const float3 ray = refract(float3(0, 0, -1), normal, 1 / index);"},
        {"ln", "    const float2 offset = ray.xy / max(-ray.z, .2) * depth;"},
        {"str", "    \"Snell, Schlick Fresnel and GGX highlights\""},
        {"ln", "    color = lerp(color, reflection, saturate(fresnel * strength));"},
        {"hot", "    ##########  ||||||||||  ==========  ##########  ||||||||||"},
        {"ln", "    return saturate(color) * coverage;"},
        {"kw", "}"},
        {"ln", "abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789"},
        {"str", "The quick brown fox jumps over the lazy dog. The quick brown fox."},
        {"ln", "abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789"},
        {"hot", "    ##########  ||||||||||  ==========  ##########  ||||||||||"},
    };
    jui_window_padding(0);
    jui_container("lab");
      jui_container("code");
        for (const auto &line : lines) { jui_text(line[1]); jui_class(line[0]); }
      jui_end();
      jui_container("over");
        jui_container("side");
          jui_text("Completion"); jui_text("Typing"); jui_text("Inspections");
        jui_end();
        jui_container("col");
          jui_container("bar"); jui_text("Clear liquid glass"); jui_class("title"); jui_end();
          jui_fill();
          jui_container("pill"); jui_text("Revert"); jui_text("Save"); jui_end();
        jui_end();
      jui_end();
    jui_end();
    jui_fill();
}
// Top-level material window and focus transition.
const char *materialSheet = R"(
:root { --window: #14161c; --text: #eef0f4; --muted: #b3b9c4; --focus: #ffffff; }
window { backdrop: mica; background: #14161c99; }
.pane { layout: column; gap: 14dp; padding: 24dp; }
.title { font-size: 26dp; font-weight: semibold; }
.panel { layout: column; gap: 10dp; padding: 16dp; radius: 14dp; background: #ffffff12; border: 1dp #ffffff1f; }
button.go { width: 200dp; background: #2a6fdb; transition: 480ms linear; radius: 8dp; }
button.go:focus { background: #e2557a; radius: 18dp; }
)";
void materialScreen() {
    jui_window_size(460, 300);
    jui_container("pane");
      jui_title("Mica window");    jui_class("title");
      jui_container("panel");
        jui_text("The desktop tints this window through a translucent window background.");
        jui_button("Focus me", noop); jui_class("go");
      jui_end();
    jui_end();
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

int material(const std::string &prefix, const std::string &source) {
    JuiStylesheet *parsed = nullptr;
    JuiStyleDiagnostic diagnostic{};
    if (jui_stylesheet_parse(source.data(), source.size(), &parsed, &diagnostic) != JUI_OK) {
        std::fprintf(stderr, "%u:%u %s\n", diagnostic.line, diagnostic.column, diagnostic.message);
        return 3;
    }
    // The application theme decides the surface when the window opens.
    jui_theme_set(parsed);
    const JuiWin32Window desc{sizeof(desc), JUI_ABI_VERSION, nullptr, "Mica sample", materialScreen, nullptr, 0, 0};
    JuiWindow *window = nullptr;
    if (jui_win32_open(&desc, &window) != JUI_OK) return 5;
    if (jui_win32_set_stylesheet(window, parsed) != JUI_OK) return 6;
    const auto hwnd = static_cast<HWND>(jui_win32_hwnd(window));
    SetWindowPos(hwnd, HWND_TOPMOST, 60, 60, 0, 0, SWP_NOSIZE);
    jui_win32_raise(window);
    pump(900);
    // The button's fill: the most saturated pixel in the lower half, where
    // the button is the only strongly colored item.
    const auto probe = [](const Capture &frame) {
        uint32_t best = 0;
        int score = -1;
        for (unsigned y = frame.height / 2; y < frame.height; ++y)
            for (unsigned x = 0; x < frame.width; ++x) {
                const auto c = frame.rgb(x, y);
                const int r = int(c >> 16 & 255), g = int(c >> 8 & 255), b = int(c & 255);
                const int spread = std::max({r, g, b}) - std::min({r, g, b});
                if (spread > score) { score = spread; best = c; }
            }
        return best;
    };
    const auto shot = [&](const char *name) {
        Capture frame;
        if (!frame.read(hwnd) || !frame.save((prefix + "-" + name + ".bmp").c_str())) return false;
        std::printf("%s #%06x\n", name, unsigned(probe(frame)));
        return true;
    };
    bool ok = shot("rest");
    jui_win32_focus(window, 0);
    pump(240);
    ok = shot("mid") && ok;
    pump(600);
    ok = shot("end") && ok;
    jui_win32_destroy(window);
    jui_theme_set(nullptr);
    jui_stylesheet_release(parsed);
    return ok ? 0 : 7;
}

int main(int argc, char **argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: JuicerJuiStyleSample [--lab] out.bmp [sheet.jss] | --window prefix\n"); return 2; }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (std::string(argv[1]) == "--window") {
        if (argc < 3) return 2;
        std::string source = materialSheet;
        if (argc > 3) {
            std::ifstream file(argv[3], std::ios::binary);
            std::stringstream text;
            text << file.rdbuf();
            source = text.str();
        }
        return material(argv[2], source);
    }
    const bool lab = std::string(argv[1]) == "--lab";
    if (lab) { ++argv; --argc; if (argc < 2) return 2; }
    std::string source = lab ? labSheet : sheet;
    if (argc > 2) {
        std::ifstream file(argv[2], std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        source = text.str();
    }
    JuiStylesheet *parsed = nullptr;
    JuiStyleDiagnostic diagnostic{};
    if (jui_stylesheet_parse(source.data(), source.size(), &parsed, &diagnostic) != JUI_OK) {
        std::fprintf(stderr, "%u:%u %s\n", diagnostic.line, diagnostic.column, diagnostic.message);
        return 3;
    }
    WNDCLASSW type{};
    type.lpfnWndProc = DefWindowProcW;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"JuiStyleSample";
    RegisterClassW(&type);
    HWND host = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, type.lpszClassName, L"JSS sample",
        WS_POPUP | WS_VISIBLE, 40, 40, 720, 420, nullptr, nullptr, type.hInstance, nullptr);
    if (!host) return 4;
    const JuiWin32View view{sizeof(view), JUI_ABI_VERSION, host, lab ? labScreen : screen, &state};
    JuiWindow *window = nullptr;
    if (jui_win32_mount(&view, &window) != JUI_OK) return 5;
    if (jui_win32_set_stylesheet(window, parsed) != JUI_OK) return 6;
    jui_stylesheet_release(parsed);
    jui_win32_fit(window);
    pump(800);
    Capture frame;
    const bool ok = frame.read(static_cast<HWND>(jui_win32_hwnd(window))) && frame.save(argv[1]);
    jui_win32_destroy(window);
    DestroyWindow(host);
    return ok ? 0 : 7;
}
