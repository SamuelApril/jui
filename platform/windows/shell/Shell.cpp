#include "Shell.h"
#include "frames/GeometryFrame.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <dwmapi.h>

namespace {
constexpr wchar_t hostClass[] = L"Juicer.JUI.Shell";
constexpr wchar_t captionClass[] = L"Juicer.JUI.Caption";
bool registerClasses() {
    WNDCLASSEXW c{sizeof c};
    c.hInstance = GetModuleHandleW(nullptr); c.lpfnWndProc = JuiShell::procedure;
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW); c.style = CS_DBLCLKS;
    c.lpszClassName = hostClass;
    if (!RegisterClassExW(&c) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    c.lpszClassName = captionClass;
    return RegisterClassExW(&c) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}
}

JgeStatus jui::shell::ownerStatus(const JuiShell *s) noexcept {
    if (!s) return JGE_INVALID_ARGUMENT;
    return s->owner == GetCurrentThreadId() ? JGE_OK : JGE_WRONG_THREAD;
}
JuiShell::~JuiShell() {
    destroying = true;
    frameSchedule.cancel(caption);
    detachAccessibility();
    jge_texture_destroy(artwork);
    jui_painter_destroy(painter);
    jge_surface_destroy(surface);
    if (window) DestroyWindow(window);
    if (device) jge_device_release(device);
}
int JuiShell::notify(uint32_t event) noexcept {
    if (destroying || !desc.event || notifying) return event == JUI_SHELL_CLOSE_REQUEST;
    notifying = true;
    const int result = desc.event(desc.state, event);
    notifying = false;
    return result;
}
void JuiShell::invalidate() noexcept {
    captionDirty = true;
    if (!jui::geometry::enlist(caption)) frameSchedule.invalidate(caption);
}
void JuiShell::restoreFocus() noexcept {
    // The host itself is not an editor/control. Retain the last native child,
    // with an explicit default for content that has not received focus yet.
    auto target=lastFocus;
    if(!IsWindow(target)||!IsChild(window,target))target=focusTarget;
    if(IsWindow(target)&&IsChild(window,target)&&IsWindowEnabled(target)&&IsWindowVisible(target))SetFocus(target);
}
void JuiShell::layout() noexcept {
    // Minimize reports a zero client extent. Keep the last usable layout and
    // swapchain rather than collapsing embedded content and its focus state.
    if (IsIconic(window)) {
        frameSchedule.cancel(caption);
        return;
    }
    RECT r{}; GetClientRect(window, &r);
    width = uint32_t(std::max(0L, r.right)); height = uint32_t(std::max(0L, r.bottom));
    dpi = GetDpiForWindow(window);
    captionHeight = std::min(height, uint32_t(std::ceil(desc.caption_height * dpi / 96.f)));
    if (caption) SetWindowPos(caption, HWND_TOP, 0, 0, int(width), int(captionHeight), SWP_NOACTIVATE);
    if (surface) {
        captionPrepared = false;
        if (!width || !captionHeight)
            frameSchedule.cancel(caption);
        graphicsStatus = jge_surface_resize(surface, width, captionHeight);
    }
    notify(JUI_SHELL_LAYOUT);
    invalidate();
}

