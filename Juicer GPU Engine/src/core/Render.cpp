#include "Resources.h"

namespace {
uint32_t attributeSize(JgeVertexFormat format) noexcept {
    switch (format) {
    case JGE_VERTEX_FLOAT2: return 8;
    case JGE_VERTEX_FLOAT4: return 16;
    case JGE_VERTEX_UNORM8X4: return 4;
    default: return 0;
    }
}
}

JgeStatus jge_pipeline_create(JgeDevice *device, const JgePipelineDesc *desc, JgePipeline **out) {
    if (!out)
        return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!jge::valid(desc) || !desc->vertex.data || !desc->vertex.bytes ||
        !desc->fragment.data || !desc->fragment.bytes || !desc->attributes || !desc->attribute_count ||
        desc->blend > JGE_BLEND_INVERT || desc->filter > JGE_FILTER_LINEAR_MIRROR_X)
        return JGE_INVALID_ARGUMENT;
    const auto status = jge::ownerStatus(device);
    if (status != JGE_OK)
        return status;
    if (desc->attribute_count > jge::vertexAttributeLimit || desc->stride > jge::vertexStrideLimit)
        return JGE_LIMIT;
    for (uint32_t i = 0; i < desc->attribute_count; ++i) {
        const auto &attribute = desc->attributes[i];
        const auto size = attributeSize(attribute.format);
        if (!size || attribute.offset > desc->stride || size > desc->stride - attribute.offset || attribute.offset % 4)
            return JGE_INVALID_ARGUMENT;
    }
    return jge::createChild(device, [&] { return device->ops.createPipeline(*device, *desc, out); });
}

JgeStatus jge_pipeline_destroy(JgePipeline *pipeline) {
    return jge::destroyChild(pipeline, &jge::Backend::destroyPipeline);
}

JgeStatus jge_surface_ready(JgeSurface *surface, const JgeDevice *device) {
    const auto status = jge::childOwner(surface);
    if (status != JGE_OK)
        return status;
    if (device != surface->device)
        return JGE_INVALID_ARGUMENT;
    return device->ops.ready(*surface);
}

JgeStatus jge_surface_size(const JgeSurface *surface, uint32_t *width, uint32_t *height) {
    if (!width || !height)
        return JGE_INVALID_ARGUMENT;
    const auto status = jge::childOwner(surface);
    if (status == JGE_OK) {
        *width = surface->width;
        *height = surface->height;
    }
    return status;
}

JgeStatus jge_surface_render(JgeSurface *surface, const JgeRenderPass *pass) {
    if (!jge::validPass(pass) || !jge::normalized(pass->clear) ||
        (pass->draw_count && (!pass->vertices || !pass->draws)))
        return JGE_INVALID_ARGUMENT;
    const auto status = jge::childOwner(surface);
    if (status != JGE_OK)
        return status;
    if (!pass->draw_count || !surface->width || !surface->height)
        return surface->device->ops.clear(*surface, pass->clear);
    const auto validated = jge::validateDraws(surface->device, surface->width, surface->height, *pass);
    return validated == JGE_OK ? surface->device->ops.render(*surface, *pass) : validated;
}

JgeStatus jge::validateDraws(const JgeDevice *device, uint32_t width, uint32_t height,
                            const JgeRenderPass &pass, const JgeTexture *target) noexcept {
    if (pass.vertices && pass.vertices->device != device)
        return JGE_INVALID_ARGUMENT;
    if (!pass.draw_count)
        return JGE_OK;
    if (!pass.vertices || !pass.draws || pass.vertices->device != device)
        return JGE_INVALID_ARGUMENT;

    // Validate the entire pass before drawing. Compare counts in vertices to
    // avoid overflowing an offset even when first_vertex is untrusted.
    for (uint32_t i = 0; i < pass.draw_count; ++i) {
        const auto &draw = pass.draws[i];
        if (!draw.pipeline || draw.pipeline->device != device ||
            (draw.texture && (draw.texture->device != device || draw.texture == target)) ||
            !draw.vertex_count || draw.vertex_count % 3 || !jge::inBounds(draw.clip, width, height) ||
            draw.parameter_bytes > jge::passParameterLimit || draw.parameter_bytes % 16 ||
            (draw.parameter_bytes && !draw.parameters))
            return JGE_INVALID_ARGUMENT;
        const auto available = pass.vertices->initialized / draw.pipeline->stride;
        if (draw.first_vertex >= available || draw.vertex_count > available - draw.first_vertex)
            return JGE_INVALID_ARGUMENT;
    }
    return JGE_OK;
}
