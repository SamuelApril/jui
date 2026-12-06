#include "Painter.h"
#include "GlyphAtlas.h"
#include <cmath>
#include <new>

namespace {
JgeColor color(uint32_t rgba) noexcept {
    return {float(rgba >> 24) / 255, float((rgba >> 16) & 255) / 255,
        float((rgba >> 8) & 255) / 255, float(rgba & 255) / 255};
}

struct DrawText {
    JuiPainter &painter;
    float x, y, scale;
    const JgeRect *clips;
    size_t clipCount;
    JgeStatus status = JGE_OK;

    bool visible(float x, float y, float w, float h) const noexcept {
        for (size_t i = 0; i < clipCount; ++i) {
            const auto r = clips[i];
            if (r.width && r.height && x + w > r.x && x < double(r.x) + r.width &&
                y + h > r.y && y < double(r.y) + r.height) return true;
        }
        return false;
    }
    bool quad(JuiPaintQuad &q, bool lcd = false) {
        for (size_t i = 0; i < clipCount; ++i) {
            q.clip = clips[i];
            if (q.x + q.width <= q.clip.x || q.x >= double(q.clip.x) + q.clip.width ||
                q.y + q.height <= q.clip.y || q.y >= double(q.clip.y) + q.clip.height) continue;
            status = jui::paint::appendQuad(&painter, &q, lcd);
            if (status != JGE_OK) return false;
        }
        return true;
    }
    static bool glyphs(void *context, const JuiTextFace *face, float em, uint32_t rgba,
                       const JuiTextGlyph *values, size_t count) {
        auto &self = *static_cast<DrawText *>(context);
        const float size = em * self.scale;
        const auto tint = color(rgba);
        const bool opaque = self.painter.opaqueText && self.painter.hardware &&
            self.painter.textParameters[6] > 0 && tint.a == 1;
        try {
            for (size_t i = 0; i < count; ++i) {
                const auto &glyph = values[i];
                const float px = self.x + glyph.x * self.scale;
                const float py = self.y + glyph.y * self.scale;
                // Cull far-away glyphs before looking up or rasterizing masks.
                // A generous em margin covers italic overhangs and marks.
                if (!self.visible(px - 4 * size, py - 4 * size, 8 * size, 8 * size)) continue;
                constexpr int phases = jui::paint::glyphPhases;
                const double phased = std::round(double(px) * phases) / phases;
                const double x = std::floor(phased), y = std::round(py);
                const auto phase = uint8_t((phased - x) * phases);
                jui::paint::AtlasGlyph asset;
                const bool lcd = opaque && !(glyph.flags & JUI_TEXT_GLYPH_COLOR_LAYER);
                self.status = self.painter.atlas->find(face, glyph, size, phase, lcd, asset);
                if (self.status != JGE_OK) return false;
                if (!asset.texture) continue;
                if (lcd && !self.painter.lcdPipeline) {
                    self.status = jui::paint::ensureLcdPipeline(self.painter);
                    if (self.status != JGE_OK) return false;
                }
                const auto r = asset.texels;
                JuiPaintQuad quad{sizeof(quad), JUI_ABI_VERSION, JUI_PAINT_GLYPH,
                    float(x + asset.left), float(y + asset.top), float(r.width), float(r.height), 0, 0,
                    {1, 0, 0, 1, 0, 0}, {}, tint, tint, asset.texture,
                    float(r.x), float(r.y), float(r.x+r.width), float(r.y+r.height)};
                if (!self.quad(quad, lcd)) return false;
            }
            return true;
        } catch (const std::bad_alloc &) { self.status = JGE_OUT_OF_MEMORY; return false; }
    }
    static bool rule(void *context, const JuiTextRect *rect, uint32_t rgba) {
        auto &self = *static_cast<DrawText *>(context);
        if (rect->width <= 0 || rect->height <= 0) return true;
        const auto tint = color(rgba);
        const auto s = self.scale;
        JuiPaintQuad quad{sizeof(quad), JUI_ABI_VERSION, JUI_PAINT_SOLID,
            self.x + rect->x * s, self.y + rect->y * s, rect->width * s, rect->height * s,
            0, 0, {1, 0, 0, 1, 0, 0}, {}, tint, tint};
        return self.quad(quad);
    }
};

void prepareAtlas(JuiPainter &p) {
    // A recorded scene may still reference an older full atlas. Rotate it
    // only at the first text command of a new recording.
    if (!p.textBegun && p.atlas && p.atlas->full()) p.atlas.reset();
    if (!p.atlas) p.atlas = jui::paint::GlyphAtlas::acquire(p.device);
    p.textBegun = true;
}
}

JgeStatus jui_painter_glyph_stats(const JuiPainter *p,JuiGlyphAtlasStats *out) {
    if (!out || out->size<sizeof(*out) || out->abi_version!=JUI_ABI_VERSION) return JGE_INVALID_ARGUMENT;
    const auto status=jui::paint::ownerStatus(p);
    if (status!=JGE_OK) return status;
    *out=p->atlas?p->atlas->stats():JuiGlyphAtlasStats{sizeof(*out),JUI_ABI_VERSION};
    return JGE_OK;
}

JgeStatus jui_painter_text(JuiPainter *p, const JuiPaintTextDesc *desc) {
    const auto owner = jui::paint::ownerStatus(p);
    if (owner != JGE_OK) return owner;
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION || !desc->layout ||
        !p->width || (!desc->clips && desc->clip_count) || !std::isfinite(desc->x) || !std::isfinite(desc->y) ||
        !std::isfinite(desc->scale) || desc->scale <= 0) return JGE_INVALID_ARGUMENT;
    if (!desc->clip_count) return JGE_OK;
    try {
        prepareAtlas(*p);
        DrawText draw{*p, desc->x, desc->y, desc->scale, desc->clips, desc->clip_count};
        const auto status = jui_text_layout_draw(desc->layout, desc->rgba, desc->override_style,
            DrawText::glyphs, DrawText::rule, &draw);
        return draw.status != JGE_OK ? draw.status : status;
    } catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
}

JgeStatus jui_painter_glyph_run(JuiPainter *p, const JuiPaintGlyphRun *run) {
    const auto owner = jui::paint::ownerStatus(p);
    if (owner != JGE_OK) return owner;
    if (!run || run->size < sizeof(*run) || run->abi_version != JUI_ABI_VERSION || !p->width ||
        !run->face || (!run->glyphs && run->count) || !std::isfinite(run->x) || !std::isfinite(run->y) ||
        !std::isfinite(run->scale) || !std::isfinite(run->em) || run->scale <= 0 || run->em <= 0)
        return JGE_INVALID_ARGUMENT;
    if (!run->count || !run->clip.width || !run->clip.height) return JGE_OK;
    try {
        prepareAtlas(*p);
        DrawText draw{*p, run->x, run->y, run->scale, &run->clip, 1};
        DrawText::glyphs(&draw, run->face, run->em, run->rgba, run->glyphs, run->count);
        return draw.status;
    } catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
}
