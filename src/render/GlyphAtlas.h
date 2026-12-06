#pragma once

#include <jui.h>
#include <array>
#include <map>
#include <memory>
#include <tuple>

namespace jui::paint {
// Horizontal subpixel positions per glyph. Four phases (quarter pixels) keep
// advances even, as Skia and WebRender do; finer phases multiply atlas
// entries and rasterization without a visible gain.
constexpr int glyphPhases = 4;

struct AtlasGlyph {
    const JgeTexture *texture = nullptr;
    JgeRect texels{};
    int32_t left = 0, top = 0;
};

class GlyphAtlas {
public:
    static constexpr uint32_t extent = 1024;
    explicit GlyphAtlas(JgeDevice *device) : device(device) {}
    ~GlyphAtlas();
    static std::shared_ptr<GlyphAtlas> acquire(JgeDevice *device);
    JgeStatus find(const JuiTextFace *face, const JuiTextGlyph &glyph, float em, uint8_t phase,
                   bool lcd, AtlasGlyph &out);
    bool full() const noexcept { return full_; }
    JuiGlyphAtlasStats stats() const noexcept;

private:
    static constexpr size_t grayPages = 4, lcdPages = 2, entryLimit = 32768;
    static constexpr uint32_t lcdExtent = 512;
    struct Page { JgeTexture *texture = nullptr; uint32_t x = 0, y = 0, row = 0; };
    struct ReleaseFace { void operator()(const JuiTextFace *face) const { jui_text_face_release(face); } };
    using GlyphKey = std::tuple<float, uint16_t, uint16_t, uint8_t, bool>;
    struct Face {
        std::unique_ptr<const JuiTextFace, ReleaseFace> handle;
        std::map<GlyphKey, AtlasGlyph> glyphs;
    };
    JgeStatus pack(const JuiGlyphCoverage &, AtlasGlyph &);

    JgeDevice *device;
    std::array<Page, grayPages + lcdPages> pages{};
    std::array<size_t, 2> pageCounts{};
    std::map<const JuiTextFace *, Face> faces;
    size_t entries = 0;
    uint64_t hits=0,misses=0;
    bool full_ = false;
};
}