JgeStatus jui_shell_create(const JuiShellDesc *desc, JuiShell **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!desc || desc->size < sizeof *desc || desc->abi_version != JUI_ABI_VERSION || !desc->title ||
        !desc->width || !desc->height || desc->width > 32768 || desc->height > 32768 ||
        !desc->minimum_width || !desc->minimum_height || desc->minimum_width > desc->width ||
        desc->minimum_height > desc->height || !std::isfinite(desc->caption_height) ||
        desc->caption_height < 28 || desc->caption_height >= desc->minimum_height)
        return JGE_INVALID_ARGUMENT;
    try {
        std::unique_ptr<JuiShell> s(new JuiShell);
        s->desc = *desc;
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, desc->title, -1, nullptr, 0);
        if (length <= 0 || length > 4096) return JGE_INVALID_ARGUMENT;
        s->title.resize(size_t(length));
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, desc->title, -1, s->title.data(), length);
        s->title.pop_back(); s->desc.title = nullptr;
        const JgeDeviceDesc gpu{sizeof gpu, JGE_ABI_VERSION, JGE_BACKEND_D3D11, JGE_ADAPTER_HARDWARE};
        auto result = jge_device_create(&gpu, &s->device);
        if (result != JGE_OK) return result;
        const JuiPainterDesc painter{sizeof painter, JUI_ABI_VERSION, 64, 8};
        result = jui_painter_create(s->device, &painter, &s->painter);
        if (result != JGE_OK) return result;
        static const bool registered = registerClasses();
        if (!registered) return JGE_PLATFORM_ERROR;
        const auto dpi = GetDpiForSystem();
        // Composition-only: JUI's DirectComposition tree draws the whole window.
        s->window = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_NOREDIRECTIONBITMAP, hostClass, s->title.c_str(),
            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
            MulDiv(int(desc->width), int(dpi), 96), MulDiv(int(desc->height), int(dpi), 96),
            nullptr, nullptr, GetModuleHandleW(nullptr), s.get());
        if (!s->window) return JGE_PLATFORM_ERROR;
        s->caption = CreateWindowExW(0, captionClass, L"", WS_CHILD | WS_VISIBLE,
            0, 0, 1, 1, s->window, nullptr, GetModuleHandleW(nullptr), s.get());
        if (!s->caption) return JGE_PLATFORM_ERROR;
        const BOOL dark = TRUE; DwmSetWindowAttribute(s->window, 20, &dark, sizeof dark);
        const COLORREF border = RGB(17, 21, 24); DwmSetWindowAttribute(s->window, 35, &border, sizeof border);
        SendMessageW(s->window, WM_SETICON, ICON_BIG, LPARAM(desc->icon));
        SendMessageW(s->window, WM_SETICON, ICON_SMALL, LPARAM(desc->icon));
        s->layout();
        const JgeWin32SurfaceDesc surface{sizeof surface, JGE_ABI_VERSION, s->caption, s->width, s->captionHeight};
        result = jge_win32_surface_create(s->device, &surface, &s->surface);
        if (result != JGE_OK) return result;
        *out = s.release();
        return JGE_OK;
    } catch (...) { return JGE_OUT_OF_MEMORY; }
}
JgeStatus jui_shell_destroy(JuiShell *s) {
    if (!s) return JGE_OK;
    const auto status = jui::shell::ownerStatus(s);
    if (status != JGE_OK) return status;
    if (s->notifying) return JGE_INVALID_ARGUMENT;
    delete s; return JGE_OK;
}
void *jui_shell_hwnd(const JuiShell *s) { return jui::shell::ownerStatus(s) == JGE_OK ? s->window : nullptr; }
JgeStatus jui_shell_info(const JuiShell *s, JuiShellInfo *out) {
    if (!out || out->size < sizeof *out || out->abi_version != JUI_ABI_VERSION) return JGE_INVALID_ARGUMENT;
    const auto status = jui::shell::ownerStatus(s);
    if (status != JGE_OK) return status;
    *out = {sizeof *out, JUI_ABI_VERSION, s->width, s->height, s->captionHeight, s->dpi,
        IsWindowVisible(s->window), IsZoomed(s->window), IsIconic(s->window), s->graphicsStatus, s->presentedFrames};
    return JGE_OK;
}
JgeStatus jui_shell_show(JuiShell *s, uint32_t state) {
    const auto status = jui::shell::ownerStatus(s);
    if (status != JGE_OK) return status;
    if (!s->window || state > JUI_SHELL_HIDDEN) return JGE_INVALID_ARGUMENT;
    if (state != JUI_SHELL_HIDDEN) s->closing = false;
    const int modes[]{SW_SHOWNORMAL, SW_SHOWMAXIMIZED, SW_MINIMIZE, SW_HIDE};
    ShowWindow(s->window, modes[state]); s->invalidate(); UpdateWindow(s->caption); return JGE_OK;
}
JgeStatus jui_shell_activate(JuiShell *s) {
    const auto status = jui::shell::ownerStatus(s);
    if (status != JGE_OK) return status;
    if (!s->window) return JGE_INVALID_ARGUMENT;
    if (IsIconic(s->window)) ShowWindow(s->window, SW_RESTORE);
    SetForegroundWindow(s->window);
    if(GetForegroundWindow()==s->window)s->restoreFocus();
    return JGE_OK;
}
JgeStatus jui_shell_focus(JuiShell *s,void *child) {
    const auto status=jui::shell::ownerStatus(s);
    if(status!=JGE_OK)return status;
    const auto target=static_cast<HWND>(child);
    if(target&&(!IsChild(s->window,target)||GetWindowThreadProcessId(target,nullptr)!=s->owner))return JGE_INVALID_ARGUMENT;
    s->focusTarget=target;s->lastFocus=nullptr;
    if(target&&GetForegroundWindow()==s->window)s->restoreFocus();
    return JGE_OK;
}
JgeStatus jui_shell_close(JuiShell *s) {
    const auto status = jui::shell::ownerStatus(s);
    if (status == JGE_OK && s->window) PostMessageW(s->window, WM_CLOSE, 0, 0);
    return status;
}
JgeStatus jui_shell_enable(JuiShell *s, int enabled) {
    const auto status = jui::shell::ownerStatus(s);
    if (status == JGE_OK) { EnableWindow(s->window, enabled != 0); s->invalidate(); }
    return status;
}
JgeStatus jui_shell_artwork(JuiShell *s, const void *pixels, uint32_t width, uint32_t height,
                           uint32_t rowBytes, float dipWidth, float dipHeight) {
    const auto status = jui::shell::ownerStatus(s);
    if (status != JGE_OK) return status;
    if (!pixels) {
        jge_texture_destroy(s->artwork); s->artwork = nullptr; s->invalidate(); return JGE_OK;
    }
    if (!width || !height || !std::isfinite(dipWidth) || !std::isfinite(dipHeight) ||
        dipWidth <= 0 || dipHeight <= 0 || uint64_t(rowBytes) < uint64_t(width) * 4) return JGE_INVALID_ARGUMENT;
    const JgeTextureDesc desc{sizeof desc, JGE_ABI_VERSION, width, height, JGE_TEXTURE_BGRA8_UNORM};
    JgeTexture *texture = nullptr;
    auto result = jge_texture_create(s->device, &desc, &texture);
    if (result != JGE_OK) return result;
    result = jge_texture_write(texture, {0, 0, width, height}, pixels, size_t(rowBytes) * height, rowBytes);
    if (result == JGE_OK) {
        std::swap(texture, s->artwork); s->artWidth = dipWidth; s->artHeight = dipHeight; s->invalidate();
    }
    jge_texture_destroy(texture); return result;
}
