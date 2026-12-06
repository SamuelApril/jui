#include <jui.h>
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <memory>
#include <new>
#include <string>

struct JuiTooltip {
    HWND owner = nullptr, window = nullptr;
    DWORD thread = GetCurrentThreadId();
    std::wstring text;
    bool card = false;
};

namespace {
LRESULT CALLBACK tipProcedure(HWND hwnd, UINT msg, WPARAM word, LPARAM param, UINT_PTR id, DWORD_PTR state) {
    if (msg == WM_NCDESTROY) {
        auto &tip = *reinterpret_cast<JuiTooltip *>(state);
        tip.window = tip.owner = nullptr;
        RemoveWindowSubclass(hwnd, tipProcedure, id);
    }
    return DefSubclassProc(hwnd, msg, word, param);
}
bool attach(JuiTooltip &tip, HWND owner) {
    // The system may already have retired the popup along with its previous owner.
    if (tip.window && tip.owner == owner) return true;
    if (tip.window) DestroyWindow(tip.window);
    static const bool initialized = [] {
        const INITCOMMONCONTROLSEX classes{sizeof(classes), ICC_WIN95_CLASSES};
        return InitCommonControlsEx(&classes) != FALSE;
    }();
    if (!initialized) return false;
    auto window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) return false;
    if (!SetWindowSubclass(window, tipProcedure, 1, reinterpret_cast<DWORD_PTR>(&tip))) {
        DestroyWindow(window);
        return false;
    }
    tip.owner = owner;
    tip.window = window;
    return true;
}
}

void jui_tooltip_hide(JuiTooltip *tip) {
    if (!tip || tip->thread != GetCurrentThreadId() || tip->text.empty()) return;
    if (tip->window) {
        TOOLINFOW tool{sizeof(tool), 0, tip->owner, 1};
        SendMessageW(tip->window, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
    tip->text.clear();
}
void jui_tooltip_destroy(JuiTooltip *tip) {
    if (!tip || tip->thread != GetCurrentThreadId()) return;
    if (tip->window) DestroyWindow(tip->window);
    delete tip;
}
static JgeStatus setTooltip(void *window, JuiTooltip **slot, const char *text, JgeRect rect,
                            int32_t x, int32_t y, bool card) {
    const auto owner = static_cast<HWND>(window);
    if (!slot || !owner || !text || !*text || !rect.width || !rect.height ||
        uint64_t(rect.x) + rect.width > LONG_MAX || uint64_t(rect.y) + rect.height > LONG_MAX) return JGE_INVALID_ARGUMENT;
    if (GetWindowThreadProcessId(owner, nullptr) != GetCurrentThreadId() ||
        (*slot && (*slot)->thread != GetCurrentThreadId())) return JGE_WRONG_THREAD;
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
    if (!length) return JGE_INVALID_ARGUMENT;
    if (!*slot) *slot = new (std::nothrow) JuiTooltip{};
    if (!*slot) return JGE_OUT_OF_MEMORY;
    auto &tip = **slot;
    jui_tooltip_hide(&tip);
    const bool sameOwner = tip.window && tip.owner == owner;
    if (!attach(tip, owner)) return JGE_PLATFORM_ERROR;
    if (!sameOwner || card != tip.card) {
        // Common controls ignore custom colors while visual styles own the tooltip.
        SetWindowTheme(tip.window, card ? L"" : nullptr, card ? L"" : nullptr);
        tip.card = card;
    }
    if (card) {
        const auto tone = [](const char *role, int fallback) {
            uint32_t rgba = 0;
            return jui_theme_color(role, &rgba) ? RGB(rgba >> 24, rgba >> 16, rgba >> 8) : GetSysColor(fallback);
        };
        SendMessageW(tip.window, TTM_SETTIPBKCOLOR, tone("hover-card", COLOR_INFOBK), 0);
        SendMessageW(tip.window, TTM_SETTIPTEXTCOLOR, tone("hover-card-ink", COLOR_INFOTEXT), 0);
    }
    try { tip.text.resize(size_t(length)); }
    catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, tip.text.data(), length)) return JGE_INVALID_ARGUMENT;
    TOOLINFOW item{sizeof(item), TTF_SUBCLASS | TTF_TRANSPARENT, owner, 1};
    item.rect = {LONG(rect.x), LONG(rect.y), LONG(rect.x + rect.width), LONG(rect.y + rect.height)};
    item.lpszText = tip.text.data();
    SendMessageW(tip.window, TTM_SETMAXTIPWIDTH, 0, MulDiv(440, int(GetDpiForWindow(owner)), 96));
    if (!SendMessageW(tip.window, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&item))) return JGE_PLATFORM_ERROR;
    // Registration occurs during the triggering move. Relay that event once so
    // a stationary pointer still matures into a tooltip at the system delay.
    MSG hover{owner, WM_MOUSEMOVE, 0, MAKELPARAM(x, y)};
    SendMessageW(tip.window, TTM_RELAYEVENT, 0, reinterpret_cast<LPARAM>(&hover));
    return JGE_OK;
}

JgeStatus jui_win32_tooltip_set(void *window, JuiTooltip **slot, const char *text, JgeRect rect, int32_t x, int32_t y) {
    return setTooltip(window, slot, text, rect, x, y, false);
}

JgeStatus jui_win32_tooltip_card_set(void *window, JuiTooltip **slot, const char *text, JgeRect rect, int32_t x, int32_t y) {
    return setTooltip(window, slot, text, rect, x, y, true);
}
