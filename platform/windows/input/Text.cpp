#include "Input.h"
#include <imm.h>
#include <algorithm>
#include <array>
#include <memory>

namespace jui::input {
namespace {
constexpr DWORD resultFlags = GCS_RESULTSTR | GCS_RESULTCLAUSE | GCS_RESULTREADSTR | GCS_RESULTREADCLAUSE;
constexpr LONG maxCompositionBytes = 1024 * 1024;

bool highSurrogate(uint32_t unit) noexcept { return unit >= 0xd800 && unit <= 0xdbff; }
bool lowSurrogate(uint32_t unit) noexcept { return unit >= 0xdc00 && unit <= 0xdfff; }

struct ImeContext {
    HWND window;
    HIMC handle = ImmGetContext(window);
    ~ImeContext() { if (handle) ImmReleaseContext(window, handle); }
};

// Short compositions and ordinary typing stay on the stack. The upper bound
// applies to external IME data before allocating or converting its payload.
template <class T, size_t Count>
struct TextBuffer {
    std::array<T, Count> small;
    std::unique_ptr<T[]> large;

    T *allocate(size_t count) {
        if (count <= small.size()) return small.data();
        large.reset(new T[count]);
        return large.get();
    }
};

int utf8Prefix(const wchar_t *wide, int length, int units) noexcept {
    units = std::clamp(units, 0, length);
    if (units && units < length && lowSurrogate(wide[units])) --units;
    return units ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, units,
                                      nullptr, 0, nullptr, nullptr) : 0;
}

bool emitComposition(const Target &target, bool committed) {
    TextBuffer<wchar_t, 64> wideBuffer;
    wchar_t *wide = nullptr;
    int length = 0, cursor = 0, first = 0, last = 0;
    {
        ImeContext context{target.window};
        if (!context.handle) return false;
        const DWORD index = committed ? GCS_RESULTSTR : GCS_COMPSTR;
        const auto size = ImmGetCompositionStringW(context.handle, index, nullptr, 0);
        if (size < 0 || size > maxCompositionBytes || size % LONG(sizeof(wchar_t))) return false;
        length = int(size / LONG(sizeof(wchar_t)));
        wide = wideBuffer.allocate(size_t(length));
        if (size && ImmGetCompositionStringW(context.handle, index, wide, DWORD(size)) != size) return false;
        if (!committed) {
            cursor = std::max(0, int(ImmGetCompositionStringW(context.handle, GCS_CURSORPOS, nullptr, 0)));
            first = last = std::clamp(cursor, 0, length);
            TextBuffer<uint8_t, 64> attributes;
            const auto count = ImmGetCompositionStringW(context.handle, GCS_COMPATTR, nullptr, 0);
            if (count > 0 && count <= length) {
                auto *values = attributes.allocate(size_t(count));
                if (ImmGetCompositionStringW(context.handle, GCS_COMPATTR, values, DWORD(count)) == count) {
                    const auto isTarget = [](uint8_t value) {
                        return value == ATTR_TARGET_CONVERTED || value == ATTR_TARGET_NOTCONVERTED;
                    };
                    int at = 0;
                    while (at < count && !isTarget(values[at])) ++at;
                    if (at < count) {
                        first = at;
                        while (at < count && isTarget(values[at])) ++at;
                        last = at;
                    }
                }
            }
        }
    } // Release the input context before calling back into the host.
    const auto bytes = utf8Prefix(wide, length, length);
    if (length && !bytes) return false;
    TextBuffer<char, 192> utf8;
    auto *data = utf8.allocate(size_t(bytes));
    if (bytes && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, length,
                                    data, bytes, nullptr, nullptr) != bytes) return false;
    JuiInputEvent event{JuiInputKind(committed ? JUI_INPUT_TEXT : JUI_INPUT_COMPOSITION_UPDATE), modifiers(), {}};
    event.data.text = {data, size_t(bytes), size_t(utf8Prefix(wide, length, cursor)),
                      size_t(utf8Prefix(wide, length, first)), size_t(utf8Prefix(wide, length, last)), 1};
    return target.emit(event);
}

