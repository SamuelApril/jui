#include "Window.h"
#include <algorithm>

namespace {
constexpr wchar_t property[]=L"Juicer.JUI.ModalOwners";
// The original enabled bit belongs to the owner, not the first modal. Sibling
// modals may close in either order; the last reference restores that bit.
uintptr_t ownership(HWND hwnd) noexcept {return reinterpret_cast<uintptr_t>(GetPropW(hwnd,property));}
void changed(HWND owner,HWND source) noexcept {
    RedrawWindow(owner,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    NotifyWinEvent(EVENT_OBJECT_STATECHANGE,owner,OBJID_CLIENT,CHILDID_SELF);
    NMHDR notice{source,0,JUI_WIN32_MODAL_CHANGED};
    SendMessageW(owner,WM_NOTIFY,0,reinterpret_cast<LPARAM>(&notice));
}
}
int jui_win32_modal_blocks(void *owner) {return owner && ownership(static_cast<HWND>(owner))!=0;}
int jui_win32_wait_modal(JuiWindow *window) {
    if (!window || window->owner != GetCurrentThreadId() || window->inCallback || window->parent)
        return JUI_INVALID_VIEW;
    MSG msg{};
    while (window->handle) {
        const int result = GetMessageW(&msg, nullptr, 0, 0);
        if (result < 0) return JUI_PLATFORM_ERROR;
        if (!result) {
            PostQuitMessage(int(msg.wParam));
            return JUI_CANCELLED;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return JUI_OK;
}
bool jui::enabledWindow(HWND window) noexcept {
    while(window) {
        if(!IsWindowEnabled(window) || ownership(window)) return false;
        if(!(GetWindowLongPtrW(window,GWL_STYLE)&WS_CHILD)) return true;
        window=GetParent(window);
    }
    return false;
}
void JuiWindow::restoreModal() noexcept {
    for(auto at=modalOwners.rbegin();at!=modalOwners.rend();++at) {
        const auto hwnd=*at;if(!IsWindow(hwnd)) continue;
        const auto value=ownership(hwnd),references=value>>1;
        if(references>1) SetPropW(hwnd,property,reinterpret_cast<HANDLE>(value-2));
        else RemovePropW(hwnd,property);
        if(references==1 && (value&1)) EnableWindow(hwnd,TRUE);
        changed(hwnd,handle);
    }
    modalOwners.clear();
}
void JuiWindow::yieldActivation() noexcept {
    // Hiding or destroying the active window makes Windows choose the next
    // window itself. After an owned popup (a choice list) has been active,
    // that choice can skip the owner and land in another process, sending the
    // application behind it. Activate the nearest enabled, visible owner first.
    if(!handle || parent || GetActiveWindow()!=handle) return;
    for(auto owner=GetWindow(handle,GW_OWNER);owner;owner=GetWindow(owner,GW_OWNER))
        if(IsWindowVisible(owner) && IsWindowEnabled(owner) && !IsIconic(owner)) {SetActiveWindow(owner);return;}
}
int jui_win32_modal(JuiWindow *window,int enabled) {
    if(!window || window->owner!=GetCurrentThreadId() || !window->handle || window->inCallback) return JUI_INVALID_VIEW;
    if(!enabled) {window->restoreModal();return JUI_OK;}
    if(!window->modalOwners.empty()) return JUI_OK;
    try {
        std::vector<HWND> owners;auto owner=window->topOwner;
        for(unsigned depth=0;owner && depth<48;++depth) {
            if(GetWindowThreadProcessId(owner,nullptr)!=GetCurrentThreadId() ||
                std::find(owners.begin(),owners.end(),owner)!=owners.end()) return JUI_INVALID_VIEW;
            owners.push_back(owner);owner=GetWindow(owner,GW_OWNER);
        }
        if(owner) return JUI_INVALID_VIEW;
        window->modalOwners.reserve(owners.size());
        for(auto hwnd:owners) {
            const auto prior=ownership(hwnd);
            const auto next=prior?prior+2:uintptr_t(2|(IsWindowEnabled(hwnd)?1:0));
            if(!SetPropW(hwnd,property,reinterpret_cast<HANDLE>(next))) {window->restoreModal();return JUI_PLATFORM_ERROR;}
            window->modalOwners.push_back(hwnd);EnableWindow(hwnd,FALSE);changed(hwnd,window->handle);
        }
        return JUI_OK;
    }catch(...) {window->restoreModal();return JUI_PLATFORM_ERROR;}
}
