#include "Text.h"
#include <algorithm>
#include <array>

using namespace jui::text;
namespace {
const JuiTextFace *opaque(IDWriteFontFace *face) noexcept {
    return reinterpret_cast<const JuiTextFace *>(face);
}

IDWriteFontFace *native(const JuiTextFace *face) noexcept {
    return reinterpret_cast<IDWriteFontFace *>(const_cast<JuiTextFace *>(face));
}

uint32_t colorValue(const DWRITE_COLOR_F &color) noexcept {
    const auto channel = [](float value) { return uint32_t(std::lround(std::clamp(value, 0.f, 1.f) * 255.f)); };
    return (channel(color.r) << 24) | (channel(color.g) << 16) | (channel(color.b) << 8) | channel(color.a);
}

class Renderer final : public IDWriteTextRenderer {
    static constexpr size_t batchSize = 96;
    IDWriteFactory4 &factory_;
    JuiTextGlyphSink glyphs_;
    JuiTextRuleSink rules_;
    void *context_;
    uint32_t foreground_;
    bool override_;
    ULONG references_ = 1;
    IDWriteFontFace *checkedFace_ = nullptr;
    bool colorFace_ = false;
    std::vector<D2D1_POINT_2F> longRun_;

    uint32_t color(IUnknown *effect) const noexcept {
        return effect && !override_ ? static_cast<Color *>(effect)->rgba : foreground_;
    }

    HRESULT emit(float x, float y, DWRITE_MEASURING_MODE mode, const DWRITE_GLYPH_RUN &run,
                 uint32_t color, bool layer = false) {
        if (!run.glyphCount) return S_OK;
        std::array<D2D1_POINT_2F, batchSize> stack;
        auto *positions = stack.data();
        if (run.glyphCount > stack.size()) {
            longRun_.resize(run.glyphCount);
            positions = longRun_.data();
        }
        const auto result = factory_.ComputeGlyphOrigins(&run, mode, {x, y}, nullptr, positions);
        if (FAILED(result)) return result;
        std::array<JuiTextGlyph, batchSize> glyphs;
        const auto flags = uint16_t((run.isSideways ? JUI_TEXT_GLYPH_SIDEWAYS : 0) |
                                    (layer ? JUI_TEXT_GLYPH_COLOR_LAYER : 0));
        for (size_t start = 0; start < run.glyphCount;) {
            const auto count = std::min(size_t(run.glyphCount) - start, glyphs.size());
            for (size_t i = 0; i < count; ++i) {
                const auto &p = positions[start + i];
                glyphs[i] = {p.x, p.y, run.glyphIndices[start + i], flags};
            }
            if (!glyphs_(context_, opaque(run.fontFace), run.fontEmSize, color, glyphs.data(), count)) return E_ABORT;
            start += count;
        }
        return S_OK;
    }

    HRESULT rule(float x, float y, float width, float height, IUnknown *effect) {
        const JuiTextRect rect{x, y, width, height};
        return !rules_ || rules_(context_, &rect, color(effect)) ? S_OK : E_ABORT;
    }
public:
    Renderer(IDWriteFactory4 &dw, uint32_t rgba, bool overrideStyle, JuiTextGlyphSink glyphs,
             JuiTextRuleSink rules, void *context) noexcept
        : factory_(dw), glyphs_(glyphs), rules_(rules), context_(context), foreground_(rgba), override_(overrideStyle) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != __uuidof(IUnknown) && id != __uuidof(IDWritePixelSnapping) && id != __uuidof(IDWriteTextRenderer))
            return E_NOINTERFACE;
        *out = static_cast<IDWriteTextRenderer *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override { return --references_; }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void *, BOOL *out) override { *out = TRUE; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void *, DWRITE_MATRIX *out) override { *out = {1, 0, 0, 1, 0, 0}; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void *, FLOAT *out) override { *out = 1; return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void *, FLOAT x, FLOAT y, const DWRITE_UNDERLINE *line, IUnknown *effect) override {
        return rule(x, y + line->offset, line->width, line->thickness, effect);
    }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void *, FLOAT x, FLOAT y, const DWRITE_STRIKETHROUGH *line, IUnknown *effect) override {
        return rule(x, y + line->offset, line->width, line->thickness, effect);
    }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void *, FLOAT, FLOAT, IDWriteInlineObject *, BOOL, BOOL, IUnknown *) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void *, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE mode,
        const DWRITE_GLYPH_RUN *run, const DWRITE_GLYPH_RUN_DESCRIPTION *description, IUnknown *effect) override {
        try {
            if (checkedFace_ != run->fontFace) {
                checkedFace_ = run->fontFace;
                ComPtr<IDWriteFontFace2> colorFont;
                colorFace_ = SUCCEEDED(checkedFace_->QueryInterface(IID_PPV_ARGS(&colorFont))) && colorFont->IsColorFont();
            }
            const auto foreground = color(effect);
            if (!colorFace_) return emit(x, y, mode, *run, foreground);
            // COLR layers use the same monochrome atlas as source glyphs.
            // Foreground layers follow selection colors supplied by the host.
            ComPtr<IDWriteColorGlyphRunEnumerator> colors;
            auto result = factory_.TranslateColorGlyphRun(x, y, run, description, mode, nullptr, 0, &colors);
            if (result == DWRITE_E_NOCOLOR) return emit(x, y, mode, *run, foreground);
            if (FAILED(result)) return result;
            BOOL more = FALSE;
            while (SUCCEEDED(result = colors->MoveNext(&more)) && more) {
                const DWRITE_COLOR_GLYPH_RUN *layer = nullptr;
                result = colors->GetCurrentRun(&layer);
                if (FAILED(result)) return result;
                result = emit(layer->baselineOriginX, layer->baselineOriginY, mode, layer->glyphRun,
                    layer->paletteIndex == 0xffff ? foreground : colorValue(layer->runColor), true);
                if (FAILED(result)) return result;
            }
            return result;
        } catch (const std::bad_alloc &) { return E_OUTOFMEMORY; }
          catch (...) { return E_FAIL; }
    }
};
}

