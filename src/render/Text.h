#pragma once

#include "core/View.h"
#include <dwrite.h>
#include <wrl/client.h>
#include <string_view>

namespace jui {
using Microsoft::WRL::ComPtr;

struct TextRun {
    int32_t left, top;
    uint32_t width, height;
    std::vector<uint8_t> coverage;
};

struct TextViewport {
    float left = 0, right = 0; // DIPs relative to the shaped line's origin.
    bool multiline = false;    // Keep line breaks (text areas) instead of one visible line.
    bool active() const noexcept { return right > left; }
    bool operator==(const TextViewport &other) const noexcept {
        return left == other.left && right == other.right && multiline == other.multiline;
    }
};
// A caret in a multi-line edit layout: its top-left and the line's height.
struct CaretPoint { float x = 0, y = 0, height = 0; };

class Text {
    ComPtr<IDWriteFactory> factory;
    // A small bounded set of text formats, one per distinct Font in use.
    struct Format { uint32_t key = 0; ComPtr<IDWriteTextFormat> format; };
    Format formats[32];
    unsigned nextFormat = 0;
    // The shared renderer keeps one editable layout so paint, hit testing and
    // caret navigation can use the same shaping without retaining edit history.
    struct Edit {
        std::string value;
        std::wstring wide;
        ComPtr<IDWriteTextLayout> layout;
        uint32_t font = 0;
        bool multiline = false;
    } edit;
    HRESULT format(Font font, IDWriteTextFormat *&out) noexcept;
    HRESULT makeLayout(std::string_view label, Font font, float wrapWidth,
                       ComPtr<IDWriteTextLayout> &layout) noexcept;
    HRESULT editLayout(std::string_view value, Font font, ComPtr<IDWriteTextLayout> &layout,
                       bool multiline = false) noexcept;
    float lineHeight(Font font) noexcept;
public:
    HRESULT open() noexcept;
    // lcd stores three coverage bytes (R, G, B) per pixel, row-major.
    HRESULT prepare(std::string_view label, Font font, float wrapWidth, float scale, bool lcd, Size &size,
                    std::vector<TextRun> &out, TextViewport viewport = {}) noexcept;
    float caret(std::string_view value, uint32_t position, Font font = fontFor(Kind::input), bool extended = false) noexcept;
    uint32_t position(std::string_view value, float x, Font font = fontFor(Kind::input), bool extended = false,
                      bool leading = false) noexcept;
    // Text area geometry over the shared multi-line edit layout. Positions
    // are UTF-8 byte offsets; points are DIPs from the text's top-left.
    CaretPoint caretPoint(std::string_view value, uint32_t position, Font font) noexcept;
    uint32_t position(std::string_view value, float x, float y, Font font) noexcept;
};
}
