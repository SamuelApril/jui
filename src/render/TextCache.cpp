#include "TextCache.h"
#include <algorithm>
#include <cstring>

namespace jui {
namespace {
constexpr uint32_t rowWidth = 1024; // Matches the packed coverage lookup in Scene.hlsl.
constexpr uint32_t maxRows = 4096;
constexpr uint32_t rows(uint32_t bytes) noexcept { return (bytes + rowWidth - 1) / rowWidth; }

JgeStatus textStatus(HRESULT result) noexcept {
    if (result == E_INVALIDARG)
        return JGE_INVALID_ARGUMENT;
    if (result == E_OUTOFMEMORY)
        return JGE_OUT_OF_MEMORY;
    if (result == HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER))
        return JGE_LIMIT;
    return JGE_PLATFORM_ERROR;
}
}

TextCache::~TextCache() {
    if (atlas)
        jge_texture_destroy(atlas);
}

void TextCache::replaceEntries(TextCache &candidate) noexcept {
    // Commit the measured entries only once the new view fits. Keep the
    // existing GPU allocation and overwrite its live range on the next frame.
    labels.swap(candidate.labels);
    lcd = candidate.lcd;
    data.swap(candidate.data);
    used = candidate.used;
    textBytes = candidate.textBytes;
    editBytes = candidate.editBytes;
    iconBytes = candidate.iconBytes;
    uploaded = 0;
}

void TextCache::setMode(float dpi, bool subpixel) noexcept {
    if (scale == dpi && lcd == subpixel) return;
    // Keep the texture allocation but no masks or placement from the previous
    // pixel grid or coverage format.
    labels.clear();
    data.clear();
    used = uploaded = textBytes = editBytes = iconBytes = 0;
    scale = dpi;
    lcd = subpixel;
}

JgeStatus TextCache::get(Text &text, std::string_view value, Font font, float wrapWidth, const Label *&out,
                        TextViewport viewport) {
    const auto role = fontKey(font);
    const size_t key = std::hash<std::string_view>{}(value) ^ (size_t(wrapWidth) << 4) ^ (size_t(role) << 20) ^
        std::hash<float>{}(viewport.left) ^ (std::hash<float>{}(viewport.right) << 1);
    const auto found = labels.equal_range(key);
    for (auto at = found.first; at != found.second; ++at) {
        if (at->second.font == role && at->second.wrapWidth == wrapWidth &&
            at->second.viewport == viewport && at->second.text == value) {
            out = &at->second;
            return JGE_OK;
        }
    }
    // Long inputs share the mask budget but have their own key budget. A
    // recent caret scroll may reuse a clipped run even at the largest value.
    const bool clipped = viewport.active();
    auto &retained = clipped ? editBytes : textBytes;
    const auto budget = clipped ? 2 * JUI_INPUT_MAX_BYTES : maxText;
    if (labels.size() == maxNodes || value.size() > budget - retained)
        return JGE_LIMIT;

    Label label{std::string(value), role, wrapWidth, viewport, {}, {}};
    std::vector<TextRun> shaped;
    const auto prepared = text.prepare(value, font, wrapWidth, scale, lcd, label.size, shaped, viewport);
    if (FAILED(prepared))
        return textStatus(prepared);
    uint32_t end = used;
    for (const auto &run : shaped) {
        const auto count = uint32_t(run.coverage.size());
        if (count > rowWidth * maxRows - end)
            return JGE_LIMIT;
        label.runs.push_back({run.left, run.top, run.width, run.height, end});
        end += count;
    }
    if (data.size() < size_t(rows(end)) * rowWidth)
        data.resize(size_t(rows(end)) * rowWidth);
    uint32_t first = used;
    for (const auto &run : shaped) {
        std::memcpy(data.data() + first, run.coverage.data(), run.coverage.size());
        first += uint32_t(run.coverage.size());
    }
    out = &labels.emplace(key, std::move(label))->second;
    used = end;
    retained += uint32_t(value.size());
    return JGE_OK;
}

