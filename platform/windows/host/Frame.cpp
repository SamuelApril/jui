// Presenter frames, reparenting and window icons. A frame is a borderless
// top-level window that JUI does not draw into: an external presenter such as
// the JME device stage subclasses it and owns its pixels, while the host gets
// close and context-menu requests. Reparenting moves a mounted view between
// hosts (a docked pane and its detached window) without rebuilding it.
#include <jui.h>
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <ole2.h>
#include <algorithm>
#include <cstring>
#include <new>
#include <string>

namespace {
constexpr wchar_t frameClass[] = L"JuicerNativeFrame";
constexpr wchar_t iconProperty[] = L"JuicerNativeIcon";

struct Frame {
    void (*close)(void *) = nullptr;
    void (*contextMenu)(void *, int32_t, int32_t) = nullptr;
    void *state = nullptr;
};

LRESULT CALLBACK frameProcedure(HWND hwnd, UINT message, WPARAM word, LPARAM parameter) {
    auto *frame = reinterpret_cast<Frame *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (message) {
    case WM_NCCREATE:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          LONG_PTR(reinterpret_cast<CREATESTRUCTW *>(parameter)->lpCreateParams));
        break;
    case WM_CLOSE:
        // The host decides; it destroys the frame when it is done with it.
        if (frame && frame->close) frame->close(frame->state);
        return 0;
    case WM_CONTEXTMENU:
        if (frame && frame->contextMenu) {
            frame->contextMenu(frame->state, GET_X_LPARAM(parameter), GET_Y_LPARAM(parameter));
            return 0;
        }
        break;
    case WM_ERASEBKGND:
        return 1; // The presenter paints the whole client.
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        delete frame;
        if (const auto icon = static_cast<HICON>(RemovePropW(hwnd, iconProperty))) DestroyIcon(icon);
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd, message, word, parameter);
}

bool registerFrame() noexcept {
    static const ATOM atom = [] {
        WNDCLASSEXW desc{sizeof(desc)};
        desc.style = CS_DBLCLKS;
        desc.lpfnWndProc = frameProcedure;
        desc.hInstance = GetModuleHandleW(nullptr);
        desc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        desc.lpszClassName = frameClass;
        return RegisterClassExW(&desc);
    }();
    return atom != 0;
}

std::wstring wide(const char *utf8) {
    if (!utf8 || !*utf8) return {};
    const int count = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    std::wstring out(size_t(count > 0 ? count : 1), L'\0');
    if (count > 0) MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out.data(), count);
    out.resize(wcslen(out.c_str()));
    return out;
}

bool ownedHere(HWND hwnd) noexcept { return hwnd && GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId(); }
} // namespace

int jui_win32_frame_create(const JuiWin32Frame *desc, void **out) {
    if (!out) return JUI_INVALID_VIEW;
    *out = nullptr;
    if (!desc || desc->size < sizeof(JuiWin32Frame) || desc->abi_version != JUI_ABI_VERSION ||
        (desc->owner && !ownedHere(static_cast<HWND>(desc->owner))) || !registerFrame())
        return JUI_INVALID_VIEW;
    auto *frame = new (std::nothrow) Frame{desc->close, desc->context_menu, desc->state};
    if (!frame) return JUI_PLATFORM_ERROR;
    // Composition-only, like every JUI top-level window (Composition.h).
    const DWORD extended = WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP | ((desc->flags & JUI_FRAME_TOPMOST) ? WS_EX_TOPMOST : 0);
    const auto title = wide(desc->title);
    const auto hwnd = CreateWindowExW(extended, frameClass, title.c_str(), WS_POPUP | WS_CLIPCHILDREN,
                                      CW_USEDEFAULT, CW_USEDEFAULT, 320, 240,
                                      static_cast<HWND>(desc->owner), nullptr, GetModuleHandleW(nullptr), frame);
    if (!hwnd) {
        delete frame;
        return JUI_PLATFORM_ERROR;
    }
    *out = hwnd;
    return JUI_OK;
}

void jui_win32_frame_destroy(void *frame) {
    const auto hwnd = static_cast<HWND>(frame);
    if (ownedHere(hwnd) && IsWindow(hwnd)) DestroyWindow(hwnd);
}

