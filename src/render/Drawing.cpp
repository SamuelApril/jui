#include <jui.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

namespace jui::drawing {
namespace {
constexpr JuiPaintTransform identity{1, 0, 0, 1, 0, 0};
bool empty(JgeRect rect) { return !rect.width || !rect.height; }
}

JgeColor Paint::channels(Color value) {
    return {float(value.red()) / 255, float(value.green()) / 255,
        float(value.blue()) / 255, float(value.alpha()) / 255};
}

Paint::Paint(JuiPainter *painter, JgeDevice *device, Size pixels, Point origin, double scale)
    : painter_(painter), device_(device), scale_(scale), origin_(origin),
      clip_{0, 0, uint32_t(pixels.width()), uint32_t(pixels.height())} {}

void Paint::save() {
    if (depth_ == std::size(saved_)) { status_ = JGE_LIMIT; return; }
    saved_[depth_++] = {clip_, origin_, scale_};
}

void Paint::restore() {
    if (!depth_) return;
    const auto &saved = saved_[--depth_];
    clip_ = saved.clip;
    origin_ = saved.origin;
    scale_ = saved.scale;
}

// physical = ((u - origin) * factor - origin_) * scale_
//          = (u - (origin + origin_ / factor)) * (factor * scale_)
void Paint::zoom(FloatPoint origin, double factor) {
    if (!(factor > 0) || !std::isfinite(factor)) { status_ = JGE_INVALID_ARGUMENT; return; }
    origin_ = origin + origin_ / factor;
    scale_ *= factor;
}

FloatBox Paint::physical(FloatBox box) const {
    return {(box.x() - origin_.x()) * scale_, (box.y() - origin_.y()) * scale_,
        box.width() * scale_, box.height() * scale_};
}

JgeRect Paint::scissor(FloatBox rect) const {
    if (rect.empty() || empty(clip_)) return {};
    rect = physical(rect);
    const auto x = std::max<double>(clip_.x, std::floor(rect.x()));
    const auto y = std::max<double>(clip_.y, std::floor(rect.y()));
    const auto r = std::min<double>(clip_.x + clip_.width, std::ceil(rect.right()));
    const auto b = std::min<double>(clip_.y + clip_.height, std::ceil(rect.bottom()));
    if (r <= x || b <= y) return {};
    return {uint32_t(x), uint32_t(y), uint32_t(r - x), uint32_t(b - y)};
}

void Paint::clipRect(FloatBox rect) { clip_ = scissor(rect); }

JgeStatus Paint::uploadBitmap(uint32_t width, uint32_t height, const void *pixels, size_t size,
                              uint32_t stride, JuiBitmap **out) {
    return jui_painter_upload_bitmap(painter_, width, height, pixels, size, stride, out);
}

void Paint::quad(JuiPaintKind kind, FloatBox box, Color top, Color bottom, double radius,
                 double stroke, JuiPaintTransform transform) {
    if (status_ != JGE_OK || empty(clip_) || box.empty()) return;
    const JuiPaintQuad quad{sizeof(quad), JUI_ABI_VERSION, kind,
        float(box.x()), float(box.y()), float(box.width()), float(box.height()), float(radius),
        float(stroke), transform, clip_, channels(top), channels(bottom)};
    status_ = jui_painter_quad(painter_, &quad);
}

void Paint::fillRect(FloatBox box, Color fill, double radius, double stroke) {
    if (!empty(scissor(box))) quad(JUI_PAINT_SOLID, physical(box), fill, fill, radius * scale_, stroke * scale_, identity);
}

void Paint::shadow(FloatBox caster, Color ink, double radius, FloatPoint offset, double blur) {
    if (status_ != JGE_OK || empty(clip_) || caster.empty() || !ink.alpha()) return;
    const auto box = physical(caster);
    const auto tint = channels(ink);
    const JuiPaintQuad shadow{sizeof(shadow), JUI_ABI_VERSION, JUI_PAINT_SHADOW,
        float(box.x()), float(box.y()), float(box.width()), float(box.height()), float(radius * scale_),
        float(std::max(blur * scale_ * .5, .5)), identity, clip_, tint, tint, nullptr,
        float(offset.x() * scale_), float(offset.y() * scale_)};
    status_ = jui_painter_quad(painter_, &shadow);
}

void Paint::line(FloatPoint start, FloatPoint end, Color color, double width) {
    const auto dx = (end.x() - start.x()) * scale_, dy = (end.y() - start.y()) * scale_;
    const auto length = std::hypot(dx, dy), stroke = width * scale_;
    if (length <= 0 || stroke <= 0) return;
    auto x = (start.x() - origin_.x()) * scale_, y = (start.y() - origin_.y()) * scale_;
    const auto align = [stroke](double value) { return std::round(value - stroke / 2) + stroke / 2; };
    if (dx == 0) x = align(x);
    if (dy == 0) y = align(y);
    const auto ux = float(dx / length), uy = float(dy / length);
    quad(JUI_PAINT_SOLID, {-stroke / 2, -stroke / 2, length + stroke, stroke}, color, color,
        0, 0, {ux, -uy, uy, ux, float(x), float(y)});
}

void Paint::polyline(const FloatPoint *points, size_t count, Color color, double width, double dash) {
    if (!points || count < 2 || width <= 0 || status_ != JGE_OK || empty(clip_)) return;
    const auto stroke = width * scale_;
    // Segments meet without overlapping, so translucent strokes do not
    // darken their joints; only the ends extend by half the width.
    const auto segment = [&](FloatPoint a, FloatPoint b, bool first, bool last) {
        const auto dx = (b.x() - a.x()) * scale_, dy = (b.y() - a.y()) * scale_;
        const auto length = std::hypot(dx, dy);
        if (length <= 0) return;
        const auto before = first ? stroke / 2 : 0, after = last ? stroke / 2 : 0;
        const auto ux = float(dx / length), uy = float(dy / length);
        quad(JUI_PAINT_SOLID, {-before, -stroke / 2, length + before + after, stroke}, color, color, 0, 0,
             {ux, -uy, uy, ux, float((a.x() - origin_.x()) * scale_), float((a.y() - origin_.y()) * scale_)});
    };
    if (dash <= 0) {
        for (size_t i = 1; i < count; ++i) segment(points[i - 1], points[i], i == 1, i + 1 == count);
        return;
    }
    // Dashes follow the path's length across its segments.
    bool drawing = true;
    double remaining = dash;
    for (size_t i = 1; i < count; ++i) {
        auto from = points[i - 1];
        const auto to = points[i];
        auto left = std::hypot(to.x() - from.x(), to.y() - from.y());
        while (left > 0) {
            const auto step = std::min(left, remaining);
            const auto t = step / left;
            const FloatPoint next{from.x() + (to.x() - from.x()) * t, from.y() + (to.y() - from.y()) * t};
            if (drawing) segment(from, next, true, true);
            from = next;
            left -= step;
            remaining -= step;
            if (remaining <= 0) { drawing = !drawing; remaining = dash; }
        }
    }
}

void Paint::stroke(const Curve &curve, Color color, double width, double dash) {
    const auto &points = curve.polyline();
    polyline(points.data(), points.size(), color, width, dash);
}

void Paint::triangle(FloatPoint a, FloatPoint b, FloatPoint c, Color color) {
    if (status_ != JGE_OK || empty(clip_)) return;
    const auto x = float((a.x() - origin_.x()) * scale_), y = float((a.y() - origin_.y()) * scale_);
    const auto bx = float((b.x() - a.x()) * scale_), by = float((b.y() - a.y()) * scale_);
    const auto cx = float((c.x() - a.x()) * scale_), cy = float((c.y() - a.y()) * scale_);
    if (double(bx) * cy - double(cx) * by == 0) return; // Degenerate: nothing to fill.
    quad(JUI_PAINT_TRIANGLE, {0, 0, 1, 1}, color, color, 0, 0, {bx, cx, by, cy, x, y});
}

void Paint::pattern(FloatBox box, JuiPaintKind kind, Color fill, double stroke, Color alternate) {
    if (!empty(scissor(box))) quad(kind, physical(box), fill, alternate, 0, stroke * scale_, identity);
}

void Paint::image(FloatBox box, const JgeTexture *texture) {
    if (!texture || status_ != JGE_OK || empty(scissor(box))) return;
    box = physical(box);
    constexpr JgeColor white{1, 1, 1, 1};
    const JuiPaintQuad quad{sizeof(quad), JUI_ABI_VERSION, JUI_PAINT_IMAGE, float(box.x()), float(box.y()),
        float(box.width()), float(box.height()), 0, 0, identity, clip_, white, white, texture, 0, 0, 1, 1};
    status_ = jui_painter_quad(painter_, &quad);
}

void Paint::region(FloatBox box, const JuiShader *shader, const void *parameters, size_t bytes) {
    if (!shader || status_ != JGE_OK || empty(scissor(box))) return;
    if (bytes > UINT32_MAX) { status_ = JGE_INVALID_ARGUMENT; return; }
    box = physical(box);
    const JuiPaintRegion region{sizeof(region), JUI_ABI_VERSION, shader, float(box.x()), float(box.y()),
        float(box.width()), float(box.height()), clip_, parameters, uint32_t(bytes)};
    status_ = jui_painter_region(painter_, &region);
}

void Paint::blob(const FloatBox *boxes, size_t count, const BlobStyle &style) {
    if (status_ != JGE_OK || empty(clip_) || !boxes || !count) return;
    std::vector<float> physicalBoxes;
    physicalBoxes.reserve(count * 4);
    for (size_t i = 0; i < count; ++i) {
        const auto box = physical(boxes[i]);
        physicalBoxes.insert(physicalBoxes.end(), {float(box.x()), float(box.y()), float(box.width()), float(box.height())});
    }
    JuiPaintBlob blob{sizeof(blob), JUI_ABI_VERSION, nullptr, 0, float(style.radius * scale_),
        float(style.blend * scale_), float(style.edgeWidth * scale_), float(style.glowRadius * scale_),
        channels(style.fill), channels(style.edge), channels(style.glow), clip_};
    if (count <= JUI_BLOB_MAX_BOXES) {
        blob.boxes = physicalBoxes.data();
        blob.count = uint32_t(count);
        status_ = jui_painter_blob(painter_, &blob);
        return;
    }
    // Taller shapes: bands of boxes in order, each drawn with a few
    // neighbours for a continuous outline and clipped to its own share of
    // the height (split halfway between adjacent bands) so nothing blends twice.
    constexpr size_t own = JUI_BLOB_MAX_BOXES - 16, context = 8;
    const auto top = [&](size_t i) { return physicalBoxes[i * 4 + 1]; };
    const auto bottom = [&](size_t i) { return physicalBoxes[i * 4 + 1] + physicalBoxes[i * 4 + 3]; };
    for (size_t first = 0; first < count && status_ == JGE_OK; first += own) {
        const size_t last = std::min(count, first + own);
        const size_t from = first > context ? first - context : 0, to = std::min(count, last + context);
        const double upper = first ? (bottom(first - 1) + top(first)) * .5 : -1e9;
        const double lower = last < count ? (bottom(last - 1) + top(last)) * .5 : 1e9;
        JgeRect band = clip_;
        const double y0 = std::max<double>(band.y, std::floor(upper)), y1 = std::min<double>(band.y + band.height, std::floor(lower));
        if (y1 <= y0) continue;
        band.y = uint32_t(y0);
        band.height = uint32_t(y1 - y0);
        blob.clip = band;
        blob.boxes = physicalBoxes.data() + from * 4;
        blob.count = uint32_t(to - from);
        status_ = jui_painter_blob(painter_, &blob);
    }
}

void Shader::release() {
    jui_shader_destroy(shader_);
    shader_ = nullptr;
    device_ = nullptr;
}

void Shader::draw(Paint &paint, FloatBox box, const void *parameters, size_t bytes) {
    // A recreated canvas may bring a new device; the old shader belongs to the old one.
    if (shader_ && device_ != paint.device()) release();
    if (!shader_) {
        status_ = jui_shader_create(paint.device(), fragment_, &shader_);
        if (status_ != JGE_OK) { shader_ = nullptr; return; }
        device_ = paint.device();
    }
    paint.region(box, shader_, parameters, bytes);
}

void Paint::text(const JuiTextLayout *layout, FloatPoint at, Color fill, bool overrideStyle) {
    text(layout, at, fill, overrideStyle, &clip_, 1);
}

void Paint::text(const JuiTextLayout *layout, FloatPoint at, Color fill, bool overrideStyle,
                 const JgeRect *clips, size_t count) {
    if (!layout || status_ != JGE_OK || !count || empty(clip_)) return;
    const JuiPaintTextDesc desc{sizeof(desc), JUI_ABI_VERSION, layout,
        float((at.x() - origin_.x()) * scale_), float((at.y() - origin_.y()) * scale_),
        float(scale_), fill.rgba(), clips, count, overrideStyle};
    status_ = jui_painter_text(painter_, &desc);
}
}
