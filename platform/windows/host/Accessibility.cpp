#include "Window.h"
#include "controls/Choice.h"
#include "controls/ListAccessibility.h"
#include "layout/Layout.h"
#include "layout/core/Tabs.h"
#include <new>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
// An OBJID_CLIENT provider with simple child IDs. The HWND owns one provider
// reference and detaches it before destroying the view; clients may retain it.
class AccessibleView final : public IAccessible {
    JuiWindow *view_;
    volatile LONG references_ = 1;

    bool child(VARIANT id, jui::Index &index) const noexcept {
        if (!view_ || id.vt != VT_I4 || id.lVal < 0 || size_t(id.lVal) >= view_->view.nodes.size())
            return false;
        index = jui::Index(id.lVal);
        return true;
    }

    const jui::Node *node(VARIANT id) const noexcept {
        jui::Index index;
        if (child(id,index)) return &view_->view.nodes[index];
        jui::ListTarget row;
        return jui::listTarget(view_,id,row) ? &view_->view.nodes[row.index] : nullptr;
    }

    static void number(VARIANT &value, LONG id) noexcept {
        VariantInit(&value);
        value.vt = VT_I4;
        value.lVal = id;
    }
public:
    explicit AccessibleView(JuiWindow &view) noexcept : view_(&view) {}
    void detach() noexcept { view_ = nullptr; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (id != __uuidof(IUnknown) && id != __uuidof(IDispatch) && id != __uuidof(IAccessible))
            return E_NOINTERFACE;
        *out = static_cast<IAccessible *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ULONG(InterlockedIncrement(&references_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto count = ULONG(InterlockedDecrement(&references_));
        if (!count)
            delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT *count) override {
        if (!count)
            return E_POINTER;
        *count = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo **out) override {
        if (out)
            *out = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR *, UINT, LCID, DISPID *) override {
        return DISP_E_UNKNOWNNAME;
    }
    HRESULT STDMETHODCALLTYPE Invoke(DISPID, REFIID, LCID, WORD, DISPPARAMS *, VARIANT *, EXCEPINFO *, UINT *) override {
        return DISP_E_MEMBERNOTFOUND;
    }

    HRESULT STDMETHODCALLTYPE get_accParent(IDispatch **out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        return view_ ? AccessibleObjectFromWindow(view_->handle, OBJID_WINDOW, __uuidof(IDispatch),
                                                  reinterpret_cast<void **>(out)) : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE get_accChildCount(long *out) override {
        if (!out)
            return E_POINTER;
        *out = jui::accessibleCount(view_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accChild(VARIANT id, IDispatch **out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        return node(id) ? S_FALSE : E_INVALIDARG;
    }
    HRESULT STDMETHODCALLTYPE get_accName(VARIANT id, BSTR *out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        const auto *item = node(id);
        if (!item)
            return E_INVALIDARG;
        jui::ListTarget row;
        if (jui::listTarget(view_,id,row)) return jui::listName(*view_,row,out);
        if (id.lVal == CHILDID_SELF && !view_->caption.empty()) {
            *out = SysAllocString(view_->caption.c_str());
            return *out ? S_OK : E_OUTOFMEMORY;
        }
        if (!item->length)
            return S_FALSE;
        const auto *label = view_->view.label(*item);
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, label, int(item->length), nullptr, 0);
        if (!length)
            return E_INVALIDARG;
        auto name = SysAllocStringLen(nullptr, UINT(length));
        if (!name)
            return E_OUTOFMEMORY;
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, label, int(item->length), name, length)) {
            SysFreeString(name);
            return E_INVALIDARG;
        }
        *out = name;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accValue(VARIANT id, BSTR *out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        const auto *item = node(id);
        jui::ListTarget row;
        if (jui::listTarget(view_,id,row)) return jui::listName(*view_,row,out);
        if (!item || (item->kind != jui::Kind::input && item->kind != jui::Kind::choice))
            return S_FALSE;
        if (item->secret) return E_ACCESSDENIED;
        const auto *value = view_->view.inputText(*item).data();
        const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, nullptr, 0);
        if (!count)
            return E_INVALIDARG;
        *out = SysAllocStringLen(nullptr, UINT(count - 1));
        if (!*out)
            return E_OUTOFMEMORY;
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, *out, count)) {
            SysFreeString(*out);
            *out = nullptr;
            return E_INVALIDARG;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accDescription(VARIANT id, BSTR *out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        const auto *item = node(id);
        if (!item) return S_FALSE;
        std::string_view tip;
        jui::ListTarget row;
        if (jui::listTarget(view_, id, row)) {
            if (item->kind != jui::Kind::list) return S_FALSE;
            JuiListRow value{};
            if (!jui::listRow(view_->view, *item, row.row, value) || !value.tooltip_bytes) return S_FALSE;
            tip = {value.tooltip, value.tooltip_bytes};
        } else if (item->tipLength) tip = view_->view.tooltip(*item);
        const int length = MultiByteToWideChar(CP_UTF8, 0, tip.data(), int(tip.size()), nullptr, 0);
        if (!length)
            return S_FALSE;
        if (!(*out = SysAllocStringLen(nullptr, UINT(length))))
            return E_OUTOFMEMORY;
        MultiByteToWideChar(CP_UTF8, 0, tip.data(), int(tip.size()), *out, length);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accHelp(VARIANT, BSTR *out) override { return noText(out); }
    HRESULT STDMETHODCALLTYPE get_accKeyboardShortcut(VARIANT, BSTR *out) override { return noText(out); }
    HRESULT STDMETHODCALLTYPE get_accHelpTopic(BSTR *help, VARIANT, long *topic) override {
        if (!topic)
            return E_POINTER;
        *topic = -1;
        return noText(help);
    }
    HRESULT STDMETHODCALLTYPE get_accRole(VARIANT id, VARIANT *out) override {
        if (!out)
            return E_POINTER;
        VariantInit(out);
        const auto *item = node(id);
        if (!item)
            return E_INVALIDARG;
        jui::ListTarget row;
        if (jui::listTarget(view_,id,row)) {number(*out,jui::listRole(*view_,row));return S_OK;}
        LONG role = ROLE_SYSTEM_STATICTEXT;
        if (id.lVal == CHILDID_SELF)
            role = view_->overlayScrim || (view_->choiceOwner && view_->choiceOwner->source.read) ? ROLE_SYSTEM_DIALOG
                : view_->choiceOwner ? ROLE_SYSTEM_LIST : ROLE_SYSTEM_CLIENT;
        else if (item->kind == jui::Kind::checkbox)
            role = ROLE_SYSTEM_CHECKBUTTON;
        else if (item->kind == jui::Kind::button)
            role = item->options == jui::Node::choiceOption ? ROLE_SYSTEM_LISTITEM : ROLE_SYSTEM_PUSHBUTTON;
        else if (item->kind == jui::Kind::input)
            role = ROLE_SYSTEM_TEXT;
        else if (item->kind == jui::Kind::choice)
            role = ROLE_SYSTEM_COMBOBOX;
        else if (item->kind == jui::Kind::tree)
            role = ROLE_SYSTEM_OUTLINE;
        else if (jui::isList(item->kind))
            role = item->kind == jui::Kind::table ? ROLE_SYSTEM_TABLE : ROLE_SYSTEM_LIST;
        else if (item->kind == jui::Kind::tabs)
            role = ROLE_SYSTEM_PAGETABLIST;
        else if (item->kind == jui::Kind::divider)
            role = ROLE_SYSTEM_GRIP; // Resizes its neighbor; arrows move it.
        else if (item->kind == jui::Kind::slot)
            role = ROLE_SYSTEM_PANE;
        else if (item->kind == jui::Kind::scroll)
            role = ROLE_SYSTEM_PANE;
        else if (jui::isGroup(item->kind))
            role = ROLE_SYSTEM_GROUPING;
        number(*out, role);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accState(VARIANT id, VARIANT *out) override {
        if (!out)
            return E_POINTER;
        VariantInit(out);
        const auto *item = node(id);
        if (!item)
            return E_INVALIDARG;
        jui::ListTarget row;
        if (jui::listTarget(view_,id,row)) {number(*out,jui::listState(*view_,row));return S_OK;}
        LONG flags = IsWindowVisible(view_->handle) ? 0 : STATE_SYSTEM_INVISIBLE;
        if(!jui::enabledWindow(view_->handle)) flags|=STATE_SYSTEM_UNAVAILABLE;
        if (item->interactive()) {
            flags |= STATE_SYSTEM_FOCUSABLE;
            if (view_->keyboardFocus && view_->focused == jui::Index(id.lVal))
                flags |= STATE_SYSTEM_FOCUSED;
        } else if (item->kind == jui::Kind::checkbox || item->kind == jui::Kind::button ||
                   item->kind == jui::Kind::input || item->kind == jui::Kind::choice) {
            flags |= STATE_SYSTEM_UNAVAILABLE;
        }
        if (item->kind == jui::Kind::checkbox && item->checked)
            flags |= STATE_SYSTEM_CHECKED;
        if (item->kind == jui::Kind::button && item->options == jui::Node::choiceOption)
            flags |= STATE_SYSTEM_SELECTABLE;
        if (item->selected)
            flags |= STATE_SYSTEM_SELECTED;
        if (item->secret) flags |= STATE_SYSTEM_PROTECTED;
        if (item->kind == jui::Kind::choice) {
            flags |= STATE_SYSTEM_READONLY | STATE_SYSTEM_HASPOPUP;
            const bool expanded = view_->choicePopup && view_->choicePopup->control == jui::Index(id.lVal) &&
                view_->choicePopup->window->handle;
            flags |= expanded ? STATE_SYSTEM_EXPANDED : STATE_SYSTEM_COLLAPSED;
        }
        if (id.lVal && (!item->clip.width || !item->clip.height))
            flags |= STATE_SYSTEM_OFFSCREEN;
        number(*out, flags);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accFocus(VARIANT *out) override {
        if (!out)
            return E_POINTER;
        VariantInit(out);
        if (!view_ || !view_->keyboardFocus)
            return S_FALSE;
        if (view_->focused < view_->view.nodes.size()) {
            const auto &n=view_->view.nodes[view_->focused];
            if(jui::hasVirtualChildren(n.kind) && n.value<n.optionCount) {number(*out,jui::listChildId(*view_,view_->focused,n.value));return S_OK;}
        }
        number(*out, view_->focused == jui::none ? CHILDID_SELF : LONG(view_->focused));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accSelection(VARIANT *out) override {
        if (!out)
            return E_POINTER;
        VariantInit(out);
        if(view_ && view_->focused<view_->view.nodes.size()) {
            const auto &n=view_->view.nodes[view_->focused];
            if(jui::hasVirtualChildren(n.kind) && n.value<n.optionCount) {number(*out,jui::listChildId(*view_,view_->focused,n.value));return S_OK;}
        }
        return S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE get_accDefaultAction(VARIANT id, BSTR *out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        const auto *item = node(id);
        if (!item)
            return E_INVALIDARG;
        if (!item->interactive() || item->kind == jui::Kind::input)
            return S_FALSE;
        jui::ListTarget row;
        if (jui::listTarget(view_,id,row)) {
            if (item->kind == jui::Kind::tabs) {
                *out = SysAllocString(row.row == jui::none ? L"Open" : row.column != jui::none ? L"Close" : L"Select");
                return *out ? S_OK : E_OUTOFMEMORY;
            }
            if (item->kind == jui::Kind::tree) {
                JuiTreeRow branch{};
                if (!jui::treeRow(view_->view, *item, row.row, branch) || (branch.flags & JUI_TREE_DISABLED))
                    return S_FALSE;
                *out = SysAllocString(!(branch.flags & JUI_TREE_BRANCH) ? L"Open" :
                    branch.flags & JUI_TREE_EXPANDED ? L"Collapse" : L"Expand");
                return *out ? S_OK : E_OUTOFMEMORY;
            }
            if (row.row == jui::none && !jui::tableModel(view_->view, *item).sort) return S_FALSE;
            *out=SysAllocString(row.row == jui::none ? L"Sort" :
                jui::listRole(*view_,row)==ROLE_SYSTEM_CHECKBUTTON ? L"Toggle" :
                item->kind == jui::Kind::table ? L"Open" : L"Select");
            return *out ? S_OK : E_OUTOFMEMORY;
        }
        if(jui::hasVirtualChildren(item->kind)) return S_FALSE;
        *out = SysAllocString(item->kind == jui::Kind::choice ? L"Open" :
            item->kind == jui::Kind::checkbox ? (item->checked ? L"Uncheck" : L"Check") : L"Press");
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE accSelect(long flags, VARIANT id) override {
        if(!view_ || !jui::enabledWindow(view_->handle)) return E_INVALIDARG;
        jui::ListTarget row;
        if(jui::listTarget(view_,id,row)) {
            if (row.row == jui::none) return E_INVALIDARG;
            if(flags!=SELFLAG_TAKEFOCUS && flags!=SELFLAG_TAKESELECTION && flags!=(SELFLAG_TAKEFOCUS|SELFLAG_TAKESELECTION)) return E_INVALIDARG;
            const auto hwnd = view_->handle;
            if (view_->view.nodes[row.index].kind == jui::Kind::tabs) {
                if (row.column != jui::none || (jui::listState(*view_,row) & STATE_SYSTEM_UNAVAILABLE)) return E_INVALIDARG;
                view_->selectChoice(row.index,row.row);
            } else view_->listAction(row.index,row.row,JUI_LIST_SELECT);
            if ((flags & SELFLAG_TAKEFOCUS) && IsWindow(hwnd)) SetFocus(hwnd);
            return S_OK;
        }
        jui::Index index;
        if (flags != SELFLAG_TAKEFOCUS || !child(id, index) || !view_->view.nodes[index].interactive())
            return E_INVALIDARG;
        const auto hwnd = view_->handle;
        view_->focused = index;
        if (GetFocus() == hwnd)
            view_->focusChanged();
        else
            SetFocus(hwnd);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accLocation(long *left, long *top, long *width, long *height, VARIANT id) override {
        if (!left || !top || !width || !height)
            return E_POINTER;
        *left = *top = *width = *height = 0;
        const auto *item = node(id);
        if (!item)
            return E_INVALIDARG;
        const auto scale = view_->scale;
        jui::ListTarget row;
        const bool virtualRow=jui::listTarget(view_,id,row);
        const jui::Rect box = virtualRow ? jui::listBounds(*view_,row) : id.lVal == CHILDID_SELF ?
            jui::Rect{0, 0, float(view_->width) / scale, float(view_->height) / scale} : item->clip;
        POINT offset{};
        ClientToScreen(view_->handle, &offset);
        *left = offset.x + LONG(std::floor(box.x * scale));
        *top = offset.y + LONG(std::floor(box.y * scale));
        *width = LONG(std::ceil((box.x + box.width) * scale)) - (*left - offset.x);
        *height = LONG(std::ceil((box.y + box.height) * scale)) - (*top - offset.y);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accNavigate(long direction, VARIANT id, VARIANT *out) override {
        if (!out)
            return E_POINTER;
        VariantInit(out);
        jui::Index index;
        if (!node(id)) return E_INVALIDARG;
        index=jui::Index(id.lVal);
        const long last = jui::accessibleCount(view_);
        long dest;
        switch (direction) {
        case NAVDIR_FIRSTCHILD: if (index) return S_FALSE; dest = 1; break;
        case NAVDIR_LASTCHILD: if (index) return S_FALSE; dest = last; break;
        case NAVDIR_NEXT: if (!index) return S_FALSE; dest = long(index) + 1; break;
        case NAVDIR_PREVIOUS: dest = long(index) - 1; break;
        default: return S_FALSE;
        }
        if (dest < 1 || dest > last)
            return S_FALSE;
        number(*out, dest);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accHitTest(long x, long y, VARIANT *out) override {
        if (!out)
            return E_POINTER;
        VariantInit(out);
        if (!view_)
            return S_FALSE;
        POINT pt{x, y};
        if (!ScreenToClient(view_->handle, &pt) || pt.x < 0 || pt.y < 0 ||
            uint32_t(pt.x) >= view_->width || uint32_t(pt.y) >= view_->height)
            return S_FALSE;
        for (auto i = view_->view.nodes.size(); i > 1; --i) {
            const auto &box = view_->view.nodes[i - 1].clip;
            const auto px = float(pt.x) / view_->scale, py = float(pt.y) / view_->scale;
            if (px >= box.x && px < box.x + box.width && py >= box.y && py < box.y + box.height) {
                const auto &n=view_->view.nodes[i-1];
                if (jui::isList(n.kind)) {
                    const auto row = jui::listRowAt(view_->view,n,py);
                    auto column = jui::none;
                    if (n.kind == jui::Kind::table && px < n.box.x + n.box.width - jui::scrollGutter)
                        column = jui::tableColumnAt(view_->view,n,px);
                    const bool header = row == jui::none && column != jui::none &&
                        py < n.paintY + jui::listHeader(view_->view,n);
                    if (row != jui::none || header) {
                        number(*out,jui::listChildId(*view_,jui::Index(i-1),row,column));
                        return S_OK;
                    }
                }
                if (n.kind == jui::Kind::tabs) {
                    const auto index = jui::Index(i - 1);
                    const auto layout = jui::tabLayout(view_->view, n);
                    const auto tab = jui::tabAt(view_->view, n, layout, px, py);
                    if (tab != jui::none) {
                        const bool close = jui::tabClosable(view_->view, n, tab) &&
                            jui::contains(jui::listBounds(*view_, {index, tab, 0}), px, py);
                        number(*out, jui::listChildId(*view_, index, tab, close ? 0 : jui::none));
                        return S_OK;
                    }
                    if (jui::contains(layout.overflow, px, py)) {
                        number(*out, jui::listChildId(*view_, index, jui::none));
                        return S_OK;
                    }
                }
                number(*out, LONG(i - 1));
                return S_OK;
            }
        }
        number(*out, CHILDID_SELF);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accDoDefaultAction(VARIANT id) override {
        if(!view_ || !jui::enabledWindow(view_->handle)) return E_INVALIDARG;
        jui::ListTarget row;
        if(jui::listTarget(view_,id,row)) {
            if(jui::listState(*view_,row) & STATE_SYSTEM_UNAVAILABLE) return E_INVALIDARG;
            if (view_->view.nodes[row.index].kind == jui::Kind::tabs) {
                if (row.row == jui::none) view_->openChoice(row.index);
                else if (row.column != jui::none) view_->closeTab(row.index,row.row);
                else view_->selectChoice(row.index,row.row);
                return S_OK;
            }
            if (row.row == jui::none) {
                const auto &node = view_->view.nodes[row.index];
                if (!jui::tableModel(view_->view,node).sort) return E_INVALIDARG;
                view_->tableSort(row.index,row.column);
            } else view_->listAction(row.index,row.row,JUI_LIST_ACTIVATE);
            return S_OK;
        }
        jui::Index index;
        if (!child(id, index) || !view_->view.nodes[index].interactive() ||
            view_->view.nodes[index].kind == jui::Kind::input)
            return E_INVALIDARG;
        view_->action(index);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_accName(VARIANT, BSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE put_accValue(VARIANT id, BSTR value) override {
        if(!view_ || !jui::enabledWindow(view_->handle)) return E_INVALIDARG;
        const auto *item = node(id);
        if (!item || item->kind != jui::Kind::input || !item->interactive() || !value)
            return E_INVALIDARG;
        const auto units = SysStringLen(value);
        if (units >= item->capacity)
            return E_INVALIDARG;
        for (UINT i = 0; i < units; ++i)
            if (value[i] < L' ' || value[i] == 127)
                return E_INVALIDARG;
        const int bytes = units ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, int(units),
                                                      nullptr, 0, nullptr, nullptr) : 0;
        if ((units && !bytes) || uint32_t(bytes) >= item->capacity)
            return E_INVALIDARG;
        if (bytes && !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, int(units),
                                         item->input, bytes, nullptr, nullptr))
            return E_INVALIDARG;
        item->input[bytes] = 0;
        if (item->secret && uint32_t(bytes) < item->inputBytes)
            SecureZeroMemory(item->input + bytes + 1, item->inputBytes - uint32_t(bytes));
        view_->editChanged(item->click, item->tag);
        return S_OK;
    }

private:
    static HRESULT noText(BSTR *out) noexcept {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        return S_FALSE;
    }
};
}

LRESULT JuiWindow::accessibility(WPARAM word) noexcept {
    if (!accessible)
        accessible = new (std::nothrow) AccessibleView(*this);
    return accessible ? LresultFromObject(__uuidof(IAccessible), word, accessible) : 0;
}

void JuiWindow::detachAccessibility() noexcept {
    if (accessible) {
        static_cast<AccessibleView *>(accessible)->detach();
        accessible->Release();
        accessible = nullptr;
    }
}

void JuiWindow::accessibilityEvent(DWORD event, jui::Index node) noexcept {
    if (accessible && handle && (node == jui::none || node < view.nodes.size()))
        NotifyWinEvent(event, handle, OBJID_CLIENT, node == jui::none ? CHILDID_SELF : LONG(node));
}
