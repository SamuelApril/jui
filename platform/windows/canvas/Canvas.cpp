#include "Canvas.h"
#include "frames/FramePerf.h"
#include "frames/GeometryFrame.h"
#include "backends/d3d11/FrameWait.h"
#include <new>
#include <utility>

namespace {
constexpr wchar_t canvasClass[] = L"Juicer.JuiCanvas";

LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM word, LPARAM param);

ATOM registerCanvas() {
    WNDCLASSEXW desc{sizeof(desc)};
    desc.style = CS_DBLCLKS;
    desc.lpfnWndProc = procedure;
    desc.hInstance = GetModuleHandleW(nullptr);
    desc.lpszClassName = canvasClass;
    return RegisterClassExW(&desc);
}

struct ReleaseDevice {
    void operator()(JgeDevice *device) const { jge_device_release(device); }
};

// Hidden/destroyed canvases release their references. The thread-local slot
// itself does not keep D3D11 or its resources alive.
thread_local std::weak_ptr<JgeDevice> sharedDevice;

JgeStatus acquireDevice(std::shared_ptr<JgeDevice> &device) {
    device = sharedDevice.lock();
    if (device && jge_device_status(device.get()) == JGE_OK) return JGE_OK;
    const JgeDeviceDesc desc{sizeof(desc), JGE_ABI_VERSION, JGE_BACKEND_D3D11, JGE_ADAPTER_AUTO};
    JgeDevice *created = nullptr;
    const auto status = jge_device_create(&desc, &created);
    if (status != JGE_OK) return status;
    device = std::shared_ptr<JgeDevice>(created, ReleaseDevice{});
    sharedDevice = device;
    return JGE_OK;
}
}

JuiCanvas::~JuiCanvas() { releaseSurface(); }

void JuiCanvas::releaseSurface() {
    schedule.cancel(hwnd);
    jge_surface_destroy(std::exchange(surface, nullptr));
    device.reset();
}

namespace {
LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM word, LPARAM param) {
    auto *canvas = reinterpret_cast<JuiCanvas *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        canvas = static_cast<JuiCanvas *>(reinterpret_cast<const CREATESTRUCTW *>(param)->lpCreateParams);
        canvas->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(canvas));
    }
    if (!canvas) return DefWindowProcW(hwnd, msg, word, param);
    jui::CanvasDispatch lifetime(*canvas);
    if (msg == jui::geometry::frameMessage() && !canvas->managed) {
        // A raw canvas enlisted by jui_canvas_queue_frame inside a geometry
        // frame: run its frame callback now, with the frame permit in hand.
        canvas->schedule.cancel(hwnd);
        if (!canvas->frame) return 0;
        if (canvas->surface &&
            jge::d3d11::awaitFramePermit(canvas->surface, jui::geometry::permitWaitMs) == JGE_NOT_READY) {
            jui::perf::event(jui::perf::Event::geometryLate);
            canvas->schedule.request(hwnd, 0);
            return 0;
        }
        canvas->frame(canvas->frameState);
        return 0;
    }
    switch (msg) {
    case WM_NCDESTROY:
        canvas->schedule.cancel(hwnd);
        canvas->hwnd = nullptr;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        canvas->detached();
        break;
    case jui::FrameSchedule::message:
    case WM_TIMER:
        if (canvas->schedule.dispatch(hwnd, msg, word) && canvas->frame)
            canvas->frame(canvas->frameState);
        return 0;
    case WM_SHOWWINDOW:
        if (!word) canvas->schedule.cancel(hwnd);
        break;
    case WM_NCHITTEST: if (!canvas->interactive) return HTTRANSPARENT; break;
    case WM_MOUSEACTIVATE: if (!canvas->interactive) return MA_NOACTIVATE; break;
    case WM_GETDLGCODE: if (canvas->interactive) return DLGC_WANTALLKEYS | DLGC_WANTCHARS; break;
    case WM_ERASEBKGND: {
        LRESULT filled = 0;
        if (canvas->message(msg, word, param, filled)) return filled;
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(hwnd, &paint);
        EndPaint(hwnd, &paint);
        if (canvas->schedule.resumePaint() && canvas->frame) {
            canvas->frame(canvas->frameState);
            return 0;
        }
        break;
    }
    }
    LRESULT result = 0;
    if (canvas->hwnd && canvas->message(msg, word, param, result)) return result;
    return msg == WM_PAINT ? 0 : DefWindowProcW(hwnd, msg, word, param);
}

JgeStatus initSurface(JuiCanvas &canvas) {
    if (canvas.surface) return JGE_OK;
    try {
        const auto acquired = acquireDevice(canvas.device);
        if (acquired != JGE_OK) return acquired;
        const JgeWin32SurfaceDesc desc{sizeof(desc), JGE_ABI_VERSION, canvas.hwnd, 0, 0};
        return jge_win32_surface_create(canvas.device.get(), &desc, &canvas.surface);
    } catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
}
}

JgeStatus JuiCanvas::createWindow(void *parent) {
    if (!parent || GetWindowThreadProcessId(static_cast<HWND>(parent), nullptr) != owner)
        return JGE_INVALID_ARGUMENT;
    static const auto registered = registerCanvas();
    if (!registered) return JGE_PLATFORM_ERROR;
    const DWORD style = WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | (interactive ? WS_TABSTOP : 0);
    const DWORD exStyle = WS_EX_NOPARENTNOTIFY | (interactive ? 0 : WS_EX_NOACTIVATE);
    return CreateWindowExW(exStyle, canvasClass, L"", style, 0, 0, 0, 0,
        static_cast<HWND>(parent), nullptr, GetModuleHandleW(nullptr), this) ? JGE_OK : JGE_PLATFORM_ERROR;
}

