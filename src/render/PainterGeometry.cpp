#include "Painter.h"
#include <algorithm>
#include <cmath>

namespace {
bool colorValid(JgeColor c) noexcept {
    return c.r >= 0 && c.r <= 1 && c.g >= 0 && c.g <= 1 &&
           c.b >= 0 && c.b <= 1 && c.a >= 0 && c.a <= 1;
}
uint32_t packed(JgeColor c) noexcept {
    const auto byte = [](float v) { return uint32_t(v * 255.f + .5f); };
    return byte(c.r * c.a) | (byte(c.g * c.a) << 8) |
           (byte(c.b * c.a) << 16) | (byte(c.a) << 24);
}
bool equal(JgeRect a, JgeRect b) noexcept {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}
}

JgeStatus jui::paint::appendQuad(JuiPainter *p, const JuiPaintQuad *q, bool lcd) {
    const auto status = jui::paint::ownerStatus(p);
    if (status != JGE_OK) return status;
    if (!q || q->size < sizeof *q || q->abi_version != JUI_ABI_VERSION || !p->width ||
        q->kind > JUI_PAINT_SHADOW || !colorValid(q->top) || !colorValid(q->bottom) ||
        ((q->kind >= JUI_PAINT_IMAGE && q->kind <= JUI_PAINT_GLYPH) != (q->texture != nullptr)))
        return JGE_INVALID_ARGUMENT;
    const bool shadow = q->kind == JUI_PAINT_SHADOW;
    const auto &t = q->transform;
    const float values[]{q->x, q->y, q->width, q->height, q->radius, q->stroke,
        t.xx, t.xy, t.yx, t.yy, t.tx, t.ty, q->u0, q->v0, q->u1, q->v1};
    for (float value : values)
        if (!std::isfinite(value)) return JGE_INVALID_ARGUMENT;
    if (q->width <= 0 || q->height <= 0 || q->radius < 0 || q->stroke < (shadow ? .5f : 0.f))
        return JGE_INVALID_ARGUMENT;
    const double determinant = double(t.xx) * t.yy - double(t.xy) * t.yx;
    if (!determinant) return JGE_INVALID_ARGUMENT;
    if (q->texture) {
        JgeTextureDesc info{sizeof info, JGE_ABI_VERSION};
        const auto checked = jge_texture_info(q->texture, &info);
        if (checked != JGE_OK) return checked;
        if (q->kind == JUI_PAINT_IMAGE) {
            if (info.format != JGE_TEXTURE_BGRA8_UNORM && info.format != JGE_TEXTURE_RGBA8_UNORM) return JGE_UNSUPPORTED;
        } else if (info.format != (lcd ? JGE_TEXTURE_RGBA8_UNORM : JGE_TEXTURE_R8_UNORM)) return JGE_UNSUPPORTED;
    }
    JgeRect clip = q->clip;
    if (clip.x >= p->width || clip.y >= p->height || !clip.width || !clip.height)
        return JGE_OK;
    clip.width = std::min(clip.width, p->width - clip.x);
    clip.height = std::min(clip.height, p->height - clip.y);
    const auto pipeline = lcd ? p->lcdPipeline : p->pipeline;
    const bool merge = p->batchCount && p->draws[p->batchCount - 1].pipeline == pipeline &&
                       p->draws[p->batchCount - 1].texture == q->texture &&
                       equal(p->draws[p->batchCount - 1].clip, clip) &&
                       !p->draws[p->batchCount - 1].parameter_bytes; // Never extend a shader region.
    if (p->quadCount == p->quadCapacity || (!merge && p->batchCount == p->batchCapacity))
        return JGE_LIMIT;
    // Expand by a target pixel mapped back into local space so rotated edges
    // retain their outside antialias ramp instead of clipping at the quad edge.
    const bool pad=q->kind!=JUI_PAINT_GLYPH;
    const double padX = pad ? (std::abs(double(t.yy)) + std::abs(double(t.xy))) / std::abs(determinant) : 0;
    const double padY = pad ? (std::abs(double(t.xx)) + std::abs(double(t.yx))) / std::abs(determinant) : 0;
    const double reach = shadow ? 3. * q->stroke : 0.;
    const double offsetX = shadow ? q->u0 : 0., offsetY = shadow ? q->v0 : 0.;
    const double xs[]{offsetX - reach - padX, q->width + offsetX + reach + padX},
                 ys[]{offsetY - reach - padY, q->height + offsetY + reach + padY};
    jui::paint::Vertex corners[4]{};
    for (unsigned i = 0; i < 4; ++i) {
        const double localX = xs[i & 1], localY = ys[i >> 1];
        const double x = q->x + localX, y = q->y + localY;
        auto &v = corners[i];
        v.x = float((t.xx * x + t.xy * y + t.tx) * 2 / p->width - 1);
        v.y = float(1 - (t.yx * x + t.yy * y + t.ty) * 2 / p->height);
        v.localX = float(localX / q->width); v.localY = float(localY / q->height);
        v.u = shadow ? q->u0 : float(q->u0 + (double(q->u1) - q->u0) * v.localX);
        v.v = shadow ? q->v0 : float(q->v0 + (double(q->v1) - q->v0) * v.localY);
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.localX) ||
            !std::isfinite(v.localY) || !std::isfinite(v.u) || !std::isfinite(v.v))
            return JGE_INVALID_ARGUMENT;
        v.top = packed(q->top); v.bottom = packed(q->bottom);
        v.halfWidth = q->width * .5f; v.halfHeight = q->height * .5f;
        v.radius = std::min(q->radius, std::min(v.halfWidth, v.halfHeight));
        v.stroke = q->stroke; v.kind = float(q->kind);
    }
    // Commit only after all geometry and capacity checks pass.
    constexpr unsigned indices[]{0, 1, 2, 2, 1, 3};
    const uint32_t first = p->quadCount * 6;
    for (unsigned i = 0; i < 6; ++i) p->vertices[first + i] = corners[indices[i]];
    if (merge) p->draws[p->batchCount - 1].vertex_count += 6;
    else p->draws[p->batchCount++] = {pipeline, q->texture, first, 6, clip};
    ++p->quadCount;
    p->dirty = true;
    return JGE_OK;
}

JgeStatus jui_painter_quad(JuiPainter *p, const JuiPaintQuad *q) {
    return jui::paint::appendQuad(p, q);
}
