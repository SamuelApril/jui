// jui::drawing::Icon: one cached raster of an SVG per physical size and tint.
#include <jui.h>
#include <cmath>

namespace jui::drawing {
void Icon::setSource(std::string svg) {
    if (svg == svg_) return;
    svg_ = std::move(svg);
    release();
    pixels_.clear();
    width_ = height_ = tint_ = 0;
    failed_ = false;
}

void Icon::release() {
    if (texture_) jui_bitmap_destroy(texture_);
    texture_ = nullptr;
}

void Icon::draw(Paint &paint, FloatBox box, Color tint) {
    if (svg_.empty() || box.empty()) return;
    const auto width = uint32_t(std::lround(box.width() * paint.scale()));
    const auto height = uint32_t(std::lround(box.height() * paint.scale()));
    if (!width || !height) return;
    if (width != width_ || height != height_ || tint.rgba() != tint_) {
        // The previous frame no longer borrows the texture once a new scene
        // records this icon, so it can be replaced here.
        release();
        width_ = width;
        height_ = height;
        tint_ = tint.rgba();
        pixels_.resize(size_t(width) * height * 4);
        failed_ = jui_svg_rasterize(svg_.data(), svg_.size(), width, height, tint_, pixels_.data(), pixels_.size()) != JGE_OK;
        if (failed_) pixels_.clear();
    }
    if (failed_) return;
    if (!texture_ && paint.uploadBitmap(width, height, pixels_.data(), pixels_.size(), width * 4, &texture_) != JGE_OK) {
        texture_ = nullptr;
        return;
    }
    paint.image(box, texture_);
}
} // namespace jui::drawing
