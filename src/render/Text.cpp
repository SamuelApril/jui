#include "Text.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <dwrite_2.h>
#include <utility>

namespace jui {
namespace {
class Collector final : public IDWriteTextRenderer {
    std::vector<TextRun> &runs;
    float scale;
    bool lcd;
    TextViewport viewport;
    size_t bytes = 0;
    ULONG references = 1;
public:
    HRESULT failure = S_OK;
    Collector(std::vector<TextRun> &out, float dpi, bool subpixel, TextViewport clip) noexcept
        : runs(out), scale(dpi), lcd(subpixel), viewport(clip) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (id != __uuidof(IUnknown) && id != __uuidof(IDWritePixelSnapping) && id != __uuidof(IDWriteTextRenderer))
            return E_NOINTERFACE;
        *out = this;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
    ULONG STDMETHODCALLTYPE Release() override { return --references; }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void *, BOOL *out) override { *out = FALSE; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void *, DWRITE_MATRIX *out) override {
        *out = {1, 0, 0, 1, 0, 0};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void *, FLOAT *out) override { *out = scale; return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void *, FLOAT, FLOAT, const DWRITE_UNDERLINE *, IUnknown *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void *, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH *, IUnknown *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void *, FLOAT, FLOAT, IDWriteInlineObject *, BOOL, BOOL, IUnknown *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void *, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE measuring,
        const DWRITE_GLYPH_RUN *glyphs, const DWRITE_GLYPH_RUN_DESCRIPTION *, IUnknown *) override {
        if (FAILED(failure) || !glyphs->glyphCount)
            return failure;
        // Chunk long runs to bound the temporary mask size. Preserve the
        // original advances, bidi direction and positioning of marks.
        constexpr UINT32 batch = 16;
        const UINT32 span = glyphs->glyphAdvances ? batch : glyphs->glyphCount;
        const bool backwards = (glyphs->bidiLevel & 1u) != 0;
        const DWRITE_MATRIX transform{scale, 0, 0, scale, 0, 0};
        constexpr size_t labelLimit = 2 * 1024 * 1024;
        for (UINT32 first = 0; first < glyphs->glyphCount;) {
            auto portion = *glyphs;
            portion.glyphCount = std::min(span, glyphs->glyphCount - first);
            portion.glyphIndices += first;
            if (portion.glyphAdvances)
                portion.glyphAdvances += first;
            if (portion.glyphOffsets)
                portion.glyphOffsets += first;
            const float start = x;
            if (portion.glyphAdvances)
                for (UINT32 i = 0; i < portion.glyphCount; ++i)
                    x += (backwards ? -1.f : 1.f) * portion.glyphAdvances[i];
            // Keep enough overhang for the edge glyphs. The scene clips the
            // retained masks to the exact field rectangle when it draws them.
            const float overhang = portion.fontEmSize * 4;
            if (viewport.active() && portion.glyphAdvances &&
                (std::max(start, x) + overhang < viewport.left ||
                 std::min(start, x) - overhang > viewport.right)) {
                first += portion.glyphCount;
                continue;
            }
            const JuiWin32CoverageDesc desc{sizeof(desc), JUI_ABI_VERSION, &portion, &transform, start, y,
                DWRITE_RENDERING_MODE_DEFAULT, uint32_t(measuring), DWRITE_GRID_FIT_MODE_DEFAULT,
                lcd, labelLimit - bytes};
            const auto status = jui_win32_glyph_coverage(&desc, [](void *context, const JuiGlyphCoverage *mask) {
                auto &self = *static_cast<Collector *>(context);
                const size_t length = size_t(mask->width) * mask->height * mask->channels;
                self.runs.push_back({mask->left, mask->top, mask->width, mask->height,
                    std::vector<uint8_t>(mask->pixels, mask->pixels + length)});
                self.bytes += length;
                return true;
            }, this);
            if (status == JGE_LIMIT) return failure = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
            if (status == JGE_OUT_OF_MEMORY) return failure = E_OUTOFMEMORY;
            if (status != JGE_OK) return failure = E_FAIL;
            first += portion.glyphCount;
        }
        return failure;
    }
};
}

HRESULT Text::open() noexcept {
    return DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown **>(factory.GetAddressOf()));
}

