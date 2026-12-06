#include <jui.h>
#include <dwrite_2.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>

namespace {
using Microsoft::WRL::ComPtr;

IDWriteFactory2 *factory() {
    static const auto shared = [] {
        ComPtr<IDWriteFactory2> result;
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory2),
            reinterpret_cast<IUnknown **>(result.GetAddressOf()));
        return result;
    }();
    return shared.Get();
}
}

JgeStatus jui_win32_glyph_coverage(const JuiWin32CoverageDesc *desc, JuiGlyphCoverageSink sink, void *context) {
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION || !desc->run || !sink ||
        !desc->run->fontFace || !std::isfinite(desc->run->fontEmSize) || desc->run->fontEmSize <= 0 ||
        !std::isfinite(desc->x) || !std::isfinite(desc->y)) return JGE_INVALID_ARGUMENT;
    if (!desc->run->glyphCount) return JGE_OK;
    if (!desc->run->glyphIndices) return JGE_INVALID_ARGUMENT;
    if (!factory()) return JGE_UNSUPPORTED;

    auto mode = static_cast<DWRITE_RENDERING_MODE>(desc->rendering_mode);
    auto grid = static_cast<DWRITE_GRID_FIT_MODE>(desc->grid_fit_mode);
    const auto measuring = static_cast<DWRITE_MEASURING_MODE>(desc->measuring_mode);
    if (mode == DWRITE_RENDERING_MODE_DEFAULT) {
        // Let the font decide, as DirectWrite intends: fonts such as Consolas
        // and Segoe UI carry hinting and gasp tables that choose GDI-style
        // or natural rendering per size. Size in physical pixels at 96 DPI.
        const float scale = desc->transform ? std::sqrt(std::abs(desc->transform->m11 * desc->transform->m22 -
                                                                 desc->transform->m12 * desc->transform->m21)) : 1.f;
        ComPtr<IDWriteFontFace2> face;
        mode = DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC;
        grid = DWRITE_GRID_FIT_MODE_ENABLED;
        DWRITE_RENDERING_MODE recommended{};
        DWRITE_GRID_FIT_MODE fitting{};
        if (SUCCEEDED(desc->run->fontFace->QueryInterface(IID_PPV_ARGS(&face))) &&
            SUCCEEDED(face->GetRecommendedRenderingMode(desc->run->fontEmSize * scale, 96, 96, nullptr,
                desc->run->isSideways, DWRITE_OUTLINE_THRESHOLD_ANTIALIASED, measuring, nullptr, &recommended, &fitting)) &&
            recommended != DWRITE_RENDERING_MODE_OUTLINE && recommended != DWRITE_RENDERING_MODE_ALIASED &&
            recommended != DWRITE_RENDERING_MODE_DEFAULT) {
            mode = recommended;
            grid = fitting;
        }
    }
    ComPtr<IDWriteGlyphRunAnalysis> analysis;
    const auto result = factory()->CreateGlyphRunAnalysis(desc->run, desc->transform, mode, measuring, grid,
        desc->lcd ? DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE : DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE,
        desc->x, desc->y, &analysis);
    if (FAILED(result)) return result == E_OUTOFMEMORY ? JGE_OUT_OF_MEMORY : JGE_PLATFORM_ERROR;
    const auto format = desc->lcd ? DWRITE_TEXTURE_CLEARTYPE_3x1 : DWRITE_TEXTURE_ALIASED_1x1;
    RECT bounds{};
    if (FAILED(analysis->GetAlphaTextureBounds(format, &bounds))) return JGE_PLATFORM_ERROR;
    const auto width = int64_t(bounds.right) - bounds.left, height = int64_t(bounds.bottom) - bounds.top;
    if (width <= 0 || height <= 0) return JGE_OK;
    const uint32_t channels = desc->lcd ? 3u : 1u;
    const auto limit = (std::min)(desc->byte_limit, size_t(std::numeric_limits<UINT32>::max()));
    if (uint64_t(width) > limit / channels / uint64_t(height)) return JGE_LIMIT;
    const auto bytes = size_t(width) * size_t(height) * channels;
    try {
        // Typical editor glyphs and short control runs stay in the stack buffer.
        std::array<uint8_t, 1024> local;
        std::unique_ptr<uint8_t[]> spill;
        if (bytes > local.size()) spill.reset(new uint8_t[bytes]);
        auto *pixels = spill ? spill.get() : local.data();
        const auto rasterized = analysis->CreateAlphaTexture(format, &bounds, pixels, UINT32(bytes));
        if (FAILED(rasterized)) return rasterized == E_OUTOFMEMORY ? JGE_OUT_OF_MEMORY : JGE_PLATFORM_ERROR;
        const JuiGlyphCoverage coverage{bounds.left, bounds.top, uint32_t(width), uint32_t(height), channels, pixels};
        return sink(context, &coverage) ? JGE_OK : JGE_PLATFORM_ERROR;
    } catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
      catch (...) { return JGE_PLATFORM_ERROR; }
}
