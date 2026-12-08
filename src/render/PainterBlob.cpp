// jui_painter_blob: a smooth rounded union of boxes drawn by JUI's own
// region shader (Blob.hlsl). The painter owns the pipeline and creates it on
// first use, so callers need no shader setup. The whole shape is one region
// draw whose bounds cover the boxes plus their glow.
#include "Painter.h"
namespace {
using BYTE = unsigned char; // FXC header spelling, kept local (see Painter.cpp).
#include "JuiBlob_ps.h"
}
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
// Matches cbuffer Blob in Blob.hlsl; always sent whole so the shader never
// reads past the bound data.
struct BlobParameters {
    float fill[4], edge[4], glow[4];
    float shape[4];
    float info[4];
    float boxes[JUI_BLOB_MAX_BOXES][4];
};
static_assert(sizeof(BlobParameters) % 16 == 0 && sizeof(BlobParameters) <= 4096);

void premultiplied(const JgeColor &c, float out[4]) {
    const float a = std::clamp(c.a, 0.f, 1.f);
    out[0] = c.r * a; out[1] = c.g * a; out[2] = c.b * a; out[3] = a;
}

JgeStatus ensurePipeline(JuiPainter &p) {
    if (p.blobPipeline) return JGE_OK;
    uint32_t count = 0;
    const auto *attributes = jui::paint::vertexAttributes(count);
    const JgeShaderCode fragment{jui_blob_ps, sizeof jui_blob_ps, JGE_SHADER_DXBC};
    const JgePipelineDesc desc{sizeof desc, JGE_ABI_VERSION, jui::paint::vertexStage(), fragment, attributes, count,
        sizeof(jui::paint::Vertex), JGE_BLEND_PREMULTIPLIED, JGE_FILTER_LINEAR};
    return jge_pipeline_create(p.device, &desc, &p.blobPipeline);
}
}

JgeStatus jui_painter_blob(JuiPainter *p, const JuiPaintBlob *b) {
    const auto status = jui::paint::ownerStatus(p);
    if (status != JGE_OK) return status;
    if (!b || b->size < sizeof *b || b->abi_version != JUI_ABI_VERSION || !p->width ||
        b->count > JUI_BLOB_MAX_BOXES || (b->count && !b->boxes))
        return JGE_INVALID_ARGUMENT;
    for (const float value : {b->radius, b->blend, b->edge_width, b->glow})
        if (!std::isfinite(value) || value < 0) return JGE_INVALID_ARGUMENT;
    if (!b->count) return JGE_OK;

    BlobParameters parameters{};
    float left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    uint32_t used = 0;
    for (uint32_t i = 0; i < b->count; ++i) {
        const float *box = b->boxes + size_t(i) * 4;
        bool finite = true;
        for (unsigned k = 0; k < 4; ++k) finite = finite && std::isfinite(box[k]);
        if (!finite) return JGE_INVALID_ARGUMENT;
        if (box[2] <= 0 || box[3] <= 0) continue;
        std::memcpy(parameters.boxes[used++], box, sizeof(float) * 4);
        left = std::min(left, box[0]); top = std::min(top, box[1]);
        right = std::max(right, box[0] + box[2]); bottom = std::max(bottom, box[1] + box[3]);
    }
    if (!used) return JGE_OK;
    // The glow fades over about two radii; a smooth union can bulge by a
    // quarter of the blend distance.
    const float margin = std::ceil(b->glow * 2 + b->blend * .25f + 1);
    left -= margin; top -= margin; right += margin; bottom += margin;

    const auto created = ensurePipeline(*p);
    if (created != JGE_OK) return created;
    premultiplied(b->fill, parameters.fill);
    premultiplied(b->edge, parameters.edge);
    premultiplied(b->glow_color, parameters.glow);
    parameters.shape[0] = b->radius;
    parameters.shape[1] = b->blend;
    parameters.shape[2] = b->edge_width;
    parameters.shape[3] = b->glow;
    parameters.info[0] = float(used);
    return jui::paint::appendRegion(p, p->blobPipeline, left, top, right - left, bottom - top, b->clip,
        &parameters, sizeof parameters);
}
