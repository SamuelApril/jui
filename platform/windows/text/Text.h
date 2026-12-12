#pragma once

#include <jui.h>
#include <windows.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace jui::text {
const wchar_t *uiFamily(float em) noexcept;
using Microsoft::WRL::ComPtr;

IDWriteFactory4 *factory() noexcept;
bool wide(const char *utf8, size_t bytes, std::wstring &result);
JgeStatus glyphCoverage(const JuiTextFace *, uint16_t glyph, uint16_t flags, float em, float phase,
                        bool lcd, size_t limit, JuiGlyphCoverageSink, void *);
inline bool positive(float value) noexcept { return std::isfinite(value) && value > 0; }
inline JgeStatus status(HRESULT result) noexcept {
    if (SUCCEEDED(result)) return JGE_OK;
    if (result == E_OUTOFMEMORY) return JGE_OUT_OF_MEMORY;
    if (result == E_INVALIDARG || result == DWRITE_E_FILEFORMAT) return JGE_INVALID_ARGUMENT;
    return JGE_PLATFORM_ERROR;
}

class Color final : public IUnknown {
    ULONG references_ = 1;
public:
    explicit Color(uint32_t value) noexcept : rgba(value) {}
    const uint32_t rgba;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override;
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override;
};
}

struct JuiTextFonts { jui::text::ComPtr<IDWriteFontCollection1> collection; };
struct JuiTextFormat {
    jui::text::ComPtr<IDWriteTextFormat> native;
    jui::text::ComPtr<IDWriteFontFace> primary;
    JuiFontMetrics metrics{};
    bool underline = false;
};
struct JuiTextLayout {
    jui::text::ComPtr<IDWriteTextLayout> native;
    std::vector<uint32_t> byte;
    std::vector<JuiTextLine> lines;
    JuiTextLayoutInfo info{};
    size_t region_limit = 0;
    std::unique_ptr<JuiTextLayout> continuation;
    float continuationX = 0;
    uint32_t unit(uint32_t offset) const noexcept;
};