int jui_win32_frame_show(void *frame, bool visible) {
    const auto hwnd = static_cast<HWND>(frame);
    if (!ownedHere(hwnd)) return JUI_INVALID_VIEW;
    ShowWindow(hwnd, visible ? SW_SHOW : SW_HIDE);
    if (visible) SetForegroundWindow(hwnd);
    return JUI_OK;
}

int jui_win32_frame_title(void *frame, const char *utf8) {
    const auto hwnd = static_cast<HWND>(frame);
    if (!ownedHere(hwnd)) return JUI_INVALID_VIEW;
    return SetWindowTextW(hwnd, wide(utf8).c_str()) ? JUI_OK : JUI_PLATFORM_ERROR;
}

int jui_win32_frame_position(void *frame, int32_t *x, int32_t *y) {
    const auto hwnd = static_cast<HWND>(frame);
    RECT bounds{};
    if (!x || !y || !ownedHere(hwnd) || !GetWindowRect(hwnd, &bounds)) return JUI_INVALID_VIEW;
    *x = bounds.left;
    *y = bounds.top;
    return JUI_OK;
}

int jui_win32_frame_move(void *frame, int32_t x, int32_t y) {
    const auto hwnd = static_cast<HWND>(frame);
    if (!ownedHere(hwnd)) return JUI_INVALID_VIEW;
    // Keep at least a corner on a monitor if the saved one is gone.
    RECT bounds{};
    GetWindowRect(hwnd, &bounds);
    RECT target{x, y, x + (bounds.right - bounds.left), y + (bounds.bottom - bounds.top)};
    MONITORINFO info{sizeof(info)};
    if (GetMonitorInfoW(MonitorFromRect(&target, MONITOR_DEFAULTTONEAREST), &info)) {
        const auto &work = info.rcWork;
        if (x > work.right - 40 || x + 40 < work.left) x = work.left + 40;
        if (y > work.bottom - 40 || y < work.top) y = work.top + 40;
    }
    return SetWindowPos(hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE)
        ? JUI_OK : JUI_PLATFORM_ERROR;
}

int jui_win32_reparent(JuiWindow *view, void *parent) {
    const auto child = static_cast<HWND>(jui_win32_hwnd(view)), host = static_cast<HWND>(parent);
    if (!child || !ownedHere(host) || !(GetWindowLongPtrW(child, GWL_STYLE) & WS_CHILD)) return JUI_INVALID_VIEW;
    if (GetAncestor(child, GA_PARENT) != host && !SetParent(child, host)) return JUI_PLATFORM_ERROR;
    return jui_win32_fit(view);
}

int jui_win32_window_icon(void *window, const void *bgra, uint32_t width, uint32_t height) {
    const auto hwnd = static_cast<HWND>(window);
    if (!ownedHere(hwnd) || (bgra && (!width || !height || width > 256 || height > 256))) return JUI_INVALID_VIEW;
    HICON icon = nullptr;
    if (bgra) {
        BITMAPV5HEADER header{};
        header.bV5Size = sizeof(header);
        header.bV5Width = LONG(width);
        header.bV5Height = -LONG(height);
        header.bV5Planes = 1;
        header.bV5BitCount = 32;
        header.bV5Compression = BI_BITFIELDS;
        header.bV5RedMask = 0x00ff0000;
        header.bV5GreenMask = 0x0000ff00;
        header.bV5BlueMask = 0x000000ff;
        header.bV5AlphaMask = 0xff000000;
        void *bits = nullptr;
        const auto screen = GetDC(nullptr);
        const auto color = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO *>(&header), DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, screen);
        const auto mask = CreateBitmap(int(width), int(height), 1, 1, nullptr);
        if (color && bits && mask) {
            // Icons take straight alpha; the input is premultiplied.
            const auto *in = static_cast<const uint8_t *>(bgra);
            auto *pixels = static_cast<uint8_t *>(bits);
            for (size_t i = 0; i < size_t(width) * height; ++i) {
                const auto a = in[i * 4 + 3];
                for (int c = 0; c < 3; ++c) pixels[i * 4 + c] = a ? uint8_t(std::min(255, in[i * 4 + c] * 255 / a)) : 0;
                pixels[i * 4 + 3] = a;
            }
            ICONINFO info{TRUE, 0, 0, mask, color};
            icon = CreateIconIndirect(&info);
        }
        if (color) DeleteObject(color);
        if (mask) DeleteObject(mask);
        if (!icon) return JUI_PLATFORM_ERROR;
    }
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, LPARAM(icon));
    SendMessageW(hwnd, WM_SETICON, ICON_BIG, LPARAM(icon));
    // One icon per window: the previous one is released, the last one with
    // the window (frames) or when the host clears it.
    const auto previous = static_cast<HICON>(RemovePropW(hwnd, iconProperty));
    if (icon) SetPropW(hwnd, iconProperty, icon);
    if (previous) DestroyIcon(previous);
    return JUI_OK;
}