JgeStatus jui_win32_canvas_create(void *parent, JuiCanvas **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    auto canvas = std::unique_ptr<JuiCanvas>(new (std::nothrow) JuiCanvas);
    if (!canvas) return JGE_OUT_OF_MEMORY;
    const auto status = canvas->createWindow(parent);
    if (status == JGE_OK) *out = canvas.release();
    return status;
}

void *jui_win32_canvas_window(const JuiCanvas *canvas) {
    return jui::canvasOwner(canvas) == JGE_OK ? canvas->hwnd : nullptr;
}

void *jui_win32_canvas_parent(const JuiCanvas *canvas) {
    const auto window = static_cast<HWND>(jui_win32_canvas_window(canvas));
    return window ? GetAncestor(window, GA_PARENT) : nullptr;
}

void *jui_win32_canvas_root(const JuiCanvas *canvas) {
    const auto window = static_cast<HWND>(jui_win32_canvas_window(canvas));
    return window ? GetAncestor(window, GA_ROOT) : nullptr;
}

JgeStatus jui_canvas_destroy(JuiCanvas *canvas) {
    if (!canvas) return JGE_OK;
    const auto status = jui::canvasOwner(canvas);
    if (status != JGE_OK || canvas->retired) return status;
    jui::CanvasDispatch lifetime(*canvas);
    canvas->retired = true;
    if (canvas->hwnd) DestroyWindow(canvas->hwnd);
    return JGE_OK;
}

JgeStatus jui_canvas_queue_frame(JuiCanvas *canvas, JuiCanvasFrame frame, void *state, uint32_t delay_ms) {
    const auto status = jui::canvasOwner(canvas);
    if (status != JGE_OK) return status;
    if (!frame || !canvas->hwnd) return JGE_INVALID_ARGUMENT;
    // Inside a geometry frame an immediate request presents when the frame ends.
    if (!(delay_ms == 0 && IsWindowVisible(canvas->hwnd) && jui::geometry::enlist(canvas->hwnd)))
        if (const auto queued = canvas->schedule.request(canvas->hwnd, delay_ms); queued != JGE_OK)
            return queued;
    canvas->frame = frame;
    canvas->frameState = state;
    return JGE_OK;
}

JgeStatus jui_canvas_retry_frame(JuiCanvas *canvas) {
    const auto status = jui::canvasOwner(canvas);
    if (status != JGE_OK) return status;
    if (!canvas->frame || !canvas->hwnd) return JGE_INVALID_ARGUMENT;
    return canvas->schedule.retry(canvas->hwnd, canvas->surface);
}

JgeDevice *jui_canvas_device(const JuiCanvas *canvas) {
    return jui::canvasOwner(canvas) == JGE_OK ? canvas->device.get() : nullptr;
}

JgeStatus JuiCanvas::resizeSurface(uint32_t width, uint32_t height) {
    if (width && height) {
        const auto initialized = initSurface(*this);
        if (initialized != JGE_OK) return initialized;
    } else {
        schedule.cancel(hwnd);
        if (!surface) return JGE_OK;
    }
    return jge_surface_resize(surface, width, height);
}

JgeStatus jui_canvas_resize(JuiCanvas *canvas, uint32_t width, uint32_t height) {
    const auto status = jui::canvasOwner(canvas);
    if (status != JGE_OK) return status;
    if (!canvas->hwnd || canvas->managed) return JGE_INVALID_ARGUMENT;
    const auto resized = canvas->resizeSurface(width, height);
    if (resized != JGE_OK) return resized;
    if (width && height) {
        if (!SetWindowPos(canvas->hwnd, nullptr, 0, 0, int(width), int(height),
                          SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW))
            return JGE_PLATFORM_ERROR;
    } else {
        ShowWindow(canvas->hwnd, SW_HIDE);
    }
    return JGE_OK;
}

JgeStatus jui_canvas_ready(JuiCanvas *canvas) {
    const auto status = jui::canvasOwner(canvas);
    if (status != JGE_OK) return status;
    return canvas->surface ? jge_surface_ready(canvas->surface, canvas->device.get()) : JGE_NOT_READY;
}

JgeStatus jui_canvas_render(JuiCanvas *canvas, const JgeRenderPass *pass) {
    const auto status = jui::canvasOwner(canvas);
    if (status != JGE_OK) return status;
    return canvas->surface ? jge_surface_render(canvas->surface, pass) : JGE_NOT_READY;
}

JgeStatus jui_canvas_paint(JuiCanvas *canvas, JuiPainter *painter, JgeColor clear) {
    const auto status = jui::canvasOwner(canvas);
    if (status != JGE_OK) return status;
    return canvas->surface ? jui_painter_surface(painter, canvas->surface, clear) : JGE_NOT_READY;
}

JgeStatus jui_canvas_present(JuiCanvas *canvas) {
    const auto status = jui::canvasOwner(canvas);
    if (status != JGE_OK) return status;
    return canvas->surface ? jge_surface_present(canvas->surface) : JGE_NOT_READY;
}
