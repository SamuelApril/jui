#include "Canvas.h"
#include "frames/FramePerf.h"
#include "frames/GeometryFrame.h"
#include "backends/d3d11/FrameWait.h"
#include <algorithm>
#include <cmath>
#include <commctrl.h>
#include <cstring>
#include <new>
#include <utility>

namespace {
constexpr UINT viewPost = WM_APP + 0x91;
constexpr uint32_t initialQuads = 2048, maxQuads = 65536;

// Only managed canvases carry this state. A view records into the same
// window that receives its input, with one swapchain and one frame schedule.
struct CanvasView final : JuiCanvas {
    explicit CanvasView(const JuiCanvasViewDesc &value) : host(value) {
        managed = true;
        interactive = host.interactive;
        frame = [](void *state) { static_cast<CanvasView *>(state)->drawFrame(); };
        frameState = this;
    }
    JuiCanvasViewDesc host;
    JuiPainter *painter = nullptr;
    JuiTextRenderParams text{};
    uint32_t width = 0, height = 0, targetWidth = 0, targetHeight = 0, capacity = initialQuads;
    double scale = 1;
    uint64_t frames = 0;
    uint64_t requestedGeneration = 0, preparedGeneration = 0, presentedGeneration = 0;
    JgeStatus status = JGE_OK;
    bool shown = false, dirty = true, prepared = false, recording = false, discard = false, lcd = false;
    // Resize failure can leave the recorded dimensions intact but no target.
    bool targetValid = false, recoveringTarget = false;
    bool targetRetryIssued = false, targetFailureReported = false;
    bool deviceRecoveryIssued = false, retiringDevice = false;
    bool externallyPresented = false;
    // False until the current swapchain presents. Until then WM_ERASEBKGND
    // fills with the clear color, so a new or re-shown view never flashes
    // the system background (white) for a frame.
    bool surfacePresented = false;
    HWND environmentWindow = nullptr;

    // Most setting changes are broadcast to top-level windows. Listen there
    // while this canvas is mounted, including when the root belongs to a host.
    static LRESULT CALLBACK environmentMessage(HWND hwnd, UINT message, WPARAM word,
                                               LPARAM param, UINT_PTR id, DWORD_PTR state) {
        auto &view = *reinterpret_cast<CanvasView *>(state);
        jui::CanvasDispatch lifetime(view);
        if (message == WM_NCDESTROY) {
            RemoveWindowSubclass(hwnd, environmentMessage, id);
            view.environmentWindow = nullptr;
        } else if (message == WM_SETTINGCHANGE || message == WM_THEMECHANGED ||
                   message == WM_SYSCOLORCHANGE || message == WM_DEVICECHANGE) {
            view.environmentChanged();
        }
        return DefSubclassProc(hwnd, message, word, param);
    }

    void environmentChanged() noexcept {
        try { if (host.system_changed) host.system_changed(host.state); }
        catch (...) {}
        if (hwnd) request();
    }

    void watchEnvironment(HWND root) noexcept {
        if (!host.system_changed || environmentWindow == root) return;
        const auto key = reinterpret_cast<UINT_PTR>(this);
        if (environmentWindow) RemoveWindowSubclass(environmentWindow, environmentMessage, key);
        environmentWindow = root && SetWindowSubclass(root, environmentMessage, key, key) ? root : nullptr;
    }