// ---- Application loop ------------------------------------------------------
// A host that owns several JUI windows (the Juicer shell) runs this loop
// instead of jui_run. The filter sees each message before dispatch, which is
// where application-wide shortcuts are decoded.
int jui_win32_application_init(void) {
    // A documented process choice made earlier (a manifest) takes precedence.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // Drag and drop and the clipboard need an OLE apartment on the UI thread.
    const auto result = OleInitialize(nullptr);
    return SUCCEEDED(result) ? JUI_OK : JUI_PLATFORM_ERROR;
}

int jui_win32_message_loop(JuiMessageFilter filter, void *state) {
    MSG message{};
    int received;
    while ((received = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (filter) {
            const JuiWin32Message view{message.hwnd, message.message, message.wParam, message.lParam};
            if (filter(state, &view)) continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return received < 0 ? JUI_PLATFORM_ERROR : int(message.wParam);
}

void jui_win32_quit(int code) { PostQuitMessage(code); }

int jui_win32_capture_bmp(void *window, const char *utf8_path) {
    const auto hwnd = static_cast<HWND>(window);
    if (!ownedHere(hwnd) || !utf8_path) return JUI_INVALID_VIEW;
    // Composed desktop pixels: a parent DC would clip out native children.
    DwmFlush();
    RECT area{};
    GetClientRect(hwnd, &area);
    const int width = area.right, height = area.bottom;
    if (width <= 0 || height <= 0) return JUI_INVALID_VIEW;
    POINT origin{};
    ClientToScreen(hwnd, &origin);
    const auto desktop = GetDC(nullptr);
    const auto memory = CreateCompatibleDC(desktop);
    const auto bitmap = CreateCompatibleBitmap(desktop, width, height);
    std::string pixels(size_t(width) * height * 4, '\0');
    bool copied = false;
    if (desktop && memory && bitmap) {
        const auto previous = SelectObject(memory, bitmap);
        copied = BitBlt(memory, 0, 0, width, height, desktop, origin.x, origin.y, SRCCOPY | CAPTUREBLT) != FALSE;
        SelectObject(memory, previous);
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        copied = copied && GetDIBits(memory, bitmap, 0, UINT(height), pixels.data(), &info, DIB_RGB_COLORS) == height;
    }
    if (bitmap) DeleteObject(bitmap);
    if (memory) DeleteDC(memory);
    if (desktop) ReleaseDC(nullptr, desktop);
    if (!copied) return JUI_PLATFORM_ERROR;
    BITMAPFILEHEADER file{};
    BITMAPINFOHEADER header{sizeof(header), width, -height, 1, 32, BI_RGB, DWORD(pixels.size()), 0, 0, 0, 0};
    file.bfType = 0x4d42;
    file.bfOffBits = sizeof(file) + sizeof(header);
    file.bfSize = DWORD(file.bfOffBits + pixels.size());
    std::string bytes(reinterpret_cast<const char *>(&file), sizeof(file));
    bytes.append(reinterpret_cast<const char *>(&header), sizeof(header));
    bytes += pixels;
    const auto error = jui::filesystem::writeFileAtomic(jui::filesystem::widePath(utf8_path), bytes);
    return error ? JUI_PLATFORM_ERROR : JUI_OK;
}
