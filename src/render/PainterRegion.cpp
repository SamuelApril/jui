// Shader regions: application pixel shaders drawn inside the painter's own
// ordered recording, so custom GPU content (color fields, previews, canvas
// effects) reaches the screen through the same JUI path as everything else.
//
// A region is one quad in the painter's vertex stream with the painter's
// vertex stage and the caller's fragment stage. uv/local run 0..1 over the
// region and shape.xy holds its half size in physical pixels (see
// JuiRegionFragment in jui.h). Its data is copied into the recording and bound
// at b1 for that draw only; regions never merge, so each keeps its own data.
#include "Painter.h"
#include <cmath>
#include <cstring>
#include <algorithm>
#include <new>

struct JuiShader {
    JgeDevice *device = nullptr;
    JgePipeline *pipeline = nullptr;
    ~JuiShader() {
        jge_pipeline_destroy(pipeline);
        if (device) jge_device_release(device);
    }
};

JgeStatus jui_shader_create(JgeDevice *device, JgeShaderCode fragment, JuiShader **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!device || !fragment.data || !fragment.bytes) return JGE_INVALID_ARGUMENT;
    uint32_t count = 0;
    const auto *attributes = jui::paint::vertexAttributes(count);
    const JgePipelineDesc desc{sizeof desc, JGE_ABI_VERSION, jui::paint::vertexStage(), fragment, attributes, count,
        sizeof(jui::paint::Vertex), JGE_BLEND_PREMULTIPLIED, JGE_FILTER_LINEAR};
    std::unique_ptr<JuiShader> shader(new (std::nothrow) JuiShader);
    if (!shader) return JGE_OUT_OF_MEMORY;
    auto result = jge_device_retain(device);
    if (result != JGE_OK) return result;
    shader->device = device;
    result = jge_pipeline_create(device, &desc, &shader->pipeline);
    if (result == JGE_OK) *out = shader.release();
    return result;
}

void jui_shader_destroy(JuiShader *shader) { delete shader; }

JgeStatus jui_painter_region(JuiPainter *p, const JuiPaintRegion *r) {
    const auto status = jui::paint::ownerStatus(p);
    if (status != JGE_OK) return status;
    if (!r || r->size < sizeof *r || r->abi_version != JUI_ABI_VERSION || !r->shader || !p->width ||
        r->shader->device != p->device || r->parameter_bytes > 4096 || r->parameter_bytes % 16 ||
        (r->parameter_bytes && !r->parameters))
        return JGE_INVALID_ARGUMENT;
    return jui::paint::appendRegion(p, r->shader->pipeline, r->x, r->y, r->width, r->height, r->clip,
        r->parameters, r->parameter_bytes);
}

// One region quad with its own pipeline and copied b1 data. Shared by
// application regions and JUI's built-in region shaders (blob).
JgeStatus jui::paint::appendRegion(JuiPainter *p, JgePipeline *pipeline, float x, float y, float width,
    float height, JgeRect clip, const void *parameters, uint32_t parameterBytes) {
    for (const float value : {x, y, width, height})
        if (!std::isfinite(value)) return JGE_INVALID_ARGUMENT;
    if (width <= 0 || height <= 0) return JGE_INVALID_ARGUMENT;
    if (clip.x >= p->width || clip.y >= p->height || !clip.width || !clip.height) return JGE_OK;
    clip.width = std::min(clip.width, p->width - clip.x);
    clip.height = std::min(clip.height, p->height - clip.y);
    if (p->quadCount == p->quadCapacity || p->batchCount == p->batchCapacity) return JGE_LIMIT;
    const auto offset = p->regionBytes.size();
    try {
        p->regionBytes.resize(offset + parameterBytes);
    } catch (const std::bad_alloc &) {
        return JGE_OUT_OF_MEMORY;
    }
    if (parameterBytes) std::memcpy(p->regionBytes.data() + offset, parameters, parameterBytes);

    jui::paint::Vertex corners[4]{};
    for (unsigned i = 0; i < 4; ++i) {
        const float localX = float(i & 1), localY = float(i >> 1);
        auto &v = corners[i];
        v.x = (x + localX * width) * 2 / float(p->width) - 1;
        v.y = 1 - (y + localY * height) * 2 / float(p->height);
        v.u = v.localX = localX;
        v.v = v.localY = localY;
        v.halfWidth = width * .5f;
        v.halfHeight = height * .5f;
    }
    constexpr unsigned indices[]{0, 1, 2, 2, 1, 3};
    const uint32_t first = p->quadCount * 6;
    for (unsigned i = 0; i < 6; ++i) p->vertices[first + i] = corners[indices[i]];
    // The pointer is filled in when the pass is prepared (Painter.cpp).
    p->parameterOffsets[p->batchCount] = uint32_t(offset);
    p->draws[p->batchCount++] = {pipeline, nullptr, first, 6, clip, nullptr, parameterBytes};
    ++p->quadCount;
    p->dirty = true;
    return JGE_OK;
}