    void dropResources() {
        surfacePresented = false;
        jui_painter_destroy(std::exchange(painter, nullptr));
        releaseSurface();
        capacity = initialQuads;
        targetWidth = targetHeight = 0;
        targetValid = recoveringTarget = false;
        targetRetryIssued = targetFailureReported = false;
        discard = lcd = false;
    }
    void suspend() {
        schedule.cancel(hwnd);
        dirty = true;
        prepared = false;
        if (!discard) {
            discard = true;
            if ((painter || host.external_frame) && host.release) host.release(host.state);
        }
        // A draw callback may synchronously hide its owner. The borrowed
        // painter remains valid until the callback returns.
        if (!recording && !retiringDevice) dropResources();
    }
    void detached() override {
        watchEnvironment(nullptr);
        shown = false;
        suspend();
        auto callback = std::exchange(host.detached, nullptr);
        if (callback) callback(host.state);
    }
    void fail(JgeStatus failure) {
        status = failure;
        if (failure == JGE_DEVICE_LOST && !host.external_frame &&
            !deviceRecoveryIssued && !retiringDevice) {
            // Retire client GPU resources before dropping the painter and
            // surface. Canvas.cpp acquires a healthy shared device next time.
            // A release callback can hide, destroy or request this view again.
            deviceRecoveryIssued = retiringDevice = true;
            suspend();
            // Nested hide/detach must not drop the resources while release
            // is still using them. This outer call owns final retirement.
            dropResources();
            retiringDevice = false;
            if (!hwnd || retired) return;
            status = JGE_OK;
            if (!shown || !width || !height) return;
            jui::perf::event(jui::perf::Event::canvasDeviceRecovery);
            const auto wake = schedule.request(hwnd, 50);
            if (wake == JGE_OK) return;
            status = wake;
        } else {
            suspend();
        }
        if (hwnd && host.presented) host.presented(host.state, false);
    }
    JgeStatus request() {
        dirty = true;
        if (retiringDevice) return JGE_OK;
        if (!recoveringTarget && status != JGE_OK && status != JGE_OCCLUDED) return status;
        if (!shown || !hwnd || !width || !height || recording) return JGE_OK;
        // Inside a geometry frame, present with the placement that caused
        // this damage instead of on a later scheduled wake.
        if (jui::geometry::enlist(hwnd)) return JGE_OK;
        const auto queued = schedule.request(hwnd, 0);
        if (queued != JGE_OK) fail(queued);
        return queued;
    }
    void layout() {
        jui::perf::Scope timing(jui::perf::Phase::canvasLayout);
        RECT bounds{};
        if (!GetClientRect(hwnd, &bounds)) return;
        const auto dpi = GetDpiForWindow(hwnd);
        const double nextScale = (dpi ? dpi : 96) / 96.;
        if (width == uint32_t(bounds.right) && height == uint32_t(bounds.bottom) && scale == nextScale) return;
        if (width != uint32_t(bounds.right) || height != uint32_t(bounds.bottom))
            targetRetryIssued = targetFailureReported = false;
        width = uint32_t(bounds.right);
        height = uint32_t(bounds.bottom);
        scale = nextScale;
        // Zero geometry drops the target. A later nonempty size may retry a
        // previously recoverable resize even though its resources were retired.
        if (!width || !height) {
            const bool recover = recoveringTarget;
            suspend();
            if (recover && hwnd && !retired) status = JGE_OK;
        }
        if (host.geometry) host.geometry(host.state, int32_t(std::lround(width / scale)),
            int32_t(std::lround(height / scale)), scale);
        if (hwnd) request();
    }
    // End of a geometry frame: render and present now, at the new size, so
    // the compositor never shows the previous buffer in the moved rectangle.
    void geometryFrame() {
        if (recording || retiringDevice || !shown || !hwnd || !width || !height || !dirty) return;
        schedule.cancel(hwnd);
        if (!host.external_frame && ensureTarget() == JGE_OK && surface &&
            jge::d3d11::awaitFramePermit(surface, jui::geometry::permitWaitMs) != JGE_OK) {
            // The permit did not arrive in time; the ordinary wake presents.
            jui::perf::event(jui::perf::Event::geometryLate);
            request();
            return;
        }
        drawFrame();
    }
    bool message(UINT msg, WPARAM word, LPARAM, LRESULT &result) override {
        if (msg == jui::geometry::frameMessage()) { geometryFrame(); result = 0; return true; }
        switch (msg) {
        case WM_SIZE: case WM_DPICHANGED_AFTERPARENT: {
            // The new size presents before this placement returns (or with
            // the enclosing geometry frame), never a frame later.
            jui::geometry::Scope step(false);
            layout();
            return true;
        }
        case WM_DISPLAYCHANGE: case WM_SETTINGCHANGE: case WM_THEMECHANGED: case WM_DEVICECHANGE:
            environmentChanged();
            return true;
        // The compositor repositions a retained frame. Only exposure, size,
        // DPI or a changed drawing needs another presentation.
        case WM_PAINT: request(); return true;
        case WM_ERASEBKGND:
            if (host.external_frame ? !externallyPresented : !surfacePresented) {
                const auto byte = [](float value) { return uint32_t(std::lround(std::clamp(value, 0.f, 1.f) * 255)); };
                const auto clear = byte(host.clear.r) << 24 | byte(host.clear.g) << 16 |
                                   byte(host.clear.b) << 8 | byte(host.clear.a);
                result = jui_win32_fill_background(hwnd, reinterpret_cast<void *>(word), clear);
                return true;
            }
            break;
        case WM_SHOWWINDOW:
            if (word && shown) {
                watchEnvironment(GetAncestor(hwnd, GA_ROOT));
                request();
            } else if (!word && host.external_frame) {
                externallyPresented = false;
                suspend();
            }
            break;
        case viewPost: if (host.posted) host.posted(host.state, uint32_t(word)); return true;
        }
        return false;
    }