bool emitScalar(const Target &target, uint32_t scalar, uint32_t repeats) {
    if (scalar > 0x10ffff || highSurrogate(scalar) || lowSurrogate(scalar)) return false;
    char bytes[4]{char(scalar)};
    int count = 1;
    if (scalar >= 0x80) {
        wchar_t wide[2]{wchar_t(scalar), 0};
        int units = 1;
        if (scalar > 0xffff) {
            scalar -= 0x10000;
            wide[0] = wchar_t(0xd800 + (scalar >> 10));
            wide[1] = wchar_t(0xdc00 + (scalar & 0x3ff));
            units = 2;
        }
        count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, units,
                                    bytes, int(sizeof(bytes)), nullptr, nullptr);
        if (!count) return false;
    }
    JuiInputEvent event{JUI_INPUT_TEXT, modifiers(), {}};
    event.data.text = {bytes, size_t(count), 0, 0, 0, std::max(1u, repeats)};
    return target.emit(event);
}

void beginComposition(const Target &target) {
    if (target.state.composing) return;
    target.state.composing = true;
    target.emit({JUI_INPUT_COMPOSITION_START, modifiers(), {}});
}
}

void endComposition(const Target &target) {
    if (!target.state.composing) return;
    target.state.composing = false;
    target.emit({JUI_INPUT_COMPOSITION_END, modifiers(), {}});
}

bool text(const Target &target, UINT message, WPARAM word, LPARAM parameter) {
    const bool inlineIme = target.state.text_mode == JUI_INPUT_INLINE_IME;
    switch (message) {
    case WM_UNICHAR:
        if (word == UNICODE_NOCHAR) { target.result = TRUE; return true; }
        target.state.pending_surrogate = 0;
        return word <= 0x10ffff && emitScalar(target, uint32_t(word), LOWORD(parameter));
    case WM_CHAR: {
        const auto unit = uint32_t(LOWORD(word));
        if (highSurrogate(unit)) {
            target.state.pending_surrogate = uint16_t(unit);
            return true;
        }
        const auto lead = target.state.pending_surrogate;
        target.state.pending_surrogate = 0;
        if (lowSurrogate(unit)) {
            if (lead) emitScalar(target, 0x10000u + ((lead - 0xd800u) << 10) + (unit - 0xdc00u), LOWORD(parameter));
            return true;
        }
        return emitScalar(target, unit, LOWORD(parameter));
    }
    case WM_IME_SETCONTEXT:
        if (!inlineIme) return false;
        // Let Windows display its candidate UI while the host paints preedit.
        target.result = DefWindowProcW(target.window, message, word, parameter & ~LPARAM(ISC_SHOWUICOMPOSITIONWINDOW));
        return true;
    case WM_IME_STARTCOMPOSITION:
        beginComposition(target);
        return inlineIme;
    case WM_IME_ENDCOMPOSITION:
        endComposition(target);
        return inlineIme;
    case WM_IME_COMPOSITION: {
        const bool committed = (parameter & GCS_RESULTSTR) && emitComposition(target, true);
        if (inlineIme) {
            if (parameter & (GCS_COMPSTR | GCS_COMPATTR | GCS_COMPCLAUSE | GCS_CURSORPOS | GCS_DELTASTART)) {
                beginComposition(target);
                emitComposition(target, false);
            } else {
                // Zero flags cancel preedit. A result may also arrive without
                // an accompanying update when the composition is committed.
                endComposition(target);
            }
            return committed || !(parameter & GCS_RESULTSTR);
        }
        if (target.state.size >= sizeof(target.state) && target.state.logical_keys &&
            (parameter & (GCS_COMPSTR | GCS_COMPATTR | GCS_COMPCLAUSE | GCS_CURSORPOS | GCS_DELTASTART))) {
            beginComposition(target);
            emitComposition(target, false);
        }
        if (committed && (parameter & ~LPARAM(resultFlags))) {
            // The default IME may still need to place the next preedit, but
            // forwarding the committed result would also generate WM_IME_CHAR.
            target.result = DefWindowProcW(target.window, message, word, parameter & ~LPARAM(resultFlags));
        }
        return committed;
    }
    default: return false;
    }
}
}

bool jui_win32_input_caret(void *window, int32_t x, int32_t y, int32_t width, int32_t height) {
    if (!window || width < 0 || height < 0 || int64_t(x) + width > INT32_MAX || int64_t(y) + height > INT32_MAX)
        return false;
    const jui::input::ImeContext context{static_cast<HWND>(window)};
    if (!context.handle) return false;
    COMPOSITIONFORM composition{CFS_POINT, {x, y}, {}};
    CANDIDATEFORM candidate{0, CFS_EXCLUDE, {x, y + height}, {x, y, x + width, y + height}};
    const bool positioned = ImmSetCompositionWindow(context.handle, &composition) != FALSE;
    return ImmSetCandidateWindow(context.handle, &candidate) || positioned;
}
