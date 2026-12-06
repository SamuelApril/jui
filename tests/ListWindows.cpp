#include "host/Window.h"
#include "Capture.h"
#include <oleacc.h>
#include <cstdio>
#include <cstring>
#include <dwmapi.h>

#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"list line %d: %s\n",__LINE__,#x);return 1;}} while(0)
namespace {
struct State {
    uint32_t selected=JUI_NO_SELECTION,last=JUI_NO_SELECTION,reads=0,toggles=0,copies=0;
    float scroll=0,x=0;
    uint64_t revision=0;
    char label[80]{};
    bool callbackValid=true,closeOnCopy=false;
};
int row(void *state,uint32_t index,JuiListRow *out) {
    auto &s=*static_cast<State *>(state);++s.reads;
    const auto length=std::snprintf(s.label,sizeof(s.label),"Row %06u - virtual item",index);
    *out={s.label,uint32_t(length),uint32_t(JUI_ROW_CHECKABLE|((index&1)?JUI_ROW_CHECKED:0)|(index==3?JUI_ROW_DISABLED:0))};
    return 1;
}
void action(void *state,uint32_t index,uint32_t kind) {
    auto &s=*static_cast<State *>(state);s.callbackValid &= jui_state()==state && jui_event_tag()==72;
    s.last=index;
    if(kind==JUI_LIST_TOGGLE) {++s.toggles;++s.revision;}
    if(kind==JUI_LIST_COPY) {++s.copies;if(s.closeOnCopy) jui_close();}
}
void noop() {}
void screen() {
    auto &s=*static_cast<State *>(jui_state());jui_window_size(440,340);
    JuiListModel model{sizeof(model),JUI_ABI_VERSION,100000,24,s.revision,&s,row,action,0,&s.x,1200};
    jui_list("Virtual rows",&model,&s.selected,&s.scroll);jui_tag(72);jui_fill();
    jui_button("Done",noop);
}
void nested() {jui_text("Nested modal");}
void pump() {MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}}
struct Fixture {JuiWindow *window=nullptr,*inner=nullptr;~Fixture(){jui_win32_destroy(inner);jui_win32_destroy(window);}};
VARIANT id(LONG n) {VARIANT result{};result.vt=VT_I4;result.lVal=n;return result;}
}
int checkNativeLists(HWND owner) {
    State state;Fixture fixture;
    const JuiWin32Window desc{sizeof(desc),JUI_ABI_VERSION,owner,"Virtual list fixture",screen,&state,320,220};
    CHECK(jui_win32_open(&desc,&fixture.window)==JUI_OK);
    auto &window=*fixture.window;const auto hwnd=window.handle;
    CHECK(window.view.nodes.size()==3 && window.view.models.size()==1 && window.view.text.size()<100);
    CHECK(state.reads<100); // Opening does not enumerate the 100,000-row model.
    CHECK(jui_win32_modal(&window,1)==JUI_OK && !IsWindowEnabled(owner));
    const JuiWin32Window inner{sizeof(inner),JUI_ABI_VERSION,hwnd,"Nested list fixture",nested,nullptr,200,100};
    CHECK(jui_win32_open(&inner,&fixture.inner)==JUI_OK && jui_win32_modal(fixture.inner,1)==JUI_OK);
    CHECK(!IsWindowEnabled(hwnd) && !IsWindowEnabled(owner));
    jui_win32_destroy(fixture.inner);fixture.inner=nullptr;
    CHECK(IsWindowEnabled(hwnd) && !IsWindowEnabled(owner));
    IAccessible *accessible=nullptr;
    CHECK(AccessibleObjectFromWindow(hwnd,OBJID_CLIENT,IID_IAccessible,reinterpret_cast<void **>(&accessible))==S_OK);
    LONG count=0;CHECK(accessible->get_accChildCount(&count)==S_OK && count==100002);
    const LONG first=LONG(window.view.nodes.size());
    VARIANT stateValue{};CHECK(accessible->get_accState(id(first+99999),&stateValue)==S_OK && (stateValue.lVal&STATE_SYSTEM_OFFSCREEN));
    BSTR name=nullptr;CHECK(accessible->get_accName(id(first+99999),&name)==S_OK && std::wcsstr(name,L"099999"));SysFreeString(name);
    CHECK(accessible->accSelect(SELFLAG_TAKEFOCUS|SELFLAG_TAKESELECTION,id(first+99999))==S_OK);
    CHECK(state.selected==99999 && state.scroll>2000000 && state.last==99999);
    VARIANT selected{};CHECK(accessible->get_accSelection(&selected)==S_OK && selected.lVal==first+99999);
    CHECK(accessible->get_accState(id(first+99999),&stateValue)==S_OK && !(stateValue.lVal&STATE_SYSTEM_OFFSCREEN));
    CHECK(accessible->accDoDefaultAction(id(first+3))==E_INVALIDARG && state.toggles==0);
    SendMessageW(hwnd,WM_KEYDOWN,VK_HOME,0);CHECK(state.selected==0 && state.scroll==0);
    SendMessageW(hwnd,WM_KEYDOWN,VK_SPACE,0);SendMessageW(hwnd,WM_KEYUP,VK_SPACE,0);
    CHECK(state.toggles==1 && state.last==0 && state.callbackValid);
    for(unsigned i=0;i<220;++i) {
        window.scroll(1,float((i*997)%100000)*24);
        CHECK(window.status==JUI_OK && window.handle && window.view.nodes.size()==3);
    }
    CHECK(state.reads<15000); // Work scales with visited viewports, not total rows.
    SendMessageW(hwnd,WM_KEYDOWN,VK_HOME,0);
    const auto &box=window.view.nodes[1].box;
    POINT point{LONG((box.x+20)*window.scale),LONG((box.y+20)*window.scale)};ClientToScreen(hwnd,&point);
    SendMessageW(hwnd,WM_MOUSEHWHEEL,MAKEWPARAM(0,120),MAKELPARAM(point.x,point.y));
    CHECK(state.x>0);
    SendMessageW(hwnd,WM_MOUSEHWHEEL,MAKEWPARAM(0,-120),MAKELPARAM(point.x,point.y));CHECK(state.x==0);
    // A rapid sequence of viewport changes can end while the swapchain still
    // owns its previous present. Drain the already implemented frame retry
    // before sampling desktop pixels.
    for (unsigned i = 0; i < 16 && (window.dirty || window.prepared); ++i) {
        UpdateWindow(hwnd);
        DwmFlush();
        pump();
    }
    CHECK(window.status == JUI_OK && !window.dirty && !window.prepared);
    // DWM can still animate a newly opened window after Present succeeds.
    // The composed client rectangle must reach its final position before
    // the original exact selection-pixel assertion can pass.
    Capture image;
    const auto deadline = GetTickCount64() + 600;
    uint32_t selection = 0;
    do {
        DwmFlush();
        CHECK(image.read(hwnd));
        selection = image.rgb(unsigned((box.x+5)*window.scale),unsigned((box.y+3)*window.scale));
        if (selection == 0x31547a) break;
        pump();
        Sleep(10);
    } while (GetTickCount64() < deadline);
    CHECK(selection == 0x31547a);
    BYTE keys[256]{};CHECK(GetKeyboardState(keys));BYTE modified[256];std::memcpy(modified,keys,sizeof(keys));modified[VK_CONTROL]=0x80;
    CHECK(SetKeyboardState(modified));state.closeOnCopy=true;SendMessageW(hwnd,WM_KEYDOWN,'C',0);SetKeyboardState(keys);pump();
    CHECK(state.copies==1 && state.callbackValid && !window.handle && IsWindowEnabled(owner));
    CHECK(accessible->get_accChildCount(&count)==S_OK && count==0);accessible->Release();
    // A common owner must recover even when sibling modals close out of order.
    Fixture sibling;
    const JuiWin32Window sharedOwner{sizeof(sharedOwner),JUI_ABI_VERSION,owner,"Sibling modal fixture",nested,nullptr,200,100};
    CHECK(jui_win32_open(&sharedOwner,&fixture.inner)==JUI_OK && jui_win32_modal(fixture.inner,1)==JUI_OK);
    CHECK(jui_win32_open(&sharedOwner,&sibling.window)==JUI_OK && jui_win32_modal(sibling.window,1)==JUI_OK);
    jui_win32_destroy(fixture.inner);fixture.inner=nullptr;CHECK(!IsWindowEnabled(owner));
    jui_win32_destroy(sibling.window);sibling.window=nullptr;CHECK(IsWindowEnabled(owner));
    std::printf("PASS: 100000 virtual rows, %u row reads, 3 nodes, bounded scroll cache, MSAA, keyboard/copy, nested modality\n",state.reads);
    return 0;
}