    JgeStatus record() {
        jui::perf::Scope timing(jui::perf::Phase::canvasRecord);
        if (!painter) {
            const JuiPainterDesc desc{sizeof(desc), JUI_ABI_VERSION, capacity, capacity / 2};
            const auto created = jui_painter_create(device.get(), &desc, &painter);
            if (created != JGE_OK) return created;
        }
        jui_win32_text_parameters(hwnd, &text);
        // Same rule for every canvas: an opaque background allows subpixel
        // coverage; the painter falls back per glyph for translucent ink.
        lcd = host.clear.a == 1 && jui_painter_hardware(painter) &&
            text.cleartype_level > 0 && (text.pixel_geometry == 1 || text.pixel_geometry == 2);
        jui_painter_text_parameters(painter, &text);
        jui_painter_opaque_text(painter, lcd);
        bool retiredAtlas = false;
        for (;;) {
            const auto started = jui_painter_begin(painter, targetWidth, targetHeight);
            if (started != JGE_OK) return started;
            const JuiCanvasDraw draw{painter, device.get(), targetWidth, targetHeight, scale};
            const auto result = jui::perf::measure(jui::perf::Phase::clientDraw, [&] {
                return host.draw(host.state, &draw);
            });
            if (discard || !hwnd) return JGE_OCCLUDED;
            if (result == JGE_OK) return jui::perf::measure(jui::perf::Phase::canvasSubmit, [&] {
                return jui_canvas_paint(this, painter, host.clear);
            });
            if (result != JGE_LIMIT) return result;
            JuiPainterStats stats{sizeof(stats), JUI_ABI_VERSION};
            jui_painter_stats(painter, &stats);
            if (stats.quad_count == capacity || stats.batch_count == capacity / 2) {
                if (capacity >= maxQuads) return JGE_LIMIT;
                const auto reserved = jui_painter_reserve(painter, capacity * 2, capacity);
                if (reserved != JGE_OK) return reserved;
                capacity *= 2;
            } else if (retiredAtlas) return JGE_LIMIT;
            else retiredAtlas = true;
        }
    }
    // Match the swap chain to the client size before recording.
    JgeStatus ensureTarget() {
        if (!targetValid || width != targetWidth || height != targetHeight) {
            prepared = false;
            dirty = true;
            targetValid = false;
            recoveringTarget = false;
            const auto resized = jui::perf::measure(jui::perf::Phase::canvasTarget, [&] {
                return resizeSurface(width, height);
            });
            if (resized != JGE_OK) {
                jui::perf::event(jui::perf::Event::canvasResizeError);
                recoveringTarget = resized == JGE_NOT_READY || resized == JGE_OCCLUDED ||
                    resized == JGE_LIMIT || resized == JGE_PLATFORM_ERROR;
                return resized;
            }
            targetWidth = width;
            targetHeight = height;
            targetValid = true;
            status = JGE_OK;
            recoveringTarget = false;
            targetRetryIssued = targetFailureReported = false;
        }
        return JGE_OK;
    }
    JgeStatus render() {
        if (const auto target = ensureTarget(); target != JGE_OK) return target;
        // Damage received while Present was busy supersedes the retained
        // buffer. Keep the existing schedule and frame permit; record the
        // latest view into that buffer before trying to present it again.
        if (dirty)
            prepared = false;
        if (!prepared) {
            const auto ready = jui::perf::measure(jui::perf::Phase::canvasReady, [&] { return jui_canvas_ready(this); });
            if (ready != JGE_OK) return ready;
            dirty = false;
            // Snapshot before client drawing: a reentrant request belongs to
            // the next recording, even if this buffer is presented successfully.
            const auto generation = requestedGeneration;
            const auto recorded = record();
            if (recorded != JGE_OK) { dirty = true; return recorded; }
            preparedGeneration = generation;
            prepared = true;
        }
        const auto result = jui::perf::measure(jui::perf::Phase::canvasPresent, [&] { return jui_canvas_present(this); });
        prepared = result == JGE_NOT_READY;
        return result;
    }
    void drawFrame() {
        jui::perf::Scope timing(jui::perf::Phase::canvasFrame);
        if (recording || retiringDevice || !shown || !hwnd || !width || !height || !IsWindowVisible(hwnd)) return;
        recording = true;
        if (host.external_frame) {
            dirty = false;
            try {
                host.external_frame(host.state);
                if (!discard && hwnd) externallyPresented = true;
            } catch (...) {
                status = JGE_PLATFORM_ERROR;
            }
            recording = false;
            if (discard) {
                if (host.release) host.release(host.state);
                dropResources();
            }
            if (dirty && hwnd) request();
            return;
        }
        JgeStatus result;
        try { result = render(); }
        catch (const std::bad_alloc &) { result = JGE_OUT_OF_MEMORY; }
        catch (...) { result = JGE_PLATFORM_ERROR; }
        recording = false;
        if (discard) { dropResources(); if (shown && hwnd) request(); return; }
        if (recoveringTarget) {
            status = result;
            // An invalid target cannot supply a usable frame permit. Retry
            // ordinary backpressure via the existing scheduler; give a generic
            // platform error one delayed retry per requested size.
            if (result == JGE_OCCLUDED || !shown || !hwnd ||
                !IsWindowVisible(hwnd) || IsIconic(GetAncestor(hwnd, GA_ROOT))) return;
            JgeStatus wake = JGE_OK;
            if (result == JGE_NOT_READY) {
                wake = schedule.retry(hwnd, nullptr);
            } else if (result == JGE_PLATFORM_ERROR && !targetRetryIssued) {
                targetRetryIssued = true;
                wake = schedule.request(hwnd, 50);
            } else if (!targetFailureReported) {
                // Do not leave clients waiting indefinitely for a first frame.
                // Future damage or geometry changes can still recover the view.
                targetFailureReported = true;
                if (host.presented) host.presented(host.state, false);
                return;
            }
            if (wake != JGE_OK) fail(wake);
            return;
        }
        if (result == JGE_NOT_READY) {
            jui::perf::event(jui::perf::Event::canvasBusy);
            const auto wake = schedule.retry(hwnd, surface);
            if (wake == JGE_OCCLUDED) {
                status = wake;
                prepared = false;
                dirty = true;
            } else if (wake != JGE_OK) fail(wake);
            return;
        }
        status = result;
        if (result == JGE_OCCLUDED) { prepared = false; dirty = true; return; }
        if (result != JGE_OK) { fail(result); return; }
        ++frames;
        deviceRecoveryIssued = false;
        jui::perf::event(jui::perf::Event::canvasPresentOk);
        presentedGeneration = preparedGeneration;
        surfacePresented = true;
        if (dirty && request() != JGE_OK) return;
        if (host.presented) host.presented(host.state, true);
    }
};

JgeStatus viewStatus(const JuiCanvas *canvas) {
    const auto status = jui::canvasOwner(canvas);
    if (status != JGE_OK) return status;
    return canvas->managed && !canvas->retired ? JGE_OK : JGE_INVALID_ARGUMENT;
}
}

