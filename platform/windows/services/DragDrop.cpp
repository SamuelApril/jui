#include "DragData.h"
#include <commctrl.h>
#include <cmath>
#include <new>
#include <utility>

using namespace JuiOle;
namespace {
struct LocalDrag {
    IUnknown *identity;
    const void *context;
    const void *type;
};
thread_local const LocalDrag *activeDrag = nullptr;

const LocalDrag *localContext(IDataObject *data) {
    if (!activeDrag || !activeDrag->context || !data) return nullptr;
    IUnknown *identity = nullptr;
    if (FAILED(data->QueryInterface(IID_PPV_ARGS(&identity)))) return nullptr;
    const Handle<IUnknown> guard(identity);
    return activeDrag && identity == activeDrag->identity ? activeDrag : nullptr;
}

std::shared_ptr<JuiDragData> readData(IDataObject *object) {
    const auto *local = localContext(object);
    return std::make_shared<JuiDragData>(object, local ? local->context : nullptr, local ? local->type : nullptr);
}

uint32_t modifiers(DWORD keys) {
    return ((keys & MK_CONTROL) ? JUI_MOD_CONTROL : 0u) |
           ((keys & MK_SHIFT) ? JUI_MOD_SHIFT : 0u) |
           ((GetKeyState(VK_MENU) < 0) ? JUI_MOD_ALT : 0u);
}

bool singleEffect(uint32_t effect) {
    return effect == JUI_DRAG_COPY || effect == JUI_DRAG_MOVE || effect == JUI_DRAG_LINK;
}

class DragSource final : public IDropSource {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IDropSource) return E_NOINTERFACE;
        *out = static_cast<IDropSource *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --references_;
        if (!remaining) delete this;
        return remaining;
    }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override {
        if (escape) return DRAGDROP_S_CANCEL;
        return keys & MK_LBUTTON ? S_OK : DRAGDROP_S_DROP;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }
private:
    ULONG references_ = 1;
};
}

struct JuiDropTarget final : public IDropTarget {
    Apartment apartment;
    const DWORD thread = GetCurrentThreadId();
    HWND window() const { return window_; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IDropTarget) return E_NOINTERFACE;
        *out = static_cast<IDropTarget *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --references_;
        if (!remaining) delete this;
        return remaining;
    }

    JgeStatus bind(HWND window, JuiDropCallback callback, void *state) {
        if (FAILED(apartment.status)) return JGE_PLATFORM_ERROR;
        if (FAILED(RegisterDragDrop(window, this))) return JGE_PLATFORM_ERROR;
        if (!SetWindowSubclass(window, windowProc, id(), reinterpret_cast<DWORD_PTR>(this))) {
            RevokeDragDrop(window);
            return JGE_PLATFORM_ERROR;
        }
        window_ = window;
        callback_ = callback;
        state_ = state;
        return JGE_OK;
    }

    void detach() {
        const auto window = std::exchange(window_, nullptr);
        callback_ = nullptr;
        state_ = nullptr;
        auto data = std::move(data_);
        if (!window) return;
        RemoveWindowSubclass(window, windowProc, id());
        RevokeDragDrop(window);
    }

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject *object, DWORD keys, POINTL point, DWORD *action) override {
        if (!action) return E_POINTER;
        AddRef();
        const Handle<JuiDropTarget> guard(this);
        try {
            data_ = window_ && object ? readData(object) : nullptr;
            *action = notify(JUI_DRAG_ENTER, keys, point, *action, data_);
        } catch (...) {
            data_.reset();
            *action = DROPEFFECT_NONE;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL point, DWORD *action) override {
        if (!action) return E_POINTER;
        AddRef();
        const Handle<JuiDropTarget> guard(this);
        *action = notify(JUI_DRAG_OVER, keys, point, *action, data_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        AddRef();
        const Handle<JuiDropTarget> guard(this);
        notify(JUI_DRAG_LEAVE, 0, {}, 0, std::move(data_));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject *object, DWORD keys, POINTL point, DWORD *action) override {
        if (!action) return E_POINTER;
        AddRef();
        const Handle<JuiDropTarget> guard(this);
        auto data = std::move(data_);
        try {
            if (window_ && object && (!data || data->object.get() != object)) data = readData(object);
            const auto result = notify(JUI_DRAG_DROP, keys, point, *action, data);
            if (result & JUI_DRAG_TARGET_MOVES) {
                // The target owns any move it accepted. Prevent a second delete
                // by the source even if publication of Performed DropEffect fails.
                reportTargetMove(data->object.get());
                *action = DROPEFFECT_NONE;
            } else *action = result;
        } catch (...) {
            *action = DROPEFFECT_NONE;
            notify(JUI_DRAG_LEAVE, 0, {}, 0, std::move(data));
        }
        return S_OK;
    }

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM word, LPARAM param, UINT_PTR, DWORD_PTR data) {
        if (message == WM_NCDESTROY) {
            auto *target = reinterpret_cast<JuiDropTarget *>(data);
            target->AddRef();
            const Handle<JuiDropTarget> guard(target);
            target->detach();
        } else if (message == WM_SHOWWINDOW && !word) {
            auto *target = reinterpret_cast<JuiDropTarget *>(data);
            if (target->data_) target->DragLeave();
        }
        return DefSubclassProc(window, message, word, param);
    }
    UINT_PTR id() const { return reinterpret_cast<UINT_PTR>(this); }

    uint32_t notify(JuiDragPhase phase, DWORD keys, POINTL screen, DWORD offered,
                    std::shared_ptr<JuiDragData> data) noexcept {
        if (!window_ || !callback_) return JUI_DRAG_NONE;
        POINT client{screen.x, screen.y};
        if (phase != JUI_DRAG_LEAVE && (!data || !ScreenToClient(window_, &client))) return JUI_DRAG_NONE;
        const auto dpi = GetDpiForWindow(window_);
        const auto scale = dpi ? 96.0 / dpi : 1.0;
        const JuiDropEvent event{phase, client.x, client.y, screen.x, screen.y,
                                 modifiers(keys), offered & effects, data.get(),
                                 int32_t(std::lround(client.x * scale)), int32_t(std::lround(client.y * scale)), window_};
        // The receiver may switch sessions or destroy this HWND. Each callback
        // holds both the COM target and the in-flight data until it unwinds.
        try {
            const auto result = callback_(state_, &event);
            const auto action = result & effects;
            if (!singleEffect(action) || !(action & event.effects)) return JUI_DRAG_NONE;
            if (phase == JUI_DRAG_DROP && action == JUI_DRAG_MOVE && (result & JUI_DRAG_TARGET_MOVES))
                return result;
            return action;
        } catch (...) { return JUI_DRAG_NONE; }
    }

    ULONG references_ = 1;
    HWND window_ = nullptr;
    JuiDropCallback callback_ = nullptr;
    void *state_ = nullptr;
    std::shared_ptr<JuiDragData> data_;
};

