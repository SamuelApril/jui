#include "../text/Text.h"
#include <commctrl.h>
#include <oleacc.h>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <new>

namespace {
constexpr DWORD events[]{EVENT_OBJECT_REORDER, EVENT_OBJECT_FOCUS, EVENT_OBJECT_VALUECHANGE};
constexpr LONG roles[]{ROLE_SYSTEM_PANE, ROLE_SYSTEM_PAGETAB, ROLE_SYSTEM_PUSHBUTTON, ROLE_SYSTEM_SCROLLBAR, ROLE_SYSTEM_TEXT, ROLE_SYSTEM_OUTLINEITEM};

UINT notification() {
    static const auto message = RegisterWindowMessageW(L"Juicer.JUI.AccessibleChange");
    return message;
}
void number(VARIANT *out, LONG value) {
    VariantInit(out);
    out->vt = VT_I4;
    out->lVal = value;
}
HRESULT noText(BSTR *out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    return S_FALSE;
}
HRESULT text(BSTR *out, const char *utf8, size_t size) {
    std::wstring value;
    if (!jui::text::wide(utf8, size, value)) return E_INVALIDARG;
    *out = SysAllocStringLen(value.data(), UINT(value.size()));
    return *out ? S_OK : E_OUTOFMEMORY;
}
}

struct JuiAccessiblePort final : IAccessible {
    JuiAccessibleDesc desc;
    HWND window;
    DWORD owner = GetCurrentThreadId();
    LONG references = 1;
    bool queried = false;
    bool valuePending = false;

    explicit JuiAccessiblePort(const JuiAccessibleDesc &value)
        : desc(value), window(static_cast<HWND>(value.window)) {}