JgeStatus jui_win32_canvas_view(void *parent, const JuiCanvasViewDesc *desc, JuiCanvas **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!desc || desc->size < offsetof(JuiCanvasViewDesc, external_frame) ||
        desc->abi_version != JUI_ABI_VERSION)
        return JGE_INVALID_ARGUMENT;
    JuiCanvasViewDesc callbacks{};
    const auto bytes = desc->size >= sizeof(callbacks) ? sizeof(callbacks) : offsetof(JuiCanvasViewDesc, external_frame);
    std::memcpy(&callbacks, desc, bytes);
    if (!!callbacks.draw == !!callbacks.external_frame) return JGE_INVALID_ARGUMENT;
    auto view = std::unique_ptr<CanvasView>(new (std::nothrow) CanvasView(callbacks));
    if (!view) return JGE_OUT_OF_MEMORY;
    const auto status = view->createWindow(parent);
    if (status == JGE_OK) {
        view->watchEnvironment(GetAncestor(view->hwnd, GA_ROOT));
        *out = view.release();
    }
    return status;
}

JgeStatus jui_canvas_view_fit(JuiCanvas *canvas) {
    const auto status = viewStatus(canvas);
    if (status != JGE_OK) return status;
    return jui_win32_fit_page(jui_win32_canvas_parent(canvas), canvas->hwnd) == JUI_OK ? JGE_OK : JGE_PLATFORM_ERROR;
}

