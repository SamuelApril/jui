#include "Window.h"
#include <cstdio>
#include "frames/FramePerf.h"
#include "frames/GeometryFrame.h"
#include "backends/d3d11/FrameWait.h"
#include "ChildPlacement.h"
#include "controls/ListAccessibility.h"
#include "layout/core/Tabs.h"
#include "controls/Choice.h"
#include "layout/Layout.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <dwmapi.h>
#include <commctrl.h>

JuiTextRenderParams jui::monitorText(HWND window) noexcept {
    JuiTextRenderParams text{};
    if (jui_win32_text_parameters(window, &text) != JGE_OK) text = {};
    return text;
}
namespace jui { WindowBackdrop requestedBackdrop(const JuiWindow &window) noexcept;
                float requestedLiquidRadius(const JuiWindow &window) noexcept; }

using jui::none;
using jui::monitorText;

namespace {
constexpr wchar_t windowClass[] = L"Juicer.NativeUI";

// A thread owns its JGE device and graphics pipeline. The last window on
// that thread releases them, even in a host that repeatedly opens a preview.
thread_local std::weak_ptr<jui::Graphics> sharedGraphics;

// Never replace resources inside an object still borrowed by other scenes.
// Affected windows migrate to the next healthy shared generation on demand.
JgeStatus acquireGraphics(std::shared_ptr<jui::Graphics> &out) {
    auto candidate = sharedGraphics.lock();
    if (!candidate || jge_device_status(candidate->device) != JGE_OK) {
        candidate = std::make_shared<jui::Graphics>();
        if (const auto result = candidate->open(); result != JGE_OK) return result;
        sharedGraphics = candidate;
    }
    out = std::move(candidate);
    return JGE_OK;
}
thread_local HWND callbackWindow;

class CallbackWindow {
    HWND previous_ = callbackWindow;
public:
    explicit CallbackWindow(HWND hwnd) noexcept { callbackWindow = hwnd; }
    ~CallbackWindow() { callbackWindow = previous_; }
};

bool toWide(const char *title, std::wstring &out) {
    if (!title)
        return false;
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, title, -1, nullptr, 0);
    if (length <= 0 || length > int(jui::maxLabel))
        return false;
    out.resize(size_t(length));
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, title, -1, out.data(), length) != 0;
}

int windowStatus(JgeStatus status) noexcept {
    if (status == JGE_OK)
        return JUI_OK;
    if (status == JGE_INVALID_ARGUMENT || status == JGE_LIMIT)
        return JUI_INVALID_VIEW;
    if (status == JGE_UNSUPPORTED || status == JGE_DEVICE_LOST)
        return JUI_GPU_UNAVAILABLE;
    return JUI_PLATFORM_ERROR;
}

ATOM registerWindow() noexcept {
    WNDCLASSEXW desc{sizeof(desc)};
    desc.style = CS_DBLCLKS;
    desc.lpfnWndProc = JuiWindow::procedure;
    desc.hInstance = GetModuleHandleW(nullptr);
    desc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    desc.lpszClassName = windowClass;
    return RegisterClassExW(&desc);
}

int pixels(float dip, UINT dpi) noexcept { return int(std::ceil(dip * float(dpi) / 96.f)); }
bool onOwner(const JuiWindow *window) noexcept {
    return window && window->owner == GetCurrentThreadId();
}

bool clientOnScreen(HWND owner, RECT &bounds) noexcept {
    if (!GetClientRect(owner, &bounds)) return false;
    POINT origin{};
    if (!ClientToScreen(owner, &origin)) return false;
    OffsetRect(&bounds, origin.x, origin.y);
    return bounds.right > bounds.left && bounds.bottom > bounds.top;
}

LRESULT CALLBACK overlayOwnerMessage(HWND hwnd, UINT msg, WPARAM word, LPARAM param,
                                    UINT_PTR key, DWORD_PTR data) {
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, overlayOwnerMessage, key);
    if (msg == WM_WINDOWPOSCHANGED)
        reinterpret_cast<JuiWindow *>(data)->fitOwnerOverlay();
    return DefSubclassProc(hwnd, msg, word, param);
}
}

JuiWindow::~JuiWindow() {
    windowEvent = nullptr; // Explicit owner destruction is not a user close.
    if ((overlayScrim || ownerDialog) && IsWindow(topOwner))
        RemoveWindowSubclass(topOwner, overlayOwnerMessage, reinterpret_cast<UINT_PTR>(this));
    restoreModal();
    choicePopup.reset();
    jui_tooltip_destroy(std::exchange(tooltip, nullptr));
    styles.reset(); // Stop the worker before the destination HWND can disappear.
    yieldActivation();
    if (handle)
        DestroyWindow(handle);
}

bool JuiWindow::dialogBounds(RECT &out) const noexcept {
    RECT client{};
    if (!topOwner || !clientOnScreen(topOwner, client)) return false;
    // The declared opening size (jui_window_size), else the measured content,
    // never below the requested minimum and never past the owner's client.
    const auto dpi = GetDpiForWindow(topOwner);
    auto size = view.opening.width ? view.opening : preferred;
    // A liquid slab's shadow margin surrounds the declared size; the measured
    // size already includes it.
    if (view.opening.width && scene) {
        size.width += 2 * scene->liquidMargin();
        size.height += 2 * scene->liquidMargin();
    }
    const LONG margin = MulDiv(16, int(dpi), 96);
    const LONG roomX = std::max(1L, client.right - client.left - 2 * margin);
    const LONG roomY = std::max(1L, client.bottom - client.top - 2 * margin);
    const LONG w = std::min(roomX, LONG(pixels(std::max({180.f, size.width, minimum.width}), dpi)));
    const LONG h = std::min(roomY, LONG(pixels(std::max({120.f, size.height, minimum.height}), dpi)));
    // Centered, then moved by the user's drag, kept inside the owner.
    const LONG cx = client.left + (client.right - client.left - w) / 2;
    const LONG cy = client.top + (client.bottom - client.top - h) / 2;
    const LONG x = std::clamp(cx + dialogOffset.x, client.left, std::max(client.left, client.right - w));
    const LONG y = std::clamp(cy + dialogOffset.y, client.top, std::max(client.top, client.bottom - h));
    out = {x, y, x + w, y + h};
    return true;
}

// Drag a liquid dialog by its glass. The pointer is captured and the window
// follows it; on release the position is kept relative to the centered one,
// so the dialog stays there when the owner moves or resizes.
void JuiWindow::beginDialogMove() noexcept {
    RECT now{};
    if (!GetCursorPos(&moveGrab) || !GetWindowRect(handle, &now)) return;
    moveOrigin = {now.left, now.top};
    movingDialog = true;
    SetCapture(handle);
}