JgeStatus jui_win32_drop_target(void *window, JuiDropCallback callback, void *state, JuiDropTarget **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    const auto hwnd = static_cast<HWND>(window);
    if (!hwnd || !callback || !IsWindow(hwnd)) return JGE_INVALID_ARGUMENT;
    if (GetWindowThreadProcessId(hwnd, nullptr) != GetCurrentThreadId()) return JGE_WRONG_THREAD;
    const auto target = new (std::nothrow) JuiDropTarget;
    if (!target) return JGE_OUT_OF_MEMORY;
    const auto result = target->bind(hwnd, callback, state);
    if (result != JGE_OK) target->Release();
    else *out = target;
    return result;
}

void jui_drop_target_destroy(JuiDropTarget *target) {
    if (!target || target->thread != GetCurrentThreadId()) return;
    const Handle<JuiDropTarget> guard(target);
    target->detach();
}

void *jui_drop_target_window(const JuiDropTarget *target) {
    return target && target->thread == GetCurrentThreadId() ? target->window() : nullptr;
}

uint32_t jui_win32_drag(const JuiDragSource *source) {
    if (!source || activeDrag || !(source->effects & effects) || (source->effects & ~effects) ||
        (source->preferred && (!singleEffect(source->preferred) || !(source->preferred & source->effects))) ||
        (bool(source->local_context) != bool(source->local_type)) ||
        GetKeyState(VK_LBUTTON) >= 0)
        return JUI_DRAG_NONE;
    try {
        const Apartment apartment;
        if (FAILED(apartment.status)) return JUI_DRAG_NONE;
        const auto object = sourceData(*source);
        if (!object) return JUI_DRAG_NONE;
        IUnknown *identity = nullptr;
        if (FAILED(object->QueryInterface(IID_PPV_ARGS(&identity)))) return JUI_DRAG_NONE;
        const Handle<IUnknown> guard(identity);
        const Handle<IDropSource> drag(new DragSource);
        const LocalDrag local{identity, source->local_context, source->local_type};
        activeDrag = &local;
        DWORD effect = DROPEFFECT_NONE;
        const auto result = DoDragDrop(object.get(), drag.get(), source->effects, &effect);
        activeDrag = nullptr;
        return result == DRAGDROP_S_DROP ? effect & effects : JUI_DRAG_NONE;
    } catch (...) {
        activeDrag = nullptr;
        return JUI_DRAG_NONE;
    }
}