// Formats are created on first use and reused; the oldest slot is replaced
// once 32 distinct faces are live, which bounds DirectWrite objects.
HRESULT Text::format(Font font, IDWriteTextFormat *&out) noexcept {
    if (!factory)
        return E_UNEXPECTED;
    const auto key = fontKey(font);
    for (auto &slot : formats)
        if (slot.format && slot.key == key) { out = slot.format.Get(); return S_OK; }
    std::wstring family = L"Consolas";
    if (font.family != Family::mono) {
        const char *ui = jui_text_ui_family(font.size);
        family.assign(ui, ui + std::strlen(ui)); // ASCII family names
    }
    ComPtr<IDWriteTextFormat> created;
    const auto result = factory->CreateTextFormat(family.c_str(), nullptr,
        static_cast<DWRITE_FONT_WEIGHT>(font.weight), DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        font.size, L"", &created);
    if (FAILED(result))
        return result;
    created->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    auto &slot = formats[nextFormat++ % std::size(formats)];
    slot = {key, std::move(created)};
    out = slot.format.Get();
    return S_OK;
}

HRESULT Text::makeLayout(std::string_view label, Font font, float wrapWidth,
                         ComPtr<IDWriteTextLayout> &layout) noexcept {
    IDWriteTextFormat *format = nullptr;
    if (const auto result = this->format(font, format); FAILED(result))
        return result;
    std::array<wchar_t, maxLabel> wide;
    const auto length = label.empty() ? 0 : MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        label.data(), int(label.size()), wide.data(), int(wide.size()));
    if (!length && !label.empty())
        return E_INVALIDARG;
    if (!length)
        wide[0] = 0;
    const auto created = factory->CreateTextLayout(wide.data(), UINT32(length), format,
                                                   wrapWidth ? wrapWidth : 32768, 32768, &layout);
    if (FAILED(created))
        return created;
    return wrapWidth ? layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP) : S_OK;
}

HRESULT Text::editLayout(std::string_view value, Font font, ComPtr<IDWriteTextLayout> &layout,
                          bool multiline) noexcept {
    const auto key = fontKey(font);
    if (edit.layout && edit.font == key && edit.multiline == multiline && edit.value == value) {
        layout = edit.layout;
        return S_OK;
    }
    if (value.size() > JUI_INPUT_MAX_BYTES) return E_INVALIDARG;
    IDWriteTextFormat *face = nullptr;
    if (const auto result = format(font, face); FAILED(result)) return result;
    const int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), int(value.size()), nullptr, 0);
    if (units <= 0) return E_INVALIDARG;
    try {
        Edit candidate;
        candidate.font = key;
        candidate.multiline = multiline;
        candidate.wide.resize(size_t(units));
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), int(value.size()),
                                 candidate.wide.data(), units)) return E_INVALIDARG;
        // Keep supplied defaults intact, but lay out a single visible text
        // line. Replacing separators here preserves UTF-16 hit-test offsets.
        // A text area keeps '\n' as its line break; other separators still
        // display as spaces so lines only end where the buffer says so.
        for (auto &ch : candidate.wide)
            if ((ch == L'\n' && !multiline) || ch == L'\r' || ch == L'\v' || ch == L'\f' || ch == 0x85 ||
                ch == 0x2028 || ch == 0x2029)
                ch = L' ';
        const auto created = factory->CreateTextLayout(candidate.wide.data(), UINT32(units), face, 32768, 32768,
                                                        &candidate.layout);
        if (FAILED(created)) return created;
        candidate.value.assign(value);
        // Keep the original UTF-16 for converting hit positions back to bytes.
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), int(value.size()), candidate.wide.data(), units);
        edit = std::move(candidate);
        layout = edit.layout;
        return S_OK;
    } catch (...) {
        return E_OUTOFMEMORY;
    }
}

HRESULT Text::prepare(std::string_view label, Font font, float wrapWidth, float scale, bool lcd, Size &size,
                      std::vector<TextRun> &out, TextViewport viewport) noexcept {
    if (label.empty())
        return S_OK;
    ComPtr<IDWriteTextLayout> layout;
    const auto result = viewport.active() ? editLayout(label, font, layout, viewport.multiline)
                                          : makeLayout(label, font, wrapWidth, layout);
    if (FAILED(result))
        return result;
    DWRITE_TEXT_METRICS measured{};
    const auto metrics = layout->GetMetrics(&measured);
    if (FAILED(metrics))
        return metrics;
    size = {measured.widthIncludingTrailingWhitespace, measured.height};
    Collector collector(out, scale, lcd, viewport);
    const auto drawn = layout->Draw(nullptr, &collector, 0, 0);
    return FAILED(collector.failure) ? collector.failure : drawn;
}