    static LRESULT CALLBACK message(HWND hwnd, UINT msg, WPARAM word, LPARAM param, UINT_PTR, DWORD_PTR state) {
        auto &port = *reinterpret_cast<JuiAccessiblePort *>(state);
        if (msg == WM_GETOBJECT && LONG(param) == OBJID_CLIENT) {
            port.queried = true;
            return LresultFromObject(__uuidof(IAccessible), word, &port);
        }
        if (msg == WM_NCDESTROY) port.detach();
        else if (notification() && msg == notification()) {
            if (word == EVENT_OBJECT_VALUECHANGE) port.valuePending = false;
            if (IsWindowVisible(hwnd) && IsWinEventHookInstalled(DWORD(word)))
                NotifyWinEvent(DWORD(word), hwnd, OBJID_CLIENT, LONG(param));
            return 0;
        }
        return DefSubclassProc(hwnd, msg, word, param);
    }
    void detach() {
        if (window) RemoveWindowSubclass(window, message, reinterpret_cast<UINT_PTR>(this));
        window = nullptr;
    }
    LONG count() const noexcept {
        if (!window || owner != GetCurrentThreadId()) return 0;
        try { return LONG(std::min(desc.count(desc.context), uint32_t(LONG_MAX - 1))); }
        catch (...) { return 0; }
    }
    bool item(LONG id, JuiAccessibleItem &out) const noexcept {
        if (!window || owner != GetCurrentThreadId() || id < 0) return false;
        try { return desc.read(desc.context, uint32_t(id), &out) && out.role < std::size(roles); }
        catch (...) { return false; }
    }
    bool item(VARIANT id, JuiAccessibleItem &out) const noexcept { return id.vt == VT_I4 && item(id.lVal, out); }
    HRESULT activate(VARIANT id, uint32_t action, uint32_t flag) {
        JuiAccessibleItem value{};
        if (!item(id, value)) return E_INVALIDARG;
        if (!(value.flags & flag) || (value.flags & (JUI_ACCESS_UNAVAILABLE | JUI_ACCESS_HIDDEN)) ||
            !IsWindowVisible(window) || !IsWindowEnabled(window)) return S_FALSE;
        try { return desc.action && desc.action(desc.context, uint32_t(id.lVal), action) ? S_OK : S_FALSE; }
        catch (...) { return E_FAIL; }
    }
    HRESULT find(uint32_t flag, VARIANT *out) {
        if (!out) return E_POINTER;
        VariantInit(out);
        if (!window || (flag == JUI_ACCESS_FOCUSED && GetFocus() != window)) return S_FALSE;
        for (LONG id = count(); id >= 0; --id) {
            JuiAccessibleItem value{};
            if (item(id, value) && (value.flags & flag) && !(value.flags & JUI_ACCESS_HIDDEN)) {
                number(out, id);
                return S_OK;
            }
        }
        return S_FALSE;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != __uuidof(IUnknown) && id != __uuidof(IDispatch) && id != __uuidof(IAccessible)) return E_NOINTERFACE;
        *out = static_cast<IAccessible *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ULONG(InterlockedIncrement(&references)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = InterlockedDecrement(&references);
        if (!remaining) delete this;
        return ULONG(remaining);
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT *out) override { if (!out) return E_POINTER; *out = 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo **out) override { if (out) *out = nullptr; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR *, UINT, LCID, DISPID *) override { return DISP_E_UNKNOWNNAME; }
    HRESULT STDMETHODCALLTYPE Invoke(DISPID, REFIID, LCID, WORD, DISPPARAMS *, VARIANT *, EXCEPINFO *, UINT *) override { return DISP_E_MEMBERNOTFOUND; }
    HRESULT STDMETHODCALLTYPE get_accParent(IDispatch **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return window ? AccessibleObjectFromWindow(window, OBJID_WINDOW, __uuidof(IDispatch), reinterpret_cast<void **>(out)) : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE get_accChildCount(LONG *out) override { if (!out) return E_POINTER; *out = count(); return S_OK; }
    HRESULT STDMETHODCALLTYPE get_accChild(VARIANT id, IDispatch **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        JuiAccessibleItem value{};
        return item(id, value) ? S_FALSE : E_INVALIDARG;
    }
    HRESULT STDMETHODCALLTYPE get_accName(VARIANT id, BSTR *out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        JuiAccessibleItem value{};
        if (!item(id, value)) return E_INVALIDARG;
        if (!value.name) return S_FALSE;
        try { return text(out, value.name, std::strlen(value.name)); }
        catch (...) { return E_OUTOFMEMORY; }
    }
    HRESULT STDMETHODCALLTYPE get_accValue(VARIANT id, BSTR *out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        JuiAccessibleItem value{};
        if (!item(id, value)) return E_INVALIDARG;
        if (!desc.value || (value.flags & JUI_ACCESS_HIDDEN)) return S_FALSE;
        try {
            const auto sink = [](void *context, const char *utf8, size_t bytes) {
                return SUCCEEDED(text(static_cast<BSTR *>(context), utf8, bytes));
            };
            return desc.value(desc.context, uint32_t(id.lVal), sink, out) && *out ? S_OK : S_FALSE;
        } catch (...) { return E_OUTOFMEMORY; }
    }
    HRESULT STDMETHODCALLTYPE get_accRole(VARIANT id, VARIANT *out) override {
        if (!out) return E_POINTER;
        VariantInit(out);
        JuiAccessibleItem value{};
        if (!item(id, value)) return E_INVALIDARG;
        number(out, roles[value.role]);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accState(VARIANT id, VARIANT *out) override {
        if (!out) return E_POINTER;
        VariantInit(out);
        JuiAccessibleItem value{};
        if (!item(id, value)) return E_INVALIDARG;
        LONG flags = value.role == JUI_ACCESS_TEXT ? STATE_SYSTEM_READONLY : 0;
        if (value.role == JUI_ACCESS_TAB || value.role == JUI_ACCESS_TREE_ITEM) flags |= STATE_SYSTEM_SELECTABLE;
        if (value.flags & JUI_ACCESS_FOCUSABLE) flags |= STATE_SYSTEM_FOCUSABLE;
        if ((value.flags & JUI_ACCESS_FOCUSED) && GetFocus() == window) flags |= STATE_SYSTEM_FOCUSED;
        if (value.flags & JUI_ACCESS_SELECTED) flags |= STATE_SYSTEM_SELECTED;
        if ((value.flags & JUI_ACCESS_UNAVAILABLE) || !IsWindowEnabled(window)) flags |= STATE_SYSTEM_UNAVAILABLE;
        if ((value.flags & JUI_ACCESS_HIDDEN) || !IsWindowVisible(window)) flags |= STATE_SYSTEM_INVISIBLE;
        if (value.flags & JUI_ACCESS_CHECKED) flags |= STATE_SYSTEM_CHECKED;
        if (value.flags & JUI_ACCESS_EXPANDED) flags |= STATE_SYSTEM_EXPANDED;
        if (value.flags & JUI_ACCESS_COLLAPSED) flags |= STATE_SYSTEM_COLLAPSED;
        number(out, flags);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accDescription(VARIANT, BSTR *out) override { return noText(out); }
    HRESULT STDMETHODCALLTYPE get_accHelp(VARIANT, BSTR *out) override { return noText(out); }
    HRESULT STDMETHODCALLTYPE get_accHelpTopic(BSTR *out, VARIANT, LONG *topic) override { if (topic) *topic = 0; return noText(out); }
    HRESULT STDMETHODCALLTYPE get_accKeyboardShortcut(VARIANT, BSTR *out) override { return noText(out); }
    HRESULT STDMETHODCALLTYPE get_accFocus(VARIANT *out) override { return find(JUI_ACCESS_FOCUSED, out); }
    HRESULT STDMETHODCALLTYPE get_accSelection(VARIANT *out) override { return find(JUI_ACCESS_SELECTED, out); }
    HRESULT STDMETHODCALLTYPE get_accDefaultAction(VARIANT id, BSTR *out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        JuiAccessibleItem value{};
        if (!item(id, value)) return E_INVALIDARG;
        if (!(value.flags & JUI_ACCESS_ACTIONABLE)) return S_FALSE;
        *out = SysAllocString(value.role == JUI_ACCESS_TAB ? L"Switch" :
            value.role == JUI_ACCESS_SCROLLBAR ? L"Scroll to end" : L"Press");
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE accSelect(LONG flags, VARIANT child) override {
        if (flags & SELFLAG_TAKESELECTION) return activate(child, JUI_ACCESS_ACTIVATE, JUI_ACCESS_ACTIONABLE);
        return flags & SELFLAG_TAKEFOCUS ? activate(child, JUI_ACCESS_FOCUS, JUI_ACCESS_FOCUSABLE) : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE accLocation(LONG *x, LONG *y, LONG *w, LONG *h, VARIANT id) override {
        if (!x || !y || !w || !h) return E_POINTER;
        *x = *y = *w = *h = 0;
        JuiAccessibleItem value{};
        if (!item(id, value)) return E_INVALIDARG;
        POINT origin{LONG(value.rect.x), LONG(value.rect.y)};
        ClientToScreen(window, &origin);
        *x = origin.x;
        *y = origin.y;
        *w = LONG(value.rect.width);
        *h = LONG(value.rect.height);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accNavigate(LONG direction, VARIANT id, VARIANT *out) override {
        if (!out) return E_POINTER;
        VariantInit(out);
        JuiAccessibleItem itemValue{};
        if (!item(id, itemValue)) return E_INVALIDARG;
        const auto children = count();
        LONG next = 0;
        if (!id.lVal && direction == NAVDIR_FIRSTCHILD) next = 1;
        else if (!id.lVal && direction == NAVDIR_LASTCHILD) next = children;
        else if (id.lVal && direction == NAVDIR_NEXT) next = id.lVal + 1;
        else if (id.lVal && direction == NAVDIR_PREVIOUS) next = id.lVal - 1;
        else return S_FALSE;
        const LONG step = direction == NAVDIR_PREVIOUS || direction == NAVDIR_LASTCHILD ? -1 : 1;
        for (; next >= 1 && next <= children; next += step) {
            if (item(next, itemValue) && !(itemValue.flags & JUI_ACCESS_HIDDEN)) { number(out, next); return S_OK; }
        }
        return S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE accHitTest(LONG x, LONG y, VARIANT *out) override {
        if (!out) return E_POINTER;
        VariantInit(out);
        POINT at{x, y};
        if (!window || !ScreenToClient(window, &at) || at.x < 0 || at.y < 0) return S_FALSE;
        for (LONG id = count(); id >= 0; --id) {
            JuiAccessibleItem value{};
            if (!item(id, value) || (value.flags & JUI_ACCESS_HIDDEN)) continue;
            const auto &box = value.rect;
            if (uint32_t(at.x) >= box.x && uint32_t(at.x) - box.x < box.width &&
                uint32_t(at.y) >= box.y && uint32_t(at.y) - box.y < box.height) {
                number(out, id);
                return S_OK;
            }
        }
        return S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE accDoDefaultAction(VARIANT id) override { return activate(id, JUI_ACCESS_ACTIVATE, JUI_ACCESS_ACTIONABLE); }
    HRESULT STDMETHODCALLTYPE put_accName(VARIANT, BSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE put_accValue(VARIANT, BSTR) override { return E_NOTIMPL; }
};

JgeStatus jui_win32_accessibility_bind(const JuiAccessibleDesc *desc, JuiAccessiblePort **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION ||
        !desc->window || !desc->count || !desc->read) return JGE_INVALID_ARGUMENT;
    const auto hwnd = static_cast<HWND>(desc->window);
    if (GetWindowThreadProcessId(hwnd, nullptr) != GetCurrentThreadId()) return JGE_INVALID_ARGUMENT;
    auto *port = new(std::nothrow) JuiAccessiblePort(*desc);
    if (!port) return JGE_OUT_OF_MEMORY;
    if (!SetWindowSubclass(hwnd, port->message, reinterpret_cast<UINT_PTR>(port), reinterpret_cast<DWORD_PTR>(port))) {
        port->Release();
        return JGE_PLATFORM_ERROR;
    }
    *out = port;
    return JGE_OK;
}

void jui_accessibility_unbind(JuiAccessiblePort *port) {
    if (!port || port->owner != GetCurrentThreadId()) return;
    port->detach();
    port->Release();
}

void jui_accessibility_changed(JuiAccessiblePort *port, uint32_t event, uint32_t child) {
    if (!port || !port->window || port->owner != GetCurrentThreadId() || !port->queried ||
        event >= std::size(events) || !notification() || !IsWinEventHookInstalled(events[event])) return;
    const bool value = event == JUI_ACCESS_VALUE_CHANGED;
    if (value && port->valuePending) return;
    if (PostMessageW(port->window, notification(), events[event], child) && value) port->valuePending = true;
}
