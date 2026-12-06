#include "GlyphAtlas.h"
#include "text/Text.h"
#include <algorithm>

namespace jui::paint {
namespace {
thread_local std::weak_ptr<GlyphAtlas> current;
}

GlyphAtlas::~GlyphAtlas() {
    for (const auto &page : pages) jge_texture_destroy(page.texture);
}

JuiGlyphAtlasStats GlyphAtlas::stats() const noexcept {
    return {sizeof(JuiGlyphAtlasStats),JUI_ABI_VERSION,uint32_t(pageCounts[0] + pageCounts[1]),
        uint32_t(faces.size()),uint32_t(entries),hits,misses,
        uint64_t(pageCounts[0])*extent*extent + uint64_t(pageCounts[1])*lcdExtent*lcdExtent*4};
}

std::shared_ptr<GlyphAtlas> GlyphAtlas::acquire(JgeDevice *device) {
    auto atlas = current.lock();
    if (!atlas || atlas->device != device || atlas->full()) {
        atlas = std::make_shared<GlyphAtlas>(device);
        current = atlas;
    }
    return atlas;
}

JgeStatus GlyphAtlas::pack(const JuiGlyphCoverage &mask, AtlasGlyph &out) {
    if (mask.channels != 1 && mask.channels != 3) return JGE_INVALID_ARGUMENT;
    const bool lcd = mask.channels == 3;
    const auto side = lcd ? lcdExtent : extent;
    const auto limit = lcd ? lcdPages : grayPages;
    const auto base = lcd ? grayPages : 0;
    auto &count = pageCounts[lcd];
    if (mask.width > side || mask.height > side) return JGE_LIMIT;
    Page *page = count ? &pages[base + count - 1] : nullptr;
    if (page && mask.width > side - page->x) {
        page->x = 0;
        page->y += page->row;
        page->row = 0;
    }
    if (!page || mask.height > side - page->y) {
        if (count == limit) { full_ = true; return JGE_LIMIT; }
        page = &pages[base + count];
        const JgeTextureDesc desc{sizeof(desc), JGE_ABI_VERSION, side, side,
            JgeTextureFormat(lcd ? JGE_TEXTURE_RGBA8_UNORM : JGE_TEXTURE_R8_UNORM)};
        const auto made = jge_texture_create(device, &desc, &page->texture);
        if (made != JGE_OK) return made;
        ++count;
    }
    const JgeRect texels{page->x, page->y, mask.width, mask.height};
    const auto pixels = size_t(mask.width) * mask.height;
    JgeStatus status;
    if (lcd) {
        // D3D11 has no RGB8 sampled texture. Expand only the new glyph,
        // leaving the retained atlas on the GPU.
        std::array<uint32_t, 256> local;
        std::unique_ptr<uint32_t[]> large;
        if (pixels > local.size()) large = std::make_unique<uint32_t[]>(pixels);
        auto *rgba = large ? large.get() : local.data();
        for (size_t i = 0; i < pixels; ++i) {
            const auto *p = mask.pixels + i * 3;
            rgba[i] = uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16);
        }
        status = jge_texture_write(page->texture, texels, rgba, pixels * 4, mask.width * 4);
    } else {
        status = jge_texture_write(page->texture, texels, mask.pixels, pixels, mask.width);
    }
    if (status != JGE_OK) return status;
    // Glyph quads are unpadded and align to whole physical pixels. The shader
    // loads the covered texel directly, so neighbors need no gutter or mirror.
    page->x += mask.width;
    page->row = std::max(page->row, mask.height);
    out = {page->texture, texels, mask.left, mask.top};
    return JGE_OK;
}

JgeStatus GlyphAtlas::find(const JuiTextFace *face, const JuiTextGlyph &glyph, float em,
                           uint8_t phase, bool lcd, AtlasGlyph &out) {
    auto found = faces.find(face);
    const GlyphKey key{em, glyph.index, uint16_t(glyph.flags & JUI_TEXT_GLYPH_SIDEWAYS), phase, lcd};
    if (found != faces.end()) {
        const auto cached = found->second.glyphs.find(key);
        if (cached != found->second.glyphs.end()) { ++hits; out = cached->second; return JGE_OK; }
    }
    if (entries >= entryLimit) { full_ = true; return JGE_LIMIT; }
    if (full_) return JGE_LIMIT;
    ++misses;
    struct Result { GlyphAtlas &atlas; AtlasGlyph glyph{}; JgeStatus status = JGE_OK; } result{*this};
    const auto raster = text::glyphCoverage(face, glyph.index, glyph.flags, em, float(phase) / glyphPhases, lcd,
        lcd ? size_t(lcdExtent)*lcdExtent*3 : size_t(extent)*extent,
        [](void *context, const JuiGlyphCoverage *coverage) {
            auto &r = *static_cast<Result *>(context);
            r.status = r.atlas.pack(*coverage, r.glyph);
            return r.status == JGE_OK;
        }, &result);
    const auto status = result.status != JGE_OK ? result.status : raster;
    if (status != JGE_OK) return status;
    if (found == faces.end()) {
        found = faces.try_emplace(face).first;
        jui_text_face_retain(face);
        found->second.handle.reset(face);
    }
    found->second.glyphs.emplace(key, result.glyph);
    ++entries;
    out = result.glyph;
    return JGE_OK;
}
}