float Text::caret(std::string_view value, uint32_t position, Font font, bool extended) noexcept {
    if (value.empty())
        return 0;
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(extended ? editLayout(value, font, layout) : makeLayout(value, font, 0, layout)))
        return 0;
    const auto length = position ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        int(std::min<size_t>(position, value.size())), nullptr, 0) : 0;
    FLOAT x = 0, y = 0;
    DWRITE_HIT_TEST_METRICS hit{};
    if (position >= value.size()) {
        DWRITE_TEXT_METRICS metrics{};
        if (SUCCEEDED(layout->GetMetrics(&metrics)))
            x = metrics.widthIncludingTrailingWhitespace;
    } else {
        layout->HitTestTextPosition(UINT32(length), FALSE, &x, &y, &hit);
    }
    return x;
}

uint32_t Text::position(std::string_view value, float x, Font font, bool extended, bool leading) noexcept {
    if (value.empty())
        return 0;
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(extended ? editLayout(value, font, layout) : makeLayout(value, font, 0, layout)))
        return 0;
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS hit{};
    if (FAILED(layout->HitTestPoint(x, 9.f, &trailing, &inside, &hit)))
        return 0;
    const auto at = hit.textPosition + (trailing && !leading ? hit.length : 0);
    if (extended) {
        const auto units = std::min(UINT32(edit.wide.size()), at);
        return units ? uint32_t(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, edit.wide.data(), int(units),
                                                   nullptr, 0, nullptr, nullptr)) : 0;
    }
    std::array<wchar_t, maxLabel> wide;
    const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        int(value.size()), wide.data(), int(wide.size()));
    const auto units = std::min(UINT32(length), at);
    return units ? uint32_t(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), int(units),
                                               nullptr, 0, nullptr, nullptr)) : 0;
}

float Text::lineHeight(Font font) noexcept {
    ComPtr<IDWriteTextLayout> layout;
    FLOAT x = 0, y = 0;
    DWRITE_HIT_TEST_METRICS hit{};
    if (FAILED(makeLayout(" ", font, 0, layout)) || FAILED(layout->HitTestTextPosition(0, FALSE, &x, &y, &hit)))
        return font.size * 1.3f;
    return hit.height;
}

CaretPoint Text::caretPoint(std::string_view value, uint32_t position, Font font) noexcept {
    if (value.empty()) return {0, 0, lineHeight(font)};
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(editLayout(value, font, layout, true))) return {0, 0, lineHeight(font)};
    position = uint32_t(std::min<size_t>(position, value.size()));
    const auto units = position ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), int(position),
                                                      nullptr, 0) : 0;
    FLOAT x = 0, y = 0;
    DWRITE_HIT_TEST_METRICS hit{};
    if (position < value.size()) {
        if (FAILED(layout->HitTestTextPosition(UINT32(units), FALSE, &x, &y, &hit))) return {};
        return {x, y, hit.height};
    }
    // The end of the text: after the last character, or the start of the
    // empty line that a final line break opens.
    const bool lineBreak = value.back() == '\n';
    if (FAILED(layout->HitTestTextPosition(UINT32(units - 1), !lineBreak, &x, &y, &hit))) return {};
    return lineBreak ? CaretPoint{0, y + hit.height, hit.height} : CaretPoint{x, y, hit.height};
}

uint32_t Text::position(std::string_view value, float x, float y, Font font) noexcept {
    if (value.empty()) return 0;
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(editLayout(value, font, layout, true))) return 0;
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS hit{};
    if (FAILED(layout->HitTestPoint(x, y, &trailing, &inside, &hit))) return 0;
    auto units = hit.textPosition + (trailing ? hit.length : 0);
    // Past the end of a line the hit is its line break; stay before it.
    if (hit.textPosition < edit.wide.size() && edit.wide[hit.textPosition] == L'\n') units = hit.textPosition;
    // Below the last line, after a final line break: the empty last line.
    DWRITE_TEXT_METRICS metrics{};
    if (SUCCEEDED(layout->GetMetrics(&metrics)) && y >= metrics.height && !edit.wide.empty() &&
        edit.wide.back() == L'\n')
        units = UINT32(edit.wide.size());
    units = std::min(UINT32(edit.wide.size()), units);
    return units ? uint32_t(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, edit.wide.data(), int(units),
                                               nullptr, 0, nullptr, nullptr)) : 0;
}
}
