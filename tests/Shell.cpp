#include <jui.h>
#include <windows.h>
#include <oleacc.h>
#include <cstdio>
#include <stdexcept>
#include <thread>
#include <array>
#include <cmath>

namespace {
void check(bool value,const char *message){if(!value)throw std::runtime_error(message);}
struct State {JuiShell *shell=nullptr;bool allow=false;int requests=0,closed=0;};
int event(void *data,uint32_t kind) {
    auto &state=*static_cast<State*>(data);
    if(kind==JUI_SHELL_CLOSE_REQUEST){++state.requests;return state.allow;}
    if(kind==JUI_SHELL_CLOSED)++state.closed;
    return 1;
}
void pump() {
    // Bound the real message-loop work; frame retries stay demand driven.
    const auto deadline=GetTickCount64()+150;
    do {MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
        MsgWaitForMultipleObjects(0,nullptr,FALSE,5,QS_ALLINPUT);
    }while(GetTickCount64()<deadline);
}

void checkSplit(HWND owner) {
    struct Split {
        JuiSplitItem panes[2]{{150, 40}, {184, 40}};
        unsigned start = 0, stop = 0, moved = 0, activated = 0;
        bool enabled = true;
        void layout() { jui_split_layout_pinned(panes, 340, 6, 0, 250, 0); }
    } state;
    // A short host clamps the pane while a later expansion restores its
    // preferred size. Explicitly hidden panes also remove the divider.
    jui_split_layout_pinned(state.panes, 110, 6, 0, 250, 0);
    check(state.panes[0].extent == 64 && state.panes[0].preferred == 150, "Pinned splitter lost its preferred size");
    jui_split_layout_pinned(state.panes, 340, 6, 0, 250, 1);
    check(state.panes[0].extent == 0 && state.panes[1].extent == 340 && state.panes[1].offset == 0,
          "Hidden split pane left a divider");
    state.layout();
    check(state.panes[0].extent == 150, "Pinned splitter failed to restore");

    struct NativeChild {
        HWND window;
        ~NativeChild() { if (window) DestroyWindow(window); }
    } host{CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE, 10, 90, 425, 225,
        owner, nullptr, GetModuleHandleW(nullptr), nullptr)};
    check(host.window != nullptr, "Could not create a native split host");
    jui::SplitInput split({&state,
        [](void *data) {
            auto &model = *static_cast<Split *>(data);
            return jui::SplitInput::View{model.panes, 2, 340, 180, 1.25, true};
        },
        [](void *data, size_t) { return static_cast<Split *>(data)->enabled; },
        nullptr,
        [](void *data) { auto &model = *static_cast<Split *>(data); ++model.moved; model.layout(); },
        [](void *data, bool active) {
            auto &model = *static_cast<Split *>(data);
            if (active) ++model.start;
            else ++model.stop;
        },
        [](void *data, size_t) { ++static_cast<Split *>(data)->activated; },
        nullptr});
    check(split.attach(host.window), "JUI split input did not attach");
    split.setCoalescing(true);
    const auto mouse = [&](UINT event, int logicalX, WPARAM buttons) {
        SendMessageW(host.window, event, buttons, MAKELPARAM(std::lround(logicalX * 1.25), 50));
    };
    jui::SplitInput::Grip grip{};
    check(split.grip(1, grip) && grip.x == 151.5 && grip.height == 40 && !grip.highlighted,
          "Splitter grip does not match its active divider");
    mouse(WM_LBUTTONDOWN, 153, MK_LBUTTON);
    check(GetCapture() == host.window && state.start == 1, "Splitter failed to acquire capture");
    mouse(WM_MOUSEMOVE, 165, MK_LBUTTON);
    mouse(WM_LBUTTONUP, 177, 0);
    check(state.panes[0].extent == 174 && state.stop == 1 && GetCapture() != host.window,
          "Splitter did not apply the final pointer position");
    mouse(WM_LBUTTONDBLCLK, 177, MK_LBUTTON);
    check(state.activated == 1, "Splitter did not dispatch divider activation");
    mouse(WM_LBUTTONDOWN, 177, MK_LBUTTON);
    SendMessageW(host.window, WM_CANCELMODE, 0, 0);
    check(state.start == 2 && state.stop == 2 && GetCapture() != host.window,
          "Splitter retained capture after cancellation");
    check(split.resizeDivider(1, -14) && state.panes[0].extent == 160, "Direct divider resize failed");
    state.enabled = false;
    check(!split.resizeDivider(1, 10) && !split.grip(1, grip), "Disabled divider exposed an active grip");
}
}
int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    State state;IAccessible *accessible=nullptr;
    try {
        JuiShellDesc desc{sizeof desc,JUI_ABI_VERSION,"JUI shell test",640,480,320,240,44,nullptr,&state,event,nullptr};
        auto invalid=desc;invalid.caption_height=0;
        check(jui_shell_create(&invalid,&state.shell)==JGE_INVALID_ARGUMENT&&!state.shell,"Invalid shell descriptor accepted");
        check(jui_shell_create(&desc,&state.shell)==JGE_OK&&state.shell,"JUI shell creation failed");
        const auto hwnd=static_cast<HWND>(jui_shell_hwnd(state.shell));check(hwnd&&!IsWindowVisible(hwnd),"Shell was not created hidden");
        const auto content=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,44,80,24,hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
        check(content&&jui_shell_focus(state.shell,content)==JGE_OK,"Shell did not accept its native focus target");
        check(jui_shell_focus(state.shell,GetDesktopWindow())==JGE_INVALID_ARGUMENT,"Shell accepted foreign focus ownership");
        // A complete one-pixel red BMP exercises native resource decoding without
        // relying on application assets or a Qt image plugin in this fixture.
        std::array<unsigned char,58> bitmap{};
        bitmap[0]='B';bitmap[1]='M';bitmap[2]=58;bitmap[10]=54;bitmap[14]=40;
        bitmap[18]=bitmap[22]=bitmap[26]=1;bitmap[28]=24;bitmap[34]=4;bitmap[56]=255;
        JuiRasterThumbnail thumbnail{sizeof(thumbnail), JUI_ABI_VERSION, bitmap.data(),
            bitmap.size(), 8, 4, 2, false};
        std::array<uint8_t, 16> pixels{};
        uint32_t decodedWidth = 0, decodedHeight = 0;
        check(jui_raster_thumbnail(&thumbnail, pixels.data(), pixels.size(),
                  &decodedWidth, &decodedHeight) == JGE_OK && decodedWidth == 2 && decodedHeight == 2 &&
                  pixels[0] == 0 && pixels[1] == 0 && pixels[2] == 255 && pixels[3] == 255,
              "Native thumbnail lost its aspect ratio or premultiplied BGRA pixels");
        thumbnail.stretch = true;
        check(jui_raster_thumbnail(&thumbnail, pixels.data(), pixels.size(),
                  &decodedWidth, &decodedHeight) == JGE_LIMIT && decodedWidth == 2 && decodedHeight == 2,
              "Native thumbnail accepted a short output buffer");
        const JuiShellImage images[]{{sizeof(JuiShellImage),JUI_ABI_VERSION,bitmap.data(),uint32_t(bitmap.size()),20},
                                    {sizeof(JuiShellImage),JUI_ABI_VERSION,bitmap.data(),uint32_t(bitmap.size()),14}};
        check(jui_shell_artwork_images(state.shell,images,2,10)==JGE_OK,"Native artwork row did not decode and upload");
        auto invalidImage=images[0];invalidImage.byte_count=1;
        check(jui_shell_artwork_images(state.shell,&invalidImage,1,0)==JGE_INVALID_ARGUMENT,"Invalid encoded artwork was accepted");
        JgeStatus other=JGE_OK;std::thread worker([&]{other=jui_shell_show(state.shell,JUI_SHELL_NORMAL);});worker.join();
        check(other==JGE_WRONG_THREAD,"Shell accepted a foreign-thread operation");
        check(jui_shell_show(state.shell,JUI_SHELL_NORMAL)==JGE_OK,"Shell show failed");pump();
        checkSplit(hwnd);
        JuiShellInfo info{sizeof info,JUI_ABI_VERSION};
        check(jui_shell_info(state.shell,&info)==JGE_OK&&info.visible&&info.presented_frames&&info.graphics_status==JGE_OK,"Shell did not present a JGE frame");
        RECT outer{}, client{};
        check(GetWindowRect(hwnd, &outer) && GetClientRect(hwnd, &client), "Shell geometry unavailable");
        const auto resize = jui_win32_resize_frame(info.dpi);
        const auto middle = (outer.top + outer.bottom) / 2;
        // The same border reserved beside the client must reach native hit testing.
        check(resize.width > 0 && resize.height > 0 &&
              outer.right - outer.left - client.right == resize.width * 2 &&
              SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(outer.left + resize.width - 1, middle)) == HTLEFT &&
              SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(outer.left + resize.width, middle)) == HTCLIENT,
              "Native resize frame disagrees with shell placement or hit testing");
        const auto beforeMinimize=info;
        jui_shell_show(state.shell,JUI_SHELL_MINIMIZED);pump();jui_shell_info(state.shell,&info);
        check(info.minimized&&info.width==beforeMinimize.width&&info.height==beforeMinimize.height,"Minimize discarded the usable content layout");
        jui_shell_activate(state.shell);pump();jui_shell_info(state.shell,&info);check(!info.minimized,"Shell activation did not restore from minimize");
        check(GetFocus()==content,"Native focus did not return to content after restore");
        check(SUCCEEDED(AccessibleObjectFromWindow(hwnd,OBJID_TITLEBAR,__uuidof(IAccessible),reinterpret_cast<void**>(&accessible)))&&accessible,"Caption accessibility unavailable");
        long children=0;accessible->get_accChildCount(&children);check(children==3,"Caption buttons missing");
        VARIANT maximum{};maximum.vt=VT_I4;maximum.lVal=2;check(accessible->accDoDefaultAction(maximum)==S_OK,"Accessible maximize failed");pump();
        check(IsZoomed(hwnd),"Accessible maximize did not reach Windows");jui_shell_enable(state.shell,0);
        check(accessible->accDoDefaultAction(maximum)==E_ACCESSDENIED,"Disabled caption accepted accessible action");
        SendMessageW(hwnd,WM_SYSCOMMAND,SC_RESTORE,0);check(IsZoomed(hwnd),"Disabled shell accepted system command");jui_shell_enable(state.shell,1);
        jui_shell_close(state.shell);pump();check(state.requests==1&&!state.closed&&IsWindowVisible(hwnd),"Shell ignored close veto");
        state.allow=true;jui_shell_close(state.shell);pump();check(state.requests==2&&state.closed==1&&!IsWindowVisible(hwnd),"Accepted close did not hide and notify");
        // A retained assistive client must become detached before native teardown.
        check(jui_shell_destroy(state.shell)==JGE_OK,"Shell destruction failed");state.shell=nullptr;
        accessible->get_accChildCount(&children);check(children==0,"Retained provider still borrows destroyed shell");accessible->Release();accessible=nullptr;
        std::puts("PASS: shell C API, ownership, JGE presentation, accessibility, modal blocking and close veto");CoUninitialize();return 0;
    }catch(const std::exception &error){
        std::fprintf(stderr,"FAIL: %s\n",error.what());if(accessible)accessible->Release();if(state.shell)jui_shell_destroy(state.shell);CoUninitialize();return 1;
    }
}
