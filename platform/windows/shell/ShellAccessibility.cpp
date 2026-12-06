#include "Shell.h"
#include <new>

namespace {
// One small MSAA provider exposes the caption and three simple child buttons.
// A retained assistive client becomes detached before the host is destroyed.
class CaptionAccessible final : public IAccessible {
    JuiShell *shell;
    volatile LONG references = 1;
    bool valid(VARIANT id) const { return shell && id.vt == VT_I4 && id.lVal >= 0 && id.lVal <= 3; }
    static HRESULT noText(BSTR *out) { if(!out)return E_POINTER;*out=nullptr;return S_FALSE; }
    static void number(VARIANT *out,LONG value) { VariantInit(out);out->vt=VT_I4;out->lVal=value; }
public:
    explicit CaptionAccessible(JuiShell *s):shell(s){}
    void detach(){shell=nullptr;}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void **out) override {
        if(!out)return E_POINTER;*out=nullptr;
        if(id!=__uuidof(IUnknown)&&id!=__uuidof(IDispatch)&&id!=__uuidof(IAccessible))return E_NOINTERFACE;
        *out=static_cast<IAccessible*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ULONG(InterlockedIncrement(&references));}
    ULONG STDMETHODCALLTYPE Release() override {const auto count=InterlockedDecrement(&references);if(!count)delete this;return ULONG(count);}
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT *out) override {if(!out)return E_POINTER;*out=0;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT,LCID,ITypeInfo **out) override {if(out)*out=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID,LPOLESTR*,UINT,LCID,DISPID*) override {return DISP_E_UNKNOWNNAME;}
    HRESULT STDMETHODCALLTYPE Invoke(DISPID,REFIID,LCID,WORD,DISPPARAMS*,VARIANT*,EXCEPINFO*,UINT*) override {return DISP_E_MEMBERNOTFOUND;}
    HRESULT STDMETHODCALLTYPE get_accParent(IDispatch **out) override {
        if(!out)return E_POINTER;*out=nullptr;
        return shell?AccessibleObjectFromWindow(shell->window,OBJID_WINDOW,__uuidof(IDispatch),reinterpret_cast<void**>(out)):S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE get_accChildCount(long *out) override {if(!out)return E_POINTER;*out=shell?3:0;return S_OK;}
    HRESULT STDMETHODCALLTYPE get_accChild(VARIANT id,IDispatch **out) override {if(!out)return E_POINTER;*out=nullptr;return valid(id)?S_FALSE:E_INVALIDARG;}
    HRESULT STDMETHODCALLTYPE get_accName(VARIANT id,BSTR *out) override {
        if(!out)return E_POINTER;*out=nullptr;if(!valid(id))return E_INVALIDARG;
        const wchar_t *names[]{shell->title.c_str(),L"Minimize",IsZoomed(shell->window)?L"Restore":L"Maximize",L"Close"};
        *out=SysAllocString(names[id.lVal]);return *out?S_OK:E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE get_accRole(VARIANT id,VARIANT *out) override {
        if(!out)return E_POINTER;VariantInit(out);if(!valid(id))return E_INVALIDARG;
        number(out,id.lVal?ROLE_SYSTEM_PUSHBUTTON:ROLE_SYSTEM_TITLEBAR);return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accState(VARIANT id,VARIANT *out) override {
        if(!out)return E_POINTER;VariantInit(out);if(!valid(id))return E_INVALIDARG;
        LONG state=IsWindowEnabled(shell->window)?0:STATE_SYSTEM_UNAVAILABLE;
        if(!IsWindowVisible(shell->window))state|=STATE_SYSTEM_INVISIBLE;
        if(id.lVal&&shell->pressed==id.lVal-1)state|=STATE_SYSTEM_PRESSED;
        if(id.lVal&&shell->hovered==id.lVal-1)state|=STATE_SYSTEM_HOTTRACKED;
        number(out,state);return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accValue(VARIANT,BSTR *out) override {return noText(out);}
    HRESULT STDMETHODCALLTYPE get_accDescription(VARIANT,BSTR *out) override {return noText(out);}
    HRESULT STDMETHODCALLTYPE get_accHelp(VARIANT,BSTR *out) override {return noText(out);}
    HRESULT STDMETHODCALLTYPE get_accKeyboardShortcut(VARIANT id,BSTR *out) override {
        if(!out)return E_POINTER;*out=nullptr;if(!valid(id))return E_INVALIDARG;
        if(id.lVal!=3)return S_FALSE;*out=SysAllocString(L"Alt+F4");return *out?S_OK:E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE get_accHelpTopic(BSTR *out,VARIANT,long *topic) override {if(topic)*topic=0;return noText(out);}
    HRESULT STDMETHODCALLTYPE get_accFocus(VARIANT *out) override {if(!out)return E_POINTER;VariantInit(out);return S_FALSE;}
    HRESULT STDMETHODCALLTYPE get_accSelection(VARIANT *out) override {return get_accFocus(out);}
    HRESULT STDMETHODCALLTYPE get_accDefaultAction(VARIANT id,BSTR *out) override {
        if(!out)return E_POINTER;*out=nullptr;if(!valid(id)||!id.lVal)return S_FALSE;
        *out=SysAllocString(L"Press");return *out?S_OK:E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE accSelect(long,VARIANT) override {return S_FALSE;}
    HRESULT STDMETHODCALLTYPE accLocation(long *x,long *y,long *w,long *h,VARIANT id) override {
        if(!x||!y||!w||!h)return E_POINTER;*x=*y=*w=*h=0;if(!valid(id))return E_INVALIDARG;
        RECT r=id.lVal?shell->button(int(id.lVal)-1):RECT{0,0,LONG(shell->width),LONG(shell->captionHeight)};
        MapWindowPoints(shell->window,nullptr,reinterpret_cast<POINT*>(&r),2);
        *x=r.left;*y=r.top;*w=r.right-r.left;*h=r.bottom-r.top;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accNavigate(long dir,VARIANT id,VARIANT *out) override {
        if(!out)return E_POINTER;VariantInit(out);if(!valid(id))return E_INVALIDARG;
        LONG next=0;
        if(!id.lVal&&dir==NAVDIR_FIRSTCHILD)next=1;
        else if(!id.lVal&&dir==NAVDIR_LASTCHILD)next=3;
        else if(id.lVal&&dir==NAVDIR_NEXT)next=id.lVal+1;
        else if(id.lVal&&dir==NAVDIR_PREVIOUS)next=id.lVal-1;
        if(next<1||next>3)return S_FALSE;number(out,next);return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accHitTest(long x,long y,VARIANT *out) override {
        if(!out)return E_POINTER;VariantInit(out);if(!shell)return S_FALSE;
        POINT p{x,y};ScreenToClient(shell->window,&p);
        if(p.x<0||p.y<0||p.x>=LONG(shell->width)||p.y>=LONG(shell->captionHeight))return S_FALSE;
        number(out,shell->buttonAt(p)+1);return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accDoDefaultAction(VARIANT id) override {
        if(!valid(id)||!id.lVal)return E_INVALIDARG;
        if(!IsWindowEnabled(shell->window))return E_ACCESSDENIED;
        const WPARAM commands[]{SC_MINIMIZE,IsZoomed(shell->window)?SC_RESTORE:SC_MAXIMIZE,SC_CLOSE};
        // Post actions so an accessibility query cannot destroy its own provider.
        PostMessageW(shell->window,WM_SYSCOMMAND,commands[id.lVal-1],0);return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_accName(VARIANT,BSTR) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_accValue(VARIANT,BSTR) override {return E_NOTIMPL;}
};
}
LRESULT JuiShell::accessibility(WPARAM word) noexcept {
    if(!accessible)accessible=new(std::nothrow) CaptionAccessible(this);
    return accessible?LresultFromObject(__uuidof(IAccessible),word,accessible):0;
}
void JuiShell::detachAccessibility() noexcept {
    if(accessible){static_cast<CaptionAccessible*>(accessible)->detach();accessible->Release();accessible=nullptr;}
}