JgeStatus TextCache::icon(std::string_view svg, uint32_t pixels, const Label *&out) {
    constexpr uint32_t iconRole = UINT32_MAX; // Never a fontKey.
    constexpr uint32_t maxIconKeys = 128 * 1024;
    if (svg.empty() || svg.size() > JUI_LIST_ICON_MAX_BYTES || !pixels || pixels > 256) return JGE_INVALID_ARGUMENT;
    const size_t key = std::hash<std::string_view>{}(svg) ^ (size_t(pixels) << 4) ^ (size_t(iconRole) << 20);
    const auto found = labels.equal_range(key);
    for (auto at = found.first; at != found.second; ++at) {
        if (at->second.font == iconRole && at->second.wrapWidth == float(pixels) &&
            at->second.text == svg) {
            out = &at->second;
            return out->runs.empty() ? JGE_INVALID_ARGUMENT : JGE_OK;
        }
    }
    if (labels.size() == maxNodes || svg.size() > maxIconKeys - iconBytes) return JGE_LIMIT;
    const auto area = size_t(pixels) * pixels;
    const auto count = uint32_t(area * (lcd ? 3 : 1));
    if (count > rowWidth * maxRows - used) return JGE_LIMIT;
    std::vector<uint8_t> bgra(area * 4);
    Label label{std::string(svg), iconRole, float(pixels), {}, {float(pixels) / scale, float(pixels) / scale}, {}};
    if (const auto result = jui_svg_rasterize(svg.data(), svg.size(), pixels, pixels, 0, bgra.data(), bgra.size());
        result != JGE_OK) {
        // Cache invalid markup under the same bounded key budget. Temporary
        // platform failures can recover on a later repaint.
        if (result == JGE_INVALID_ARGUMENT || result == JGE_UNSUPPORTED) {
            labels.emplace(key, std::move(label));
            iconBytes += uint32_t(svg.size());
        }
        return result;
    }
    // Coverage is the painted alpha; the color is the alpha-weighted mean of
    // the premultiplied pixels, which is exact for one-color icons.
    uint64_t red = 0, green = 0, blue = 0, alpha = 0;
    if (data.size() < size_t(rows(used + count)) * rowWidth)
        data.resize(size_t(rows(used + count)) * rowWidth);
    auto *mask = data.data() + used;
    for (size_t i = 0; i < area; ++i) {
        const auto *pixel = bgra.data() + i * 4;
        blue += pixel[0]; green += pixel[1]; red += pixel[2]; alpha += pixel[3];
        for (unsigned channel = 0; channel < (lcd ? 3u : 1u); ++channel) *mask++ = pixel[3];
    }
    const auto component = [&](uint64_t sum) { return alpha ? uint32_t(std::min<uint64_t>(255, sum * 255 / alpha)) : 0u; };
    label.runs.push_back({0, 0, pixels, pixels, used});
    label.rgba = component(red) << 24 | component(green) << 16 | component(blue) << 8 | 255u;
    out = &labels.emplace(key, std::move(label))->second;
    iconBytes += uint32_t(svg.size());
    used += count;
    return JGE_OK;
}

JgeStatus TextCache::upload(JgeDevice *device) noexcept {
    if (uploaded == used)
        return JGE_OK;
    const auto end = rows(used);
    JgeTexture *target = atlas;
    auto height = capacity;
    const bool grow = end > capacity;
    if (grow) {
        height = std::max(4u, capacity);
        while (height < end)
            height *= 2;
        const JgeTextureDesc description{sizeof(JgeTextureDesc), JGE_ABI_VERSION, rowWidth, height,
                                         JGE_TEXTURE_R8_UNORM};
        if (const auto result = jge_texture_create(device, &description, &target); result != JGE_OK)
            return result;
    }
    const auto first = grow ? 0 : uploaded / rowWidth;
    const uint32_t pitch = rowWidth;
    const auto result = jge_texture_write(target, {0, first, rowWidth, end - first},
        data.data() + size_t(first) * rowWidth, size_t(end - first) * pitch, pitch);
    if (grow) {
        if (result != JGE_OK) {
            jge_texture_destroy(target);
            return result;
        }
        if (atlas)
            jge_texture_destroy(atlas);
        atlas = target;
        capacity = height;
    }
    if (result == JGE_OK)
        uploaded = used;
    return result;
}
}
