#pragma once

#include "Text.h"
#include <string>
#include <unordered_map>

namespace jui {
struct Run {
    int32_t left, top; // In physical label pixels, measured from its origin.
    uint32_t width, height, first;
};

struct Label {
    std::string text;
    uint32_t font; // fontKey of the face
    float wrapWidth;
    TextViewport viewport;
    Size size{};
    std::vector<Run> runs;
    // For icon entries, text stores the SVG and rgba is its default tint.
    uint32_t rgba = 0;
};

// Keep layout and masks for a single DPI. A geometry-only update can reuse
// the labels and their GPU offsets without rasterizing again.
class TextCache {
    std::unordered_multimap<size_t, Label> labels;
    std::vector<uint8_t> data;
    JgeTexture *atlas = nullptr;
    uint32_t used = 0, uploaded = 0, capacity = 0, textBytes = 0, editBytes = 0, iconBytes = 0;
    float scale = 1;
    bool lcd = false;
public:
    TextCache() = default;
    TextCache(const TextCache &) = delete;
    ~TextCache();
    // Masks depend on the physical em size and on grayscale vs subpixel
    // coverage; changing either drops them (the texture allocation stays).
    void setMode(float dpi, bool subpixel) noexcept;
    bool subpixel() const noexcept { return lcd; }
    void replaceEntries(TextCache &candidate) noexcept;
    JgeStatus get(Text &text, std::string_view value, Font font, float wrapWidth, const Label *&out,
                  TextViewport viewport = {});
    // An SVG icon as a one-run coverage mask of pixels x pixels; the label's
    // rgba is the icon's average painted color. Cached like text.
    JgeStatus icon(std::string_view svg, uint32_t pixels, const Label *&out);
    JgeStatus upload(JgeDevice *device) noexcept;
    const JgeTexture *texture() const noexcept { return atlas; }
};
}
