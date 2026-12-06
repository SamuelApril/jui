#include "Input.h"
#include <initializer_list>

namespace jui::input {
namespace {
// Bit 2 asks Windows not to consume the keyboard layout's dead-key state.
// TranslateMessage still produces the normal text packet after this event.
uint32_t logicalKey(const JuiInputEvent &event, char (&utf8)[32]) noexcept {
    BYTE keys[256]{};
    if (!GetKeyboardState(keys)) return 0;
    if (!(event.modifiers & JUI_MOD_ALT_GRAPH)) {
        for (const auto vk : {VK_CONTROL, VK_LCONTROL, VK_RCONTROL, VK_MENU, VK_LMENU, VK_RMENU})
            keys[vk] &= 0x7f;
    }
    wchar_t wide[8]{};
    const auto length = ToUnicodeEx(event.data.key.key, event.data.key.scan_code,
                                    keys, wide, 8, 4, GetKeyboardLayout(0));
    if (length <= 0 || wide[0] < 32) return 0;
    return uint32_t(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, length,
                                        utf8, sizeof(utf8), nullptr, nullptr));
}
} // namespace
uint32_t modifiers() noexcept {
    const auto down = [](int key) { return GetKeyState(key) < 0; };
    const bool control = down(VK_CONTROL), alt = down(VK_MENU);
    return (down(VK_SHIFT) ? JUI_MOD_SHIFT : 0u) |
           (control ? JUI_MOD_CONTROL : 0u) | (alt ? JUI_MOD_ALT : 0u) |
           (down(VK_LWIN) || down(VK_RWIN) ? JUI_MOD_META : 0u) |
           (control && alt && down(VK_RMENU) ? JUI_MOD_ALT_GRAPH : 0u);
}
}

bool jui_win32_input_message(JuiWin32Input *input, void *window, uint32_t message,
                            uintptr_t word, intptr_t parameter, JuiInputSink sink,
                            void *context, intptr_t *result) {
    if (!input || input->size < offsetof(JuiWin32Input, logical_keys) || input->abi_version != JUI_ABI_VERSION ||
        input->text_mode > JUI_INPUT_INLINE_IME || !window || !sink || !result)
        return false;
    *result = 0;
    const jui::input::Target target{static_cast<HWND>(window), *input, sink, context, *result};
    try {
        switch (message) {
        case WM_SETFOCUS:
        case WM_KILLFOCUS: {
            if (message == WM_KILLFOCUS) {
                input->pending_surrogate = 0;
                jui::input::endComposition(target);
            }
            return target.emit({JuiInputKind(message == WM_SETFOCUS ? JUI_INPUT_FOCUS_IN : JUI_INPUT_FOCUS_OUT),
                                jui::input::modifiers(), {}});
        }
        case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP: {
            const auto bits = uint32_t(parameter);
            JuiInputEvent event{JuiInputKind(message == WM_KEYDOWN || message == WM_SYSKEYDOWN ?
                               JUI_INPUT_KEY_DOWN : JUI_INPUT_KEY_UP), jui::input::modifiers(), {}};
            // Query the key mapping without changing Windows' dead-key state.
            // Hosts can claim the key while TranslateMessage produces text.
            const bool textKey = input->text_mode != JUI_INPUT_TEXT_OFF &&
                ((word >= 'A' && word <= 'Z') || (word >= '0' && word <= '9') || word == VK_PACKET ||
                 LOWORD(MapVirtualKeyW(UINT(word), MAPVK_VK_TO_CHAR)) >= 32);
            // The scan identity and extended bit distinguish the keypad and
            // modifier sides even when Windows reports the same virtual key.
            event.data.key = {uint32_t(word), (bits >> 16) & 0xffu, bits & 0xffffu,
                ((bits & (1u << 24)) ? JUI_KEY_EXTENDED : 0u) |
                ((event.kind == JUI_INPUT_KEY_DOWN && (bits & (1u << 30))) ? JUI_KEY_REPEAT : 0u) |
                ((message == WM_SYSKEYDOWN || message == WM_SYSKEYUP) ? JUI_KEY_SYSTEM : 0u) |
                (textKey ? JUI_KEY_TEXT : 0u)};
            char logical[32];
            if (input->size >= sizeof(*input) && input->logical_keys && !input->composing) {
                event.data.key.bytes = jui::input::logicalKey(event, logical);
                if (event.data.key.bytes) event.data.key.utf8 = logical;
            }
            return target.emit(event);
        }
        case WM_SYSCHAR:
            return input->text_mode != JUI_INPUT_TEXT_OFF && (jui::input::modifiers() & JUI_MOD_ALT_GRAPH) &&
                   jui::input::text(target, WM_CHAR, word, parameter);
        case WM_DEADCHAR:
            return input->text_mode != JUI_INPUT_TEXT_OFF; // The next translated text carries the result.
        case WM_SYSDEADCHAR:
            return input->text_mode != JUI_INPUT_TEXT_OFF && (jui::input::modifiers() & JUI_MOD_ALT_GRAPH);
        case WM_CHAR: case WM_UNICHAR: case WM_IME_SETCONTEXT: case WM_IME_STARTCOMPOSITION:
        case WM_IME_COMPOSITION: case WM_IME_ENDCOMPOSITION:
            return input->text_mode != JUI_INPUT_TEXT_OFF && jui::input::text(target, message, word, parameter);
        default:
            return jui::input::pointer(target, message, word, parameter);
        }
    } catch (...) {
        return false;
    }
}