JgeStatus jui_text_layout_draw(const JuiTextLayout *layout, uint32_t rgba, bool overrideStyle,
                               JuiTextGlyphSink glyphs, JuiTextRuleSink rules, void *context) {
    if (!layout || !glyphs) return JGE_INVALID_ARGUMENT;
    auto *dw = factory();
    if (!dw) return JGE_PLATFORM_ERROR;
    Renderer renderer(*dw, rgba, overrideStyle, glyphs, rules, context);
    auto result = layout->native->Draw(nullptr, &renderer, 0, 0);
    if (SUCCEEDED(result) && layout->continuation)
        result = layout->continuation->native->Draw(nullptr, &renderer,
            layout->continuationX, layout->lines.front().height);
    return status(result);
}

void jui_text_face_retain(const JuiTextFace *face) { if (face) native(face)->AddRef(); }
void jui_text_face_release(const JuiTextFace *face) { if (face) native(face)->Release(); }

JgeStatus jui_text_face_glyphs(const JuiTextFace *face, const uint32_t *scalars, size_t count, uint16_t *glyphs) {
    if (!face || count > UINT32_MAX || (count && (!scalars || !glyphs))) return JGE_INVALID_ARGUMENT;
    return count ? status(native(face)->GetGlyphIndices(scalars, UINT32(count), glyphs)) : JGE_OK;
}

JgeStatus jui::text::glyphCoverage(const JuiTextFace *face, uint16_t glyph, uint16_t flags, float em,
                                   float phase, bool lcd, size_t limit, JuiGlyphCoverageSink sink, void *context) {
    if (!face || !positive(em) || !std::isfinite(phase) || phase < 0 || phase >= 1) return JGE_INVALID_ARGUMENT;
    const float advance = 0;
    const DWRITE_GLYPH_OFFSET offset{};
    const DWRITE_GLYPH_RUN run{native(face), em, 1, &glyph, &advance, &offset,
        (flags & JUI_TEXT_GLYPH_SIDEWAYS) != 0, 0};
    // The coverage service applies the font's recommended mode at this size.
    const JuiWin32CoverageDesc desc{sizeof(desc), JUI_ABI_VERSION, &run, nullptr, phase, 0,
        uint32_t(DWRITE_RENDERING_MODE_DEFAULT), DWRITE_MEASURING_MODE_NATURAL, uint32_t(DWRITE_GRID_FIT_MODE_DEFAULT),
        lcd, limit};
    return jui_win32_glyph_coverage(&desc, sink, context);
}

JgeStatus jui_text_glyph_coverage(const JuiTextFace *face, uint16_t glyph, uint16_t flags,
                                  float em, float phase, size_t limit, JuiGlyphCoverageSink sink, void *context) {
    return glyphCoverage(face, glyph, flags, em, phase, false, limit, sink, context);
}