void JuiWindow::moveDialog() noexcept {
    POINT at{};
    if (!movingDialog || !GetCursorPos(&at)) return;
    SetWindowPos(handle, nullptr, moveOrigin.x + at.x - moveGrab.x, moveOrigin.y + at.y - moveGrab.y, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void JuiWindow::endDialogMove() noexcept {
    if (!movingDialog) return;
    movingDialog = false;
    if (GetCapture() == handle) ReleaseCapture();
    const POINT before = dialogOffset;
    dialogOffset = {};
    RECT centered{}, now{};
    if (dialogBounds(centered) && GetWindowRect(handle, &now))
        dialogOffset = {now.left - centered.left, now.top - centered.top};
    else
        dialogOffset = before;
    fitOwnerOverlay();   // Keeps it inside the owner.
}

void JuiWindow::fitOwnerOverlay() noexcept {
    RECT bounds{}, current{};
    if (!handle || IsIconic(topOwner) ||
        !(ownerDialog ? dialogBounds(bounds) : clientOnScreen(topOwner, bounds)) ||
        !GetWindowRect(handle, &current) || EqualRect(&bounds, &current)) return;
    SetWindowPos(handle, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                 bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

int JuiWindow::open(const wchar_t *title, const JgeRect *region) noexcept {
    try {
        caption = title;
        if (const auto result = acquireGraphics(graphics); result != JGE_OK)
            return result == JGE_PLATFORM_ERROR ? JUI_GPU_UNAVAILABLE : windowStatus(result);
        scene = std::make_unique<jui::Scene>(*graphics);
        // Liquid glass belongs to in-window dialogs, which have something
        // behind them to refract; any other window treats it as no material.
        const auto requested = jui::requestedBackdrop(*this);
        liquid = ownerDialog && requested == jui::WindowBackdrop::liquid;
        if (liquid) scene->liquidWindow(jui::requestedLiquidRadius(*this), 18);
        // A system material needs a transparent surface from the start.
        transparent = overlayScrim.has_value() ||
            (!parent && !popup && requested != jui::WindowBackdrop::none &&
             (requested != jui::WindowBackdrop::liquid || liquid));
        scene->transparent(transparent);
        scene->clearWith(overlayScrim);
        scene->animations(jui::systemAnimations());
        if (const auto result = refresh(); result != JUI_OK)
            return result;
        static const ATOM registered = registerWindow();
        if (!registered)
            return JUI_PLATFORM_ERROR;

        RECT rectangle{};
        const DWORD style = overlayScrim || popup || ownerDialog ? WS_POPUP | WS_CLIPCHILDREN
            : parent ? WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_TABSTOP
                     : WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
        const DWORD flags = (popup || overlayScrim ? WS_EX_TOOLWINDOW : parent || topOwner ? 0 : WS_EX_APPWINDOW) |
                            // Top-level windows are composition-only: JUI's
                            // DirectComposition tree draws them entirely.
                            (transparent || !parent ? WS_EX_NOREDIRECTIONBITMAP : 0);
        if (ownerDialog) {
            if (!dialogBounds(rectangle)) return JUI_INVALID_VIEW;
            rectangle.right -= rectangle.left;
            rectangle.bottom -= rectangle.top;
        } else if (overlayScrim) {
            if (!clientOnScreen(topOwner, rectangle)) return JUI_INVALID_VIEW;
            rectangle.right -= rectangle.left;
            rectangle.bottom -= rectangle.top;
        } else if (popup) {
            rectangle = popupBounds;
            rectangle.right -= rectangle.left;
            rectangle.bottom -= rectangle.top;
        } else if (parent && region) {
            rectangle = {LONG(region->x), LONG(region->y), LONG(region->width), LONG(region->height)};
        } else if (parent) {
            if (!GetClientRect(parent, &rectangle))
                return JUI_PLATFORM_ERROR;
        } else {
            const auto monitor = topOwner ? MonitorFromWindow(topOwner, MONITOR_DEFAULTTONEAREST)
                                          : MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
            MONITORINFO bounds{sizeof(bounds)};
            if (!GetMonitorInfoW(monitor, &bounds))
                return JUI_PLATFORM_ERROR;
            const auto dpi = topOwner ? GetDpiForWindow(topOwner) : GetDpiForSystem();
            const auto size = view.opening.width ? view.opening : preferred;
            // A fitted window opens at least 320 x 160 dp so short screens and titles have room.
            rectangle.right = pixels(std::max(view.opening.width ? 180.f : 320.f, size.width), dpi);
            rectangle.bottom = pixels(std::max(view.opening.width ? 120.f : 160.f, size.height), dpi);
            if (!AdjustWindowRectExForDpi(&rectangle, style, FALSE, flags, dpi))
                return JUI_PLATFORM_ERROR;
            rectangle.right = std::min(rectangle.right - rectangle.left, bounds.rcWork.right - bounds.rcWork.left);
            rectangle.bottom = std::min(rectangle.bottom - rectangle.top, bounds.rcWork.bottom - bounds.rcWork.top);
            if (topOwner) {
                rectangle.left = bounds.rcWork.left + (bounds.rcWork.right - bounds.rcWork.left - rectangle.right) / 2;
                rectangle.top = bounds.rcWork.top + (bounds.rcWork.bottom - bounds.rcWork.top - rectangle.bottom) / 2;
            }
        }
        const auto hwnd = CreateWindowExW(flags, windowClass, title, style,
            !parent && !topOwner ? CW_USEDEFAULT : rectangle.left,
            !parent && !topOwner ? CW_USEDEFAULT : rectangle.top, rectangle.right, rectangle.bottom,
            parent ? parent : topOwner, nullptr,
            GetModuleHandleW(nullptr), this);
        if (!hwnd)
            return JUI_PLATFORM_ERROR;
        if (!parent) {
            const BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
            if (ownerDialog) {
                // Windows 11 rounds and shadows the captionless card. A liquid
                // slab draws its own shape and shadow, so DWM adds neither.
                const DWM_WINDOW_CORNER_PREFERENCE corners = liquid ? DWMWCP_DONOTROUND : DWMWCP_ROUND;
                DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
            }
            applyBackdrop();
        }
        scale = float(GetDpiForWindow(hwnd)) / 96.f;
        if (scale <= 0)
            scale = 1;
        const JgeWin32SurfaceDesc desc{sizeof(desc), JGE_ABI_VERSION, hwnd, 0, 0,
                                       transparent ? uint32_t(JGE_WIN32_SURFACE_TRANSPARENT) : 0u};
        if (const auto result = jge_win32_surface_create(graphics->device, &desc, &surface); result != JGE_OK)
            return windowStatus(result);
        if (liquid)
            ownerCapture = jui::OwnerCapture::start(topOwner, hwnd, captureWake, graphics->device);
        resize();
        startStyleWatch();
        applyRootFill();
        if (status == JUI_OK) {
            ShowWindow(handle, parent ? SW_SHOWNA : SW_SHOWNORMAL);
            invalidate();
        }
        return status;
    } catch (...) {
        return JUI_PLATFORM_ERROR;
    }
}

int JuiWindow::refresh(bool *redrawn, bool geometryChanged) noexcept {
    jui::perf::Scope timing(jui::perf::Phase::refresh);
    if(redrawn) *redrawn=false;
    if (inCallback)
        return JUI_INVALID_VIEW;
    // A Workspace divider keeps capture across incidental background refreshes.
    // Its release callback publishes the current view and final geometry.
    if (batchedDivider() && GetCapture() == handle) return JUI_OK;
    closeChoice(); // Popup bindings never outlive their parent's declaration.
    if(horizontalDrag!=jui::none) {horizontalDrag=jui::none;if(GetCapture()==handle) ReleaseCapture();}
    if (dividerDrag != jui::none) {
        // A declaration can replace the indexed node. Normal release or
        // capture loss has already flushed the final requested extent.
        pendingDividerLayout = jui::none;
        const auto index = std::exchange(dividerDrag, jui::none);
        if (GetCapture() == handle) ReleaseCapture();
        dividerGesture(index, false);
    }
    inCallback = true;
    bool described;
    {
        CallbackWindow context(handle); // jui_close works while the screen is declared.
        described = jui::describe(next, screen, state);
        // A control that reported its use (jui_button returning true) let the
        // application change its state during that pass: declare once more so
        // the frame shows the result. Bounded against screens that never settle.
        for (int pass = 0; described && jui::takeActivationReport() && pass < 4; ++pass)
            described = jui::describe(next, screen, state);
        jui::takeActivationReport();
    }
    inCallback = false;
    if (!described)
        return JUI_INVALID_VIEW;
    try {
        // Publish the candidate only after validating its text. A changed
        // callback binding or identical declaration requires no new frame.
        syncStyles(next.stylesheet); // Loads declared sheets before the first frame is measured.
        prepareStyles(next);
        const auto change = jui::difference(view, next);
        if (change == jui::Change::layout) {
            for (size_t i = 1; i < std::min(view.nodes.size(), next.nodes.size()); ++i) {
                auto &item = next.nodes[i];
                const auto &old = view.nodes[i];
                if (item.kind == jui::Kind::scroll && old.kind == item.kind && !item.scrollPosition)
                    item.scroll = old.scroll;
            }
            if (focused < view.nodes.size() && focused < next.nodes.size() &&
                view.nodes[focused].input && next.nodes[focused].input != view.nodes[focused].input)
                editing = nullptr;
            auto size = preferred;
            scene->textPolicy(monitorText(handle));
            if (const auto result = jui::perf::measure(jui::perf::Phase::layout, [&] {
                return scene->layout(next, size, {float(width) / scale, float(height) / scale}, scale, true);
            }); result != JGE_OK)
                return windowStatus(result);
            preferred = size;
        }
        const auto previousFocused = focused;
        if (focused < view.nodes.size() && change == jui::Change::layout) {
            const auto &old = view.nodes[focused];
            const auto label = std::string_view(view.label(old), old.length);
            if (focused >= next.nodes.size() || !next.nodes[focused].interactive() ||
                next.nodes[focused].kind != old.kind || next.nodes[focused].binding != old.binding ||
                next.nodes[focused].input != old.input ||
                next.nodes[focused].choice != old.choice ||
                std::string_view(next.label(next.nodes[focused]), next.nodes[focused].length) != label) {
                // Settings can filter a focused item away. Keep focus only
                // for a control that retains its place and declaration.
                focused = jui::none;
                keyDown = mouseDown = jui::none;
                actionKey = 0;
            }
        }
        // A tooltip stays registered only while its item keeps the same place and text.
        const bool keepTip = tipRow == jui::none && tipNode < view.nodes.size() && tipNode < next.nodes.size() &&
            change != jui::Change::layout && view.tooltip(view.nodes[tipNode]) == next.tooltip(next.nodes[tipNode]);
        jui::reconcile(view, next, change);
        if (!keepTip) hideTip();
        if (focused != none && (focused >= view.nodes.size() || !view.nodes[focused].interactive())) {
            focused = keyDown = mouseDown = none;
            actionKey = 0;
        }
        if (surface && (change != jui::Change::none || geometryChanged)) {
            // A divider reset can change an app-owned extent without changing
            // its declaration. Resolve that geometry before the single arrange.
            // A layout difference already placed the candidate above.
            if (geometryChanged && change != jui::Change::layout) {
                const auto result = jui::perf::measure(jui::perf::Phase::layout, [&] { return scene->layout(view, preferred,
                    {float(width) / scale, float(height) / scale}, scale, false); });
                if (result != JGE_OK) return status = windowStatus(result);
            }
            if (const auto result = jui::perf::measure(jui::perf::Phase::arrange, [&] {
                return scene->arrange(view, width, height, scale, editState());
            }); result != JGE_OK)
                return windowStatus(result);
            interaction();
            invalidate();
            if(redrawn) *redrawn=true;
        }
        placeSlots();
        if (change == jui::Change::layout)
            accessibilityEvent(EVENT_OBJECT_REORDER);
        if (previousFocused != focused && keyboardFocus)
            focusChanged();
        return JUI_OK;
    } catch (...) {
        return JUI_PLATFORM_ERROR;
    }
}

void JuiWindow::fit() noexcept {
    jui_win32_fit_page(parent, handle);
}

void JuiWindow::invalidate() noexcept {
    dirty = true;
    // Damage inside a geometry frame presents when the frame ends, together
    // with the child placement that caused it.
    if (status == JUI_OK && !jui::geometry::enlist(handle))
        frameSchedule.invalidate(handle);
}

// End of a geometry frame: settle any replayed geometry, match the GPU target
// to the client and present before returning. Falls back to the scheduled
// paint when the target or the frame permit is not available in time.
void JuiWindow::geometryFrame() noexcept {
    if (!handle || !surface || status != JUI_OK || !dirty) return;
    // A window busy in its own layout (or without a size) keeps its damage
    // on the ordinary schedule rather than dropping it.
    if (!width || !height || deviceRecoveryPending || inCallback || placingSlots || resizingClient) {
        frameSchedule.invalidate(handle);
        return;
    }
    if (resizePending) resize();
    if (!handle || !surface || status != JUI_OK) return;
    frameSchedule.cancel(handle);
    if ((!targetValid || width != targetWidth || height != targetHeight) && !syncTarget(width, height))
        return; // syncTarget scheduled its own retry.
    if (jge::d3d11::awaitFramePermit(surface, jui::geometry::permitWaitMs) != JGE_OK) {
        jui::perf::event(jui::perf::Event::geometryLate);
        frameSchedule.invalidate(handle);
        return;
    }
    paint();
}

void JuiWindow::interaction() noexcept {
    interactStyles();
    if (scene && scene->interact({hovered, mouseDown != none ? mouseDown : keyDown, visibleFocus()}))
        invalidate();
}

void JuiWindow::action(jui::Index index) noexcept {
    if (inCallback || !jui::enabledWindow(handle) || index >= view.nodes.size())
        return;
    if (jui::isList(view.nodes[index].kind)) {
        listAction(index, view.nodes[index].value, JUI_LIST_ACTIVATE); return;
    }
    if (view.nodes[index].kind == jui::Kind::choice) {
        if (view.nodes[index].interactive()) openChoice(index);
        return;
    }
    const bool resizeDivider = view.nodes[index].kind == jui::Kind::divider;
    inCallback = true;
    CallbackWindow context(handle);
    jui::noteActivation(index);
    const bool invoked = jui::activate(view.nodes[index], state);
    inCallback = false;
    if (invoked && handle) {
        // Include a possible bound-extent change in the refresh rather than
        // arranging the refreshed declaration and then laying it out again.
        refresh(nullptr, resizeDivider);
        accessibilityEvent(EVENT_OBJECT_STATECHANGE, index);
    }
}

void JuiWindow::listCallback(const JuiListModel &model, uint32_t row, uint32_t action, uintptr_t tag) noexcept {
    CallbackWindow context(handle);
    inCallback=true;
    jui::invokeList(model,row,action,state,tag);
    inCallback=false;
}
void JuiWindow::tableSort(jui::Index index, uint32_t column) noexcept {
    if (inCallback || !jui::enabledWindow(handle) || index >= view.nodes.size()) return;
    const auto &node = view.nodes[index];
    if (node.kind != jui::Kind::table || !node.interactive()) return;
    const auto &table = jui::tableModel(view, node);
    if (!table.sort || column >= table.count) return;
    CallbackWindow context(handle);
    inCallback = true;
    jui::invokeTableSort(table.sort, jui::listModel(view, node).state, column,
        table.sorted == column && !table.descending, state, node.tag);
    inCallback = false;
    if (handle) refresh();
}
void JuiWindow::closeTab(jui::Index index, uint32_t tab) noexcept {
    if (inCallback || !jui::enabledWindow(handle) || index >= view.nodes.size()) return;
    const auto &node = view.nodes[index];
    if (node.kind != jui::Kind::tabs || !jui::tabEnabled(view, node, tab) || !jui::tabClosable(view, node, tab)) return;
    const auto strip = view.tabStrips[node.capacity];
    CallbackWindow context(handle);
    inCallback = true;
    jui::invokeTabClose(strip, tab, state, node.tag);
    inCallback = false;
    if (handle) refresh();
}
void JuiWindow::editChanged(JuiClick callback, uintptr_t tag, bool valueChanged) noexcept {
    CallbackWindow context(handle);
    if (valueChanged) jui::noteActivation(focused);
    inCallback = true;
    jui::invoke(callback, state, tag);
    inCallback = false;
    if (handle) {
        if (refresh() != JUI_OK)
            redraw();
        if (valueChanged) accessibilityEvent(EVENT_OBJECT_VALUECHANGE, focused);
    }
}

// A divider's jui_on_change runs like a field change: the app may persist
// the extent or redeclare, so the view refreshes afterward.
void JuiWindow::dividerGesture(jui::Index index, bool begin) noexcept {
    if (inCallback || index >= view.nodes.size() || view.nodes[index].kind != jui::Kind::divider) return;
    const auto &divider = view.dividers[view.nodes[index].capacity];
    const auto callback = begin ? divider.gestureBegin : divider.gestureEnd;
    if (!callback) return;
    CallbackWindow context(handle);
    inCallback = true;
    jui::invoke(callback, state, view.nodes[index].tag);
    inCallback = false;
}

void JuiWindow::dividerChanged(jui::Index index) noexcept {
    if (inCallback || index >= view.nodes.size() || view.nodes[index].kind != jui::Kind::divider) return;
    const auto changed = view.dividers[view.nodes[index].capacity].changed;
    if (!changed) return;
    CallbackWindow context(handle);
    inCallback = true;
    jui::invoke(changed, state, view.nodes[index].tag);
    inCallback = false;
    if (handle) refresh();
}

void JuiWindow::relayout() noexcept {
    jui::perf::Scope timing(jui::perf::Phase::relayout);
    if (!scene || !surface || status != JUI_OK) return;
    try {
        const auto laidOut = jui::perf::measure(jui::perf::Phase::layout, [&] {
            return scene->layout(view, preferred, {float(width) / scale, float(height) / scale}, scale, false);
        });
        status = windowStatus(laidOut == JGE_OK ? jui::perf::measure(jui::perf::Phase::arrange, [&] {
            return scene->arrange(view, width, height, scale, editState());
        }) : laidOut);
        if (status != JUI_OK) return;
        placeSlots();
        interaction();
        invalidate();
    } catch (...) {
        status = JUI_PLATFORM_ERROR;
    }
}

// Show each declared slot's window at its clipped box in physical pixels and
// hide windows whose slot disappeared. Callback slots receive the same
// rectangles. Only changes reach Windows or the app; no allocation once the
// set of slots is stable.
void JuiWindow::placeSlots(bool showing) noexcept {
    jui::perf::Scope timing(jui::perf::Phase::slots);
    // The first show delivers the initial geometry once. Hidden forms can
    // update their layout without asking an inactive child to present.
    if (placingSlots) {
        if (showing) {
            resizePending = true;
            showSlotsPending = true;
        }
        return;
    }
    if (!handle || inCallback || (!showing && !(GetWindowLongPtrW(handle, GWL_STYLE) & WS_VISIBLE))) return;
    // No slot can be placed or removed in a purely drawn view.
    if (view.slots.empty() && placedSlots.empty()) return;
    const auto same = [](const RECT &a, const RECT &b) {
        return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
    };
    // Build the candidate without discarding committed placements.
    slotScratch.clear();
    try {
        slotScratch.reserve(view.slots.size());
        for (const auto &node : view.nodes) {
            if (node.kind != jui::Kind::slot) continue;
            const auto &slot = view.slots[node.capacity];
            if (!slot.window && !slot.place) continue;
            const auto window = static_cast<HWND>(slot.window);
            if (window && GetParent(window) != handle) continue; // Only direct children are placed.
            // Adjacent slots round their shared edge the same way at fractional DPI.
            const auto edge = [this](float value) { return LONG(std::lround(value * scale)); };
            const LONG left = edge(node.clip.x), top = edge(node.clip.y);
            const RECT area{left, top, std::max(left, edge(node.clip.x + node.clip.width)),
                            std::max(top, edge(node.clip.y + node.clip.height))};
            slotScratch.push_back({window, slot.place, node.tag, area});
        }
    } catch (...) {
        status = JUI_PLATFORM_ERROR;
        return;
    }
    placedSlots.swap(slotScratch);
    const auto &stale = slotScratch;
    const auto known = [&](const PlacedSlot &item) -> const PlacedSlot * {
        for (const auto &old : stale)
            if (old.window == item.window && old.place == item.place && old.tag == item.tag) return &old;
        return nullptr;
    };
    placingSlots = true;
    inCallback = true; // Callbacks position windows; they cannot redeclare this view.
    for (const auto &old : stale) {
        bool kept = false;
        for (const auto &item : placedSlots)
            kept = kept || (old.window == item.window && old.place == item.place && old.tag == item.tag);
        if (kept) continue;
        if (old.window) {
            // A removed slot no longer owns a child that has been reparented.
            if (GetParent(old.window) == handle && (GetWindowLongPtrW(old.window, GWL_STYLE) & WS_VISIBLE))
                ShowWindow(old.window, SW_HIDE);
        } else if (old.place) try { old.place(state, old.tag, {}, false); } catch (...) {}
    }
    const auto changed = [&](const PlacedSlot &item) {
        const auto *old = known(item);
        return showing || !old || !same(old->area, item.area);
    };
    const auto hasExtent = [](const RECT &area) { return area.right > area.left && area.bottom > area.top; };
    int nativeCount = 0;
    for (auto &item : placedSlots) {
        if (!item.window || !changed(item) || GetParent(item.window) != handle) continue;
        const auto &a = item.area;
        const auto flags = jui::childPlacementFlags(item.window, a.left, a.top,
            a.right - a.left, a.bottom - a.top,
            SWP_NOZORDER | SWP_NOACTIVATE | (hasExtent(a) ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        if (jui::childPlacementNeeded(flags)) {
            item.positionFlags = flags;
            ++nativeCount;
            jui::perf::event(jui::perf::Event::nativePlacement);
        }
    }
    // Native siblings move together. Application callbacks can place nested
    // regions after the direct children have taken their new geometry.
    bool positioned = false;
    if (nativeCount > 1) {
        auto batch = BeginDeferWindowPos(nativeCount);
        for (const auto &item : placedSlots) {
            if (!batch) break;
            if (!item.positionFlags) continue;
            const auto &a = item.area;
            batch = DeferWindowPos(batch, item.window, nullptr, a.left, a.top,
                a.right - a.left, a.bottom - a.top, item.positionFlags);
        }
        positioned = batch && EndDeferWindowPos(batch);
    }
    for (const auto &item : placedSlots) {
        const auto &a = item.area;
        if (item.window) {
            if (!positioned && item.positionFlags && GetParent(item.window) == handle)
                SetWindowPos(item.window, nullptr, a.left, a.top, a.right - a.left, a.bottom - a.top, item.positionFlags);
        } else if (changed(item)) {
            const JgeRect area{uint32_t(std::max(0L, a.left)), uint32_t(std::max(0L, a.top)),
                               uint32_t(a.right - a.left), uint32_t(a.bottom - a.top)};
            jui::perf::event(jui::perf::Event::slotCallback);
            try { item.place(state, item.tag, area, hasExtent(a)); } catch (...) {}
        }
    }
    inCallback = false;
    placingSlots = false;
    // A placement callback can resize its own host. Replay only after the
    // slot iteration has ended; an enclosing resize owns its own replay.
    if (resizePending && !resizingClient) resize();
}

void JuiWindow::redraw() noexcept {
    jui::perf::Scope timing(jui::perf::Phase::redraw);
    if (!scene || !surface || status != JUI_OK)
        return;
    try {
        status = windowStatus(jui::perf::measure(jui::perf::Phase::arrange, [&] {
            return scene->arrange(view, width, height, scale, editState());
        }));
        interaction();
        invalidate();
    } catch (...) {
        status = JUI_PLATFORM_ERROR;
    }
}

// Recovery is local to each host; peers keep their old device alive until
// their own surfaces are retired. Keep input, declarations and slots intact.
bool JuiWindow::queueDeviceRecovery() noexcept {
    if (sharedGraphics.lock() == graphics) sharedGraphics.reset();
    if (deviceRecoveryPending) return true;
    if (deviceRecoveryIssued || !handle) return false;
    deviceRecoveryIssued = true;
    frameSchedule.cancel(handle);
    prepared = false;
    dirty = true;
    targetValid = false;
    deviceRecoveryPending = frameSchedule.request(handle, 50) == JGE_OK;
    if (deviceRecoveryPending) {
        jui::perf::event(jui::perf::Event::windowDeviceRecovery);
        OutputDebugStringW(L"JUI: scheduling graphics device recovery.\n");
    }
    return deviceRecoveryPending;
}

void JuiWindow::restoreDevice() noexcept {
    if (!deviceRecoveryPending || !handle || !width || !height ||
        !IsWindowVisible(handle) || IsIconic(GetAncestor(handle, GA_ROOT))) return;
    // A nested message loop must not replace the scene beneath a live callback.
    if (inCallback || placingSlots || resizingClient) {
        if (frameSchedule.request(handle, 50) != JGE_OK) {
            deviceRecoveryPending = false;
            status = JUI_PLATFORM_ERROR;
        }
        return;
    }
    deviceRecoveryPending = false;
    JgeStatus result = JGE_PLATFORM_ERROR;
    try {
        std::shared_ptr<jui::Graphics> replacement;
        result = acquireGraphics(replacement);
        if (result == JGE_OK) {
            auto rebuilt = std::make_unique<jui::Scene>(*replacement);
            rebuilt->theme(styles ? styles->sheet : nullptr);
            rebuilt->transparent(transparent);
            rebuilt->clearWith(overlayScrim);
            rebuilt->animations(jui::systemAnimations());
            rebuilt->textPolicy(monitorText(handle));
            // Rebuild device-dependent glyphs and geometry from the retained
            // arranged tree. Do not call the screen or move child HWNDs.
            inCallback = resizingClient = true;
            result = rebuilt->arrange(view, width, height, scale, editState());
            inCallback = resizingClient = false;
            if (!handle) return;
            if (result == JGE_OK) {
                rebuilt->interact({hovered, mouseDown != none ? mouseDown : keyDown, visibleFocus()});
                const JgeWin32SurfaceDesc desc{sizeof(desc), JGE_ABI_VERSION, handle, 0, 0,
                    transparent ? uint32_t(JGE_WIN32_SURFACE_TRANSPARENT) : 0u};
                JgeSurface *replacementSurface = nullptr;
                result = jge_win32_surface_create(replacement->device, &desc, &replacementSurface);
                if (result == JGE_OK) {
                    frameSchedule.cancel(handle);
                    // The replacement surface has no swap chain yet. Release
                    // the old HWND chain before allocating the new buffers.
                    jge_surface_destroy(surface);
                    surface = replacementSurface;
                    scene = std::move(rebuilt); // Retire before releasing its Graphics.
                    graphics = std::move(replacement);
                    targetWidth = targetHeight = 0;
                    targetValid = targetRetryIssued = false;
                    presented = prepared = false;
                    dirty = true;
                    invalidate();
                    if (resizePending) resize();
                    return;
                }
            }
        }
    } catch (...) {
        inCallback = resizingClient = false;
        result = JGE_PLATFORM_ERROR;
    }
    if (!handle) return;
    status = windowStatus(result);
    OutputDebugStringW(L"JUI: graphics device recovery failed.\n");
    if (ownsLoop || topOwner) PostMessageW(handle, WM_CLOSE, 0, 0);
}

// A resize can drop the render target before DXGI reports an error. Keep
// validity separate from dimensions, and never draw into that target until
// JGE has successfully reconciled it again (even at the previous size).
bool JuiWindow::syncTarget(uint32_t w, uint32_t h) noexcept {
    if (deviceRecoveryPending) return false;
    frameSchedule.cancel(handle);
    prepared = false;
    dirty = true;
    targetValid = false;
    const auto result = jui::perf::measure(jui::perf::Phase::windowTarget, [&] {
        return jge_surface_resize(surface, w, h);
    });
    if (result != JGE_OK) jui::perf::event(jui::perf::Event::windowResizeError);
    if (result == JGE_OK) {
        targetWidth = w;
        targetHeight = h;
        targetValid = true;
        targetRetryIssued = false;
        return true;
    }
    if (result == JGE_OCCLUDED || result == JGE_LIMIT)
        return false; // Wait for visibility or a supported client size.
    if (result == JGE_NOT_READY || result == JGE_PLATFORM_ERROR) {
        // The target may be absent, so do not wait on a swap-chain permit.
        // Backpressure uses the existing retry path; an unspecified platform
        // failure gets one automatic retry per size, then waits for new damage.
        if (w && h && IsWindowVisible(handle) && !IsIconic(GetAncestor(handle, GA_ROOT))) {
            JgeStatus queued = JGE_OK;
            if (result == JGE_NOT_READY) {
                queued = frameSchedule.retry(handle, nullptr);
            } else if (!targetRetryIssued) {
                targetRetryIssued = true;
                OutputDebugStringW(L"JUI: surface resize failed; scheduling one retry.\n");
                queued = frameSchedule.request(handle, 50);
            }
            if (queued != JGE_OK) status = windowStatus(queued);
        }
        return false;
    }
    if (result == JGE_DEVICE_LOST && queueDeviceRecovery()) return false;
    status = windowStatus(result);
    return false;
}

void JuiWindow::resize(bool showing) noexcept {
    resizePending = true;
    showSlotsPending = showSlotsPending || showing;
    if (placingSlots || resizingClient) {
        jui::perf::event(jui::perf::Event::geometryDeferred);
        return;
    }
    resizingClient = true;
    // Normal resize remains synchronous. A callback-induced resize is
    // reconciled against the latest HWND dimensions, not an intermediate
    // WM_SIZE payload. Bound synchronous replay in case callbacks oscillate.
    for (unsigned pass = 0; pass < 2 && resizePending && handle && surface && status == JUI_OK; ++pass) {
        resizePending = false;
        const bool show = std::exchange(showSlotsPending, false) &&
            (GetWindowLongPtrW(handle, GWL_STYLE) & WS_VISIBLE);
        if (pass) jui::perf::event(jui::perf::Event::geometryReplay);
        resizeClient(show);
        if (!resizePending && resizeNoticePending && handle && surface && status == JUI_OK) {
            resizeNoticePending = false;
            notify(JUI_WINDOW_RESIZED);
        }
    }
    resizingClient = false;
    if (!handle || !surface || status != JUI_OK) {
        resizePending = showSlotsPending = resizeNoticePending = false;
        return;
    }
    if (resizePending && !geometryWakePosted) {
        geometryWakePosted = PostMessageW(handle, geometryWake, 0, 0) != FALSE;
        if (!geometryWakePosted) InvalidateRect(handle, nullptr, FALSE);
    }
}

void JuiWindow::resizeClient(bool showing) noexcept {
    jui::perf::Scope timing(jui::perf::Phase::windowResize);
    if (!surface || status != JUI_OK)
        return;
    RECT area{};
    if (!GetClientRect(handle, &area)) return;
    const auto w = uint32_t(std::max(0L, area.right));
    const auto h = uint32_t(std::max(0L, area.bottom));
    if (w == width && h == height && arrangedScale == scale) {
        if (showing) placeSlots(true);
        return;
    }
    if (w != width || h != height) {
        prepared = false;
        targetRetryIssued = false;
        width = w;
        height = h;
        // Allocate or restore a suspended target synchronously. During live
        // nonzero resizes, commit only the latest dimensions at paint time.
        // Recoverable target failures must not block logical layout.
        if ((!targetWidth || !targetHeight || !w || !h) && !syncTarget(w, h) && status != JUI_OK)
            return;
    }
    try {
        // Intrinsic text measurements belong to the previous pixel grid.
        // Keep them for ordinary resizes, but remeasure when DPI changes.
        const bool remeasure = arrangedScale != scale;
        scene->textPolicy(monitorText(handle));
        const auto laidOut = jui::perf::measure(jui::perf::Phase::layout, [&] {
            return scene->layout(view, preferred, {float(width) / scale, float(height) / scale}, scale, remeasure);
        });
        status = windowStatus(laidOut == JGE_OK ? jui::perf::measure(jui::perf::Phase::arrange, [&] {
            return scene->arrange(view, width, height, scale, editState());
        }) : laidOut);
        if (status == JUI_OK) {
            arrangedScale = scale;
            placeSlots(showing);
            interaction();
            invalidate();
            resizeNoticePending = width && height;
        }
    } catch (...) {
        status = JUI_PLATFORM_ERROR;
    }
}

// The client-sized copy of the owner under a liquid window, refreshed before
// each render. A failed copy leaves the last one, or none, behind the glass.
void JuiWindow::updateBehind() noexcept {
    if (!behind || behindWidth != width || behindHeight != height) {
        releaseBehind();
        const JgeTextureDesc desc{sizeof(desc), JGE_ABI_VERSION, width, height, JGE_TEXTURE_BGRA8_UNORM};
        if (jge_target_create(graphics->device, &desc, &behind) != JGE_OK) { behind = nullptr; return; }
        behindWidth = width;
        behindHeight = height;
    }
    scene->behindWindow(ownerCapture->copyUnder(handle, behind) ? behind : nullptr);
}

void JuiWindow::releaseBehind() noexcept {
    if (scene) scene->behindWindow(nullptr);
    if (behind) jge_texture_destroy(behind);
    behind = nullptr;
    behindWidth = behindHeight = 0;
}

void JuiWindow::paint() noexcept {
    jui::perf::Scope timing(jui::perf::Phase::windowPaint);
    if (!surface || status != JUI_OK || !width || !height)
        return;
    if (deviceRecoveryPending) { restoreDevice(); return; }
    // Layout and child placement are current; catch the GPU target up before
    // recording. Any buffer prepared for the previous size is obsolete.
    if ((!targetValid || width != targetWidth || height != targetHeight) && !syncTarget(width, height))
        return;
    // A prepared buffer is reusable only until newer damage arrives. JGE
    // retains the frame permit on a busy Present, so rendering can replace
    // the old contents without waiting for a second permit.
    if (dirty)
        prepared = false;
    if (dirty && ownerCapture) updateBehind();
    // A running transition rebuilds the scene at this frame's time. Frames
    // are paced by the swap chain, so this costs one arrangement per refresh
    // only while something moves; a settled window renders nothing.
    if (!prepared && scene->moving()) {
        redraw();
        if (status != JUI_OK) return;
    }
    // Retry a prepared buffer only while its scene is still current.
    JgeStatus result = JGE_OK;
    if (!prepared && dirty) {
        result = jui::perf::measure(jui::perf::Phase::windowRender, [&] { return scene->render(surface); });
        if (result == JGE_OK) {
            prepared = true;
            dirty = false;
        }
    }
    if (prepared && result == JGE_OK) {
        result = jui::perf::measure(jui::perf::Phase::windowPresent, [&] { return jge_surface_present(surface); });
        prepared = result == JGE_NOT_READY;
        if (result == JGE_OK) {
            presented = true;
            deviceRecoveryIssued = false;
            jui::perf::event(jui::perf::Event::windowPresentOk);
        }
    }
    if (result == JGE_OK && scene->moving())
        dirty = true;
    if (result == JGE_NOT_READY) {
        jui::perf::event(jui::perf::Event::windowBusy);
        result = frameSchedule.retry(handle, surface);
    } else if (result == JGE_OK && dirty)
        frameSchedule.invalidate(handle);
    if (result == JGE_OCCLUDED) {
        prepared = false;
        dirty = true;
    } else if (result != JGE_OK) {
        if (result == JGE_DEVICE_LOST && queueDeviceRecovery()) return;
        status = windowStatus(result);
        if (ownsLoop || topOwner)
            PostMessageW(handle, WM_CLOSE, 0, 0);
    }
}

LRESULT CALLBACK JuiWindow::procedure(HWND hwnd, UINT message, WPARAM word, LPARAM param) noexcept {
    if (message == WM_NCCREATE) {
        auto *self = static_cast<JuiWindow *>(reinterpret_cast<const CREATESTRUCTW *>(param)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->handle = hwnd;
        // Default non-client creation initializes the native caption.
        return DefWindowProcW(hwnd, message, word, param);
    }
    auto *self = reinterpret_cast<JuiWindow *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self)
        return DefWindowProcW(hwnd, message, word, param);
    if (message == jui::geometry::frameMessage()) {
        self->geometryFrame();
        return 0;
    }
    switch (message) {
    case WM_CLOSE: {
        if (self->inCallback || !jui::enabledWindow(hwnd) || !self->notify(JUI_WINDOW_CLOSE_REQUEST)) return 0;
        const auto restore = GetFocus() == hwnd ? self->popupFocus : nullptr;
        self->closeChoice();
        self->restoreModal(); // Restore owners before Windows chooses activation.
        self->yieldActivation();
        DestroyWindow(hwnd);
        if (restore && GetWindowThreadProcessId(restore, nullptr) == GetCurrentThreadId() &&
            jui::enabledWindow(restore)) SetFocus(restore);
        return 0;
    }
    case jui::styleReadyMessage:
        self->receiveStyles();
        return 0;
    case WM_APP + 0x93:
        // A command may destroy this view. Nothing touches self afterward.
        if (self->command && word == self->commandTicket)
            try { self->command(self->state, uintptr_t(param)); } catch (...) {}
        return 0;
    case captureWake:
        // The owner changed under the glass: repaint from the new frame.
        if (self->ownerCapture) {
            self->ownerCapture->frameHandled();
            self->invalidate();
        }
        return 0;
    case geometryWake:
        self->geometryWakePosted = false;
        if (self->resizePending && !self->placingSlots && !self->resizingClient)
            self->resize();
        return 0;
    case WM_NCDESTROY:
        self->geometryWakePosted = false;
        self->resizePending = self->showSlotsPending = self->resizeNoticePending = false;
        self->pendingDividerLayout = jui::none;
        self->frameSchedule.cancel(hwnd);
        if (self->scene) self->scene->theme(nullptr); // The sheet goes with the styles.
        self->styles.reset();
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        self->detachAccessibility();
        self->ownerCapture.reset();
        self->releaseBehind();
        if (self->surface)
            jge_surface_destroy(self->surface);
        self->surface = nullptr;
        self->handle = nullptr;
        self->scene.reset();
        self->graphics.reset();
        self->restoreModal();
        self->notify(JUI_WINDOW_CLOSED);
        break;
    case WM_DESTROY:
        if (self->ownsLoop)
            PostQuitMessage(self->status);
        return 0;
    case WM_ACTIVATE:
        if (self->popup && LOWORD(word) == WA_INACTIVE) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        if (!self->parent && LOWORD(word) != WA_INACTIVE && !HIWORD(word))
            SetFocus(hwnd);
        return 0;
    case WM_ERASEBKGND:
        // The JGE swapchain paints the client. Until its first frame, fill
        // with the theme's window color so a new view never flashes white.
        if (!self->presented && !self->overlayScrim)
            jui_win32_fill_background(hwnd, reinterpret_cast<void *>(word), self->view.palette.window);
        return 1;
    case WM_SETCURSOR:
        if (LOWORD(param) == HTCLIENT && reinterpret_cast<HWND>(word) == hwnd &&
            (self->dividerCursor() || self->scrubCursor()))
            return TRUE;
        break;
    case WM_GETOBJECT:
        if (LONG(param) == OBJID_CLIENT)
            return self->accessibility(word);
        break;
    case WM_PAINT: {
        PAINTSTRUCT painting{};
        BeginPaint(hwnd, &painting);
        EndPaint(hwnd, &painting);
        // Fallback if posting a bounded geometry replay failed.
        if (self->resizePending && !self->geometryWakePosted && !self->placingSlots && !self->resizingClient)
            self->resize();
        if (self->frameSchedule.resumePaint() || !self->frameSchedule.pending())
            self->paint();
        return 0;
    }
    case WM_GETMINMAXINFO:
        if (self->minimum.width || self->minimum.height) {
            auto &limits = *reinterpret_cast<MINMAXINFO *>(param);
            const auto dpi = std::max(96u, GetDpiForWindow(hwnd));
            RECT rectangle{0, 0, pixels(self->minimum.width, dpi), pixels(self->minimum.height, dpi)};
            AdjustWindowRectExForDpi(&rectangle, DWORD(GetWindowLongPtrW(hwnd, GWL_STYLE)), FALSE, 0, dpi);
            limits.ptMinTrackSize.x = std::max(limits.ptMinTrackSize.x, rectangle.right - rectangle.left);
            limits.ptMinTrackSize.y = std::max(limits.ptMinTrackSize.y, rectangle.bottom - rectangle.top);
            return 0;
        }
        break;
    case WM_ENTERSIZEMOVE:
        self->sizingLoop = true;
        break;
    case WM_EXITSIZEMOVE:
        self->sizingLoop = false;
        break;
    case WM_MOVE:
        // A liquid dialog shows what is under it: moving changes that.
        if (self->ownerCapture) self->invalidate();
        break;
    case WM_SIZE: {
        if (word == SIZE_MINIMIZED) {
            self->frameSchedule.cancel(hwnd);
            self->resize();
            return 0;
        }
        // Lay out, place children and present them as one composed frame.
        // A live window drag aligns each step with the compositor.
        jui::geometry::Scope frame(!self->parent && self->sizingLoop);
        self->invalidate();
        self->resize();
        return 0;
    }
    case WM_SHOWWINDOW:
        if (word)
            self->invalidate();
        else
            self->frameSchedule.cancel(hwnd);
        break;
    case WM_WINDOWPOSCHANGED:
        // A show and resize can arrive in one WINDOWPOS. Reconcile client
        // geometry before re-delivering slots; DefWindowProc's subsequent
        // WM_SIZE then sees the already arranged size. A pure show still
        // re-delivers unchanged slots to restore child visibility.
        if (reinterpret_cast<const WINDOWPOS *>(param)->flags & SWP_SHOWWINDOW)
            self->resize(true);
        break;
    case jui::FrameSchedule::message:
    case WM_TIMER:
        if (self->frameSchedule.dispatch(hwnd, message, word))
            self->paint();
        return 0;
    case WM_DPICHANGED: {
        if (const auto dpi = HIWORD(word))
            self->scale = float(dpi) / 96.f;
        if (self->overlayScrim || self->ownerDialog) self->fitOwnerOverlay();
        else if (!self->parent && param) {
            const auto &suggested = *reinterpret_cast<const RECT *>(param);
            SetWindowPos(hwnd, nullptr, suggested.left, suggested.top, suggested.right - suggested.left,
                         suggested.bottom - suggested.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        self->resize();
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (word == SPI_SETCLIENTAREAANIMATION && self->scene)
            self->scene->animations(jui::systemAnimations());
        break;
    case WM_DPICHANGED_AFTERPARENT:
        if (const auto dpi = GetDpiForWindow(hwnd))
            self->scale = float(dpi) / 96.f;
        self->resize();
        return 0;
    default:
        LRESULT result;
        if (self->input(message, word, param, result))
            return result;
    }
    return DefWindowProcW(hwnd, message, word, param);
}

int jui_run_with_stylesheet(const char *title, JuiView screen, void *state, JuiStylesheet *sheet) {
    if (!title || !screen)
        return JUI_INVALID_VIEW;
    // The application may be hosted in a process that already set its DPI
    // policy. In that case the documented process choice takes precedence.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try {
        std::wstring text;
        if (!toWide(title, text))
            return JUI_INVALID_VIEW;
        JuiWindow window;
        window.screen = screen;
        window.state = state;
        window.ownsLoop = true;
        if (sheet) {
            window.styles = std::make_unique<jui::WindowStyles>();
            jui::retain(sheet);
            window.styles->sheet = sheet;
        }
        if (const auto result = window.open(text.c_str()); result != JUI_OK)
            return result;
        MSG message{};
        int received;
        while ((received = GetMessageW(&message, nullptr, 0, 0)) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        window.ownsLoop = false; // A foreign quit may arrive before destruction.
        return received < 0 ? JUI_PLATFORM_ERROR : int(message.wParam);
    } catch (...) {
        return JUI_PLATFORM_ERROR;
    }
}

namespace {
// jui_window: the application's own loop is the screen. The window and its
// message loop run on a fiber of the calling thread; every pass of the
// caller's loop declares the screen once, and the caller sleeps in
// jui_window while nothing happens, so an idle window costs no CPU.
struct WindowLoop {
    void *caller = nullptr, *ui = nullptr;
    bool converted = false, running = false, closed = false;
    std::wstring title, pendingTitle;
    JuiWindow *window = nullptr;
    int status = JUI_OK;
};
thread_local WindowLoop windowLoop;

void loopScreen() {
    auto &loop = windowLoop;
    SwitchToFiber(loop.caller); // The caller declares the screen and comes back with jui_window.
    if (loop.window && loop.window->handle && loop.pendingTitle != loop.title) {
        loop.title = loop.pendingTitle;
        SetWindowTextW(loop.window->handle, loop.title.c_str());
    }
}

void report(int status) {
    const char *reason = status == JUI_GPU_UNAVAILABLE ? "no Direct3D 11 graphics device is available" :
        status == JUI_INVALID_VIEW ? "the screen declaration is invalid" : "the platform reported an error";
    char line[160];
    std::snprintf(line, sizeof line, "JUI: the window could not open: %s (status %d).\n", reason, status);
    OutputDebugStringA(line);
    std::fputs(line, stderr);
}

void __stdcall loopMain(void *) {
    auto &loop = windowLoop;
    int status = JUI_PLATFORM_ERROR;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try {
        JuiWindow window;
        window.screen = loopScreen;
        window.ownsLoop = true;
        loop.window = &window;
        status = window.open(loop.title.c_str());
        if (status == JUI_OK) {
            MSG message{};
            int received;
            while ((received = GetMessageW(&message, nullptr, 0, 0)) > 0) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            status = received < 0 ? JUI_PLATFORM_ERROR : int(message.wParam);
        } else {
            report(status);
        }
        window.ownsLoop = false;
        loop.window = nullptr;
    } catch (...) {
        loop.window = nullptr;
    }
    loop.status = status;
    loop.closed = true;
    SwitchToFiber(loop.caller);
}
}

bool jui_window(const char *title) {
    auto &loop = windowLoop;
    std::wstring wide;
    if (!toWide(title ? title : "", wide) && title) wide.clear();
    if (!loop.running) {
        loop = WindowLoop{};
        loop.converted = !IsThreadAFiber();
        loop.caller = loop.converted ? ConvertThreadToFiber(nullptr) : GetCurrentFiber();
        if (!loop.caller) return false;
        loop.title = loop.pendingTitle = wide;
        loop.ui = CreateFiberEx(256 * 1024, 16 * 1024 * 1024, FIBER_FLAG_FLOAT_SWITCH, loopMain, nullptr);
        if (!loop.ui) {
            if (loop.converted) ConvertFiberToThread();
            return false;
        }
        loop.running = true;
    } else {
        loop.pendingTitle = wide;
    }
    SwitchToFiber(loop.ui);
    if (!loop.closed) return true;
    // The window closed: release the fiber so a later jui_window opens a new one.
    DeleteFiber(loop.ui);
    if (loop.converted) ConvertFiberToThread();
    loop.ui = nullptr;
    loop.running = false;
    return false;
}

int jui_window_status(void) { return windowLoop.status; }

int jui_run_with_state(const char *title, JuiView screen, void *state) {
    return jui_run_with_stylesheet(title, screen, state, nullptr);
}

int jui_run(const char *title, JuiView screen) { return jui_run_with_state(title, screen, nullptr); }

static int mountView(const JuiWin32View *view, const JgeRect *region, JuiWindow **out) {
    if (!out)
        return JUI_INVALID_VIEW;
    *out = nullptr;
    if (!view || view->size < sizeof(*view) || view->abi_version != JUI_ABI_VERSION ||
        !view->parent || !view->screen)
        return JUI_INVALID_VIEW;
    const auto parent = static_cast<HWND>(view->parent);
    if (GetWindowThreadProcessId(parent, nullptr) != GetCurrentThreadId())
        return JUI_INVALID_VIEW;
    try {
        auto window = std::make_unique<JuiWindow>();
        window->parent = parent;
        window->screen = view->screen;
        window->state = view->state;
        if (const auto result = window->open(L"", region); result != JUI_OK)
            return result;
        *out = window.release();
        return JUI_OK;
    } catch (...) {
        return JUI_PLATFORM_ERROR;
    }
}

int jui_win32_mount(const JuiWin32View *view, JuiWindow **out) { return mountView(view, nullptr, out); }
int jui_win32_mount_region(const JuiWin32View *view, JgeRect area, JuiWindow **out) {
    if (area.x > INT_MAX || area.y > INT_MAX || area.width > INT_MAX || area.height > INT_MAX) {
        if (out) *out = nullptr;
        return JUI_INVALID_VIEW;
    }
    return mountView(view, &area, out);
}

void jui_win32_destroy(JuiWindow *window) { if (onOwner(window) && !window->inCallback) delete window; }
void *jui_win32_hwnd(const JuiWindow *window) { return onOwner(window) ? window->handle : nullptr; }
uint32_t jui_win32_content_height(const JuiWindow *window) {
    if (!onOwner(window) || window->view.nodes.empty())
        return 0;
    return uint32_t(std::ceil((window->view.nodes.front().box.height + 2 * window->view.padding) * window->scale));
}
void jui_win32_focus(JuiWindow *window, int backwards) {
    if (onOwner(window))
        window->focus(backwards != 0);
}
bool jui_win32_focus_bounds(JuiWindow *window, JgeRect *rect) {
    if (!onOwner(window) || !rect || window->focused >= window->view.nodes.size()) return false;
    const auto i = window->focused;
    const auto &node = window->view.nodes[i];
    const auto box = jui::isList(node.kind) && node.value < node.optionCount
        ? jui::listBounds(*window, {i, node.value, jui::none}) : node.clip;
    if (box.width <= 0 || box.height <= 0 || box.x < 0 || box.y < 0) return false;
    *rect = {uint32_t(box.x), uint32_t(box.y), uint32_t(box.width), uint32_t(box.height)};
    return true;
}

int jui_win32_focus_id(JuiWindow *window, const char *id) {
    if (!onOwner(window) || !window->handle || window->inCallback || !id || !*id)
        return JUI_INVALID_VIEW;
    const auto &tree = window->view;
    for (jui::Index index = 0; index < tree.nodes.size(); ++index) {
        const auto &node = tree.nodes[index];
        if (!node.interactive() || std::string_view(tree.styleNames.c_str() + node.styleId) != id)
            continue;
        window->focusByKeyboard = true;
        window->focused = index;
        if (GetFocus() == window->handle) window->focusChanged();
        else SetFocus(window->handle);
        return GetFocus() == window->handle ? JUI_OK : JUI_PLATFORM_ERROR;
    }
    return JUI_INVALID_VIEW;
}
bool jui_win32_focused_input_rect(JuiWindow *window, JgeRect *rect) {
    if (!onOwner(window) || !rect || GetFocus() != window->handle) return false;
    const auto *field = window->editNode();
    if (!field || field->clip.width <= 0 || field->clip.height <= 0) return false;
    const auto scale = window->scale;
    const auto x = uint32_t(std::max(0.f, std::floor(field->clip.x * scale)));
    const auto y = uint32_t(std::max(0.f, std::floor(field->clip.y * scale)));
    const auto right = uint32_t(std::ceil((field->clip.x + field->clip.width) * scale));
    const auto bottom = uint32_t(std::ceil((field->clip.y + field->clip.height) * scale));
    *rect = {x, y, right - x, bottom - y};
    return true;
}
int jui_win32_traversal(JuiWindow *window, JuiWindowTraverse callback, void *state) {
    if (!onOwner(window)) return JUI_INVALID_VIEW;
    window->traverse = callback;
    window->traverseState = state;
    return JUI_OK;
}

int jui_win32_title(JuiWindow *window, const char *title) {
    if (!onOwner(window) || !window->handle || !title) return JUI_INVALID_VIEW;
    try {
        std::wstring wide;
        if (!toWide(title, wide)) return JUI_INVALID_VIEW;
        if (!SetWindowTextW(window->handle, wide.c_str())) return JUI_PLATFORM_ERROR;
        window->caption = wide;
        return JUI_OK;
    } catch (...) { return JUI_PLATFORM_ERROR; }
}

int jui_win32_select_all(JuiWindow *window) { return onOwner(window) && window->selectEditText(); }
int jui_win32_fit(JuiWindow *window) {
    if (!onOwner(window) || !window->handle || !window->parent)
        return JUI_INVALID_VIEW;
    window->fit();
    return window->status;
}
int jui_win32_refresh(JuiWindow *window) {
    if (!onOwner(window) || !window->handle)
        return JUI_INVALID_VIEW;
    return window->status == JUI_OK ? window->refresh() : window->status;
}

int jui_win32_set_slot_extent(JuiWindow *window, uintptr_t tag, float extent) {
    if (!onOwner(window) || !tag || window->inCallback || !std::isfinite(extent)) return JUI_INVALID_VIEW;
    for (const auto &node : window->view.nodes) {
        if (node.kind != jui::Kind::slot || node.tag != tag) continue;
        auto &size = window->view.slots[node.capacity].size;
        if (size.extent < 0 || extent < size.minimum) return JUI_INVALID_VIEW;
        if (size.extent != extent) {
            size.extent = extent;
            window->relayout();
        }
        return window->status;
    }
    return JUI_INVALID_VIEW;
}

int jui_win32_open(const JuiWin32Window *desc, JuiWindow **out) {
    if (!out)
        return JUI_INVALID_VIEW;
    *out = nullptr;
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION || !desc->screen ||
        desc->minimum_width > 8192 || desc->minimum_height > 8192)
        return JUI_INVALID_VIEW;
    const auto requested = static_cast<HWND>(desc->owner);
    const auto owner = requested ? GetAncestor(requested, GA_ROOT) : nullptr;
    if (requested && (!owner || GetWindowThreadProcessId(owner, nullptr) != GetCurrentThreadId()))
        return JUI_INVALID_VIEW;
    try {
        std::wstring title;
        if (!toWide(desc->title, title))
            return JUI_INVALID_VIEW;
        auto window = std::make_unique<JuiWindow>();
        window->topOwner = owner;
        window->screen = desc->screen;
        window->state = desc->state;
        window->minimum = {float(desc->minimum_width), float(desc->minimum_height)};
        if (const auto result = window->open(title.c_str()); result != JUI_OK)
            return result;
        *out = window.release();
        return JUI_OK;
    } catch (...) {
        return JUI_PLATFORM_ERROR;
    }
}

int jui_win32_open_dialog(const JuiWin32Window *desc, JuiWindow **out) {
    if (!out) return JUI_INVALID_VIEW;
    *out = nullptr;
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION || !desc->screen ||
        desc->minimum_width > 8192 || desc->minimum_height > 8192)
        return JUI_INVALID_VIEW;
    const auto requested = static_cast<HWND>(desc->owner);
    const auto owner = requested ? GetAncestor(requested, GA_ROOT) : nullptr;
    // Without a visible owner there is no window to sit inside.
    if (!owner || !IsWindowVisible(owner) || IsIconic(owner)) return jui_win32_open(desc, out);
    if (GetWindowThreadProcessId(owner, nullptr) != GetCurrentThreadId()) return JUI_INVALID_VIEW;
    try {
        std::wstring title;
        if (!toWide(desc->title, title)) return JUI_INVALID_VIEW;
        auto window = std::make_unique<JuiWindow>();
        window->topOwner = owner;
        window->ownerDialog = true;
        window->screen = desc->screen;
        window->state = desc->state;
        window->minimum = {float(desc->minimum_width), float(desc->minimum_height)};
        // The owner's moves and resizes re-center the card.
        if (!SetWindowSubclass(owner, overlayOwnerMessage, reinterpret_cast<UINT_PTR>(window.get()),
                               reinterpret_cast<DWORD_PTR>(window.get()))) return JUI_PLATFORM_ERROR;
        if (const auto result = window->open(title.c_str()); result != JUI_OK) return result;
        *out = window.release();
        return JUI_OK;
    } catch (...) { return JUI_PLATFORM_ERROR; }
}

int jui::openOwnerOverlay(const JuiWin32Window &desc, Color scrim, JuiWindow **out) {
    *out = nullptr;
    const auto owner = static_cast<HWND>(desc.owner);
    if (!owner || !enabledWindow(owner) || GetWindowThreadProcessId(owner, nullptr) != GetCurrentThreadId())
        return JUI_INVALID_VIEW;
    try {
        std::wstring title;
        if (!toWide(desc.title, title)) return JUI_INVALID_VIEW;
        auto window = std::make_unique<JuiWindow>();
        window->topOwner = owner;
        window->screen = desc.screen;
        window->state = desc.state;
        window->overlayScrim = scrim;
        if (const auto focus = GetFocus(); focus == owner || IsChild(owner, focus))
            window->popupFocus = focus;
        if (!SetWindowSubclass(owner, overlayOwnerMessage, reinterpret_cast<UINT_PTR>(window.get()),
                               reinterpret_cast<DWORD_PTR>(window.get()))) return JUI_PLATFORM_ERROR;
        if (const auto result = window->open(title.c_str()); result != JUI_OK) return result;
        *out = window.release();
        return JUI_OK;
    } catch (...) { return JUI_PLATFORM_ERROR; }
}

int jui_win32_open_overlay(const JuiWin32Window *desc, uint32_t scrim, JuiWindow **out) {
    if (!out) return JUI_INVALID_VIEW;
    *out = nullptr;
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION || !desc->screen)
        return JUI_INVALID_VIEW;
    auto owner = *desc;
    owner.owner = jui_win32_root(desc->owner);
    return jui::openOwnerOverlay(owner, scrim, out);
}

void jui_win32_raise(JuiWindow *window) {
    if (onOwner(window) && window->handle) {
        ShowWindow(window->handle, SW_RESTORE);
        SetForegroundWindow(window->handle);
    }
}

int jui_win32_open_popup(const JuiWin32Popup *desc, JuiWindow **out) {
    if (!out) return JUI_INVALID_VIEW;
    *out = nullptr;
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION || !desc->screen ||
        !desc->owner || !desc->width || !desc->height || desc->width > 8192 || desc->height > 8192)
        return JUI_INVALID_VIEW;
    const auto owner = static_cast<HWND>(desc->owner);
    if (GetWindowThreadProcessId(owner, nullptr) != GetCurrentThreadId() || !jui::enabledWindow(owner))
        return JUI_INVALID_VIEW;
    try {
        std::wstring title;
        if (!toWide(desc->title, title)) return JUI_INVALID_VIEW;
        const POINT anchor{desc->x, desc->y};
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &monitor))
            return JUI_PLATFORM_ERROR;
        // The popup draws its own panel border inside the client area.
        const auto dpi = GetDpiForWindow(owner);
        const auto &work = monitor.rcWork;
        const auto width = std::min(work.right - work.left, LONG(MulDiv(int(desc->width), dpi, 96)));
        const auto height = std::min(work.bottom - work.top, LONG(MulDiv(int(desc->height), dpi, 96)));
        const auto x = std::clamp(anchor.x, work.left, work.right - width);
        const auto y = std::clamp(anchor.y, work.top, work.bottom - height);
        auto popup = std::make_unique<JuiWindow>();
        popup->popup = true;
        popup->popupBounds = {x, y, x + width, y + height};
        popup->topOwner = owner;
        if (const auto focus = GetFocus(); focus == owner || IsChild(owner, focus))
            popup->popupFocus = focus;
        popup->screen = desc->screen;
        popup->state = desc->state;
        if (const auto result = popup->open(title.c_str()); result != JUI_OK) return result;
        *out = popup.release();
        return JUI_OK;
    } catch (...) { return JUI_PLATFORM_ERROR; }
}

void jui_close(void) {
    if (callbackWindow)
        PostMessageW(callbackWindow, WM_CLOSE, 0, 0);
}

HWND jui::eventWindow() noexcept { return callbackWindow; }

int JuiWindow::notify(uint32_t event) noexcept {
    if (!windowEvent) return 1;
    const bool previous = inCallback;
    inCallback = true;
    int result = 0;
    try { result = windowEvent(windowEventState, event); } catch (...) {}
    inCallback = previous;
    return result;
}

int jui_win32_window_events(JuiWindow *window, JuiWindowEvent callback, void *state) {
    if (!onOwner(window) || window->inCallback) return JUI_INVALID_VIEW;
    window->windowEvent = callback;
    window->windowEventState = state;
    return JUI_OK;
}

int jui_win32_commands(JuiWindow *window, JuiWindowCommand command) {
    if (!onOwner(window) || !window->handle) return JUI_INVALID_VIEW;
    static thread_local uintptr_t serial = 0;
    if (!++serial) ++serial;
    window->commandTicket = serial;
    window->command = command;
    return JUI_OK;
}
int jui_win32_post_command(JuiWindow *window, uintptr_t tag) {
    if (!onOwner(window) || !window->handle || !window->command) return JUI_INVALID_VIEW;
    return PostMessageW(window->handle, WM_APP + 0x93, window->commandTicket, LPARAM(tag)) ? JUI_OK : JUI_PLATFORM_ERROR;
}
void jui_win32_close(JuiWindow *window) {
    if (onOwner(window) && window->handle) PostMessageW(window->handle, WM_CLOSE, 0, 0);
}