JgeStatus jui_canvas_view_show(JuiCanvas *canvas, bool visible) {
    const auto status = viewStatus(canvas);
    if (status != JGE_OK) return status;
    auto &view = *static_cast<CanvasView *>(canvas);
    if (!view.hwnd) return JGE_INVALID_ARGUMENT;
    jui::CanvasDispatch lifetime(view);
    if (view.shown == visible) return JGE_OK;
    view.shown = visible;
    if (visible) view.status = JGE_OK;
    ShowWindow(view.hwnd, visible ? SW_SHOWNA : SW_HIDE);
    if (!view.hwnd || view.shown != visible) return JGE_OK;
    if (!visible) { view.suspend(); return JGE_OK; }
    view.layout();
    return view.request();
}

JgeStatus jui_canvas_view_request(JuiCanvas *canvas) {
    const auto status = viewStatus(canvas);
    if (status != JGE_OK) return status;
    jui::CanvasDispatch lifetime(*canvas);
    return static_cast<CanvasView *>(canvas)->request();
}

JgeStatus jui_canvas_view_request_generation(JuiCanvas *canvas, uint64_t *generation) {
    if (!generation) return JGE_INVALID_ARGUMENT;
    const auto status = viewStatus(canvas);
    if (status != JGE_OK) return status;
    auto &view = *static_cast<CanvasView *>(canvas);
    if (view.host.external_frame) return JGE_UNSUPPORTED;
    if (!view.hwnd) return JGE_INVALID_ARGUMENT;
    if (view.requestedGeneration == UINT64_MAX) return JGE_LIMIT;
    jui::CanvasDispatch lifetime(view);
    // Assign before request(), which can synchronously report a failure.
    *generation = ++view.requestedGeneration;
    return view.request();
}
JgeStatus jui_canvas_view_presented_generation(const JuiCanvas *canvas, uint64_t *generation) {
    if (!generation) return JGE_INVALID_ARGUMENT;
    const auto status = viewStatus(canvas);
    if (status != JGE_OK) return status;
    const auto &view = *static_cast<const CanvasView *>(canvas);
    if (view.host.external_frame) return JGE_UNSUPPORTED;
    *generation = view.presentedGeneration;
    return JGE_OK;
}

JgeStatus jui_canvas_view_post(JuiCanvas *canvas, uint32_t message) {
    const auto status = viewStatus(canvas);
    if (status != JGE_OK) return status;
    return canvas->hwnd && PostMessageW(canvas->hwnd, viewPost, message, 0) ? JGE_OK : JGE_PLATFORM_ERROR;
}

JgeStatus jui_canvas_view_info(const JuiCanvas *canvas, JuiCanvasInfo *out) {
    const auto status = viewStatus(canvas);
    if (status != JGE_OK) return status;
    if (!out || out->size < sizeof(*out) || out->abi_version != JUI_ABI_VERSION) return JGE_INVALID_ARGUMENT;
    const auto &view = *static_cast<const CanvasView *>(canvas);
    *out = {sizeof(*out), JUI_ABI_VERSION, view.status, view.frames, view.text,
        {sizeof(out->geometry), JUI_ABI_VERSION}, {sizeof(out->glyphs), JUI_ABI_VERSION},
        view.lcd, view.width, view.height, view.scale};
    if (view.painter) {
        jui_painter_stats(view.painter, &out->geometry);
        jui_painter_glyph_stats(view.painter, &out->glyphs);
    }
    return JGE_OK;
}
