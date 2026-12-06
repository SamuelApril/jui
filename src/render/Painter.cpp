#include "Painter.h"
namespace {
// FXC headers spell byte arrays with the Windows BYTE typedef. Keep that
// spelling local instead of importing platform headers into the painter.
using BYTE = unsigned char;
#include "JuiPainter_vs.h"
#include "JuiPainter_ps.h"
#include "JuiPainterLcd_ps.h"
}
#include <limits>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <new>

namespace {
using jui::paint::Vertex;

constexpr JgeVertexAttribute attributes[]{
        {offsetof(Vertex, x), JGE_VERTEX_FLOAT2}, {offsetof(Vertex, u), JGE_VERTEX_FLOAT2},
        {offsetof(Vertex, localX), JGE_VERTEX_FLOAT2}, {offsetof(Vertex, top), JGE_VERTEX_UNORM8X4},
        {offsetof(Vertex, bottom), JGE_VERTEX_UNORM8X4}, {offsetof(Vertex, halfWidth), JGE_VERTEX_FLOAT4},
        {offsetof(Vertex, kind), JGE_VERTEX_FLOAT2}};

JgeStatus createPipeline(JuiPainter &p, bool lcd = false) {
    const JgePipelineDesc desc{sizeof desc, JGE_ABI_VERSION,
        {jui_painter_vs, sizeof jui_painter_vs, JGE_SHADER_DXBC},
        lcd ? JgeShaderCode{jui_painter_lcd_ps, sizeof jui_painter_lcd_ps, JGE_SHADER_DXBC}
            : JgeShaderCode{jui_painter_ps, sizeof jui_painter_ps, JGE_SHADER_DXBC},
        attributes, 7, sizeof(Vertex), lcd ? JGE_BLEND_LCD : JGE_BLEND_PREMULTIPLIED, JGE_FILTER_LINEAR};
    return jge_pipeline_create(p.device, &desc, lcd ? &p.lcdPipeline : &p.pipeline);
}

JgeStatus prepare(JuiPainter &p, JgeColor clear, JgeRenderPass &pass) {
    // An unchanged scene reuses both CPU geometry and uploaded vertices.
    if (p.dirty && p.quadCount) {
        const auto result = jge_vertex_buffer_write(p.buffer, p.vertices.get(),
            p.quadCount * 6 * uint32_t(sizeof(Vertex)));
        if (result != JGE_OK) return result;
        ++p.uploadCount;
        p.uploadedBytes += uint64_t(p.quadCount) * 6 * sizeof(Vertex);
    }
    p.dirty = false;
    // Region draws point into this recording's data; the vector is stable now.
    for (uint32_t i = 0; i < p.batchCount; ++i)
        if (p.draws[i].parameter_bytes) p.draws[i].parameters = p.regionBytes.data() + p.parameterOffsets[i];
    pass = {sizeof pass, JGE_ABI_VERSION, p.buffer, p.draws.get(), p.batchCount, clear,
        p.textParameters.data(), uint32_t(sizeof(p.textParameters))};
    return JGE_OK;
}

JgeStatus reserve(JuiPainter &p,uint32_t quads,uint32_t batches) {
    if (!quads || !batches || batches>quads) return JGE_INVALID_ARGUMENT;
    if (quads>std::numeric_limits<uint32_t>::max()/(6*sizeof(Vertex))) return JGE_LIMIT;
    const JgeVertexBufferDesc desc{sizeof desc,JGE_ABI_VERSION,quads*6*uint32_t(sizeof(Vertex))};
    JgeVertexBuffer *buffer=nullptr;
    const auto status=jge_vertex_buffer_create(p.device,&desc,&buffer);
    if (status!=JGE_OK) return status;
    std::unique_ptr<Vertex[]> vertices(new(std::nothrow) Vertex[size_t(quads)*6]);
    std::unique_ptr<JgeDraw[]> draws(new(std::nothrow) JgeDraw[batches]);
    std::unique_ptr<uint32_t[]> offsets(new(std::nothrow) uint32_t[batches]);
    if (!vertices || !draws || !offsets) { jge_vertex_buffer_destroy(buffer); return JGE_OUT_OF_MEMORY; }
    jge_vertex_buffer_destroy(p.buffer);
    p.buffer=buffer;
    p.vertices=std::move(vertices);
    p.draws=std::move(draws);
    p.parameterOffsets=std::move(offsets);
    p.regionBytes.clear();
    p.quadCapacity=quads; p.batchCapacity=batches;
    p.quadCount=p.batchCount=0;
    p.dirty=false; p.textBegun=false;
    return JGE_OK;
}
}

JgeStatus jui::paint::ensureLcdPipeline(JuiPainter &p) {
    return p.lcdPipeline ? JGE_OK : createPipeline(p, true);
}

JgeStatus jui_painter_create(JgeDevice *device, const JuiPainterDesc *desc, JuiPainter **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!desc || desc->size < sizeof *desc || desc->abi_version != JUI_ABI_VERSION ||
        !desc->quad_capacity || !desc->batch_capacity || desc->batch_capacity > desc->quad_capacity)
        return JGE_INVALID_ARGUMENT;
    if (desc->quad_capacity > std::numeric_limits<uint32_t>::max() / (6 * sizeof(Vertex)))
        return JGE_LIMIT;
    JgeDeviceInfo info{sizeof info, JGE_ABI_VERSION};
    const auto checked = jge_device_info(device, &info);
    if (checked != JGE_OK) return checked;
    std::unique_ptr<JuiPainter> p(new (std::nothrow) JuiPainter);
    if (!p) return JGE_OUT_OF_MEMORY;
    const auto retained = jge_device_retain(device);
    if (retained != JGE_OK) return retained;
    p->device = device;
    p->hardware = info.adapter == JGE_ADAPTER_HARDWARE;
    p->extentLimit = info.texture_2d_limit;
    // Reserve GPU budget first; failed admission does not allocate CPU arrays.
    auto result = reserve(*p,desc->quad_capacity,desc->batch_capacity);
    if (result != JGE_OK) return result;
    result = createPipeline(*p);
    if (result == JGE_OK) *out = p.release();
    return result;
}

JgeStatus jui_painter_reserve(JuiPainter *p,uint32_t quads,uint32_t batches) {
    const auto status=jui::paint::ownerStatus(p);
    if (status!=JGE_OK) return status;
    if (quads<p->quadCapacity || batches<p->batchCapacity) return JGE_INVALID_ARGUMENT;
    if (quads==p->quadCapacity && batches==p->batchCapacity) return JGE_OK;
    return reserve(*p,quads,batches);
}

JgeStatus jui_painter_destroy(JuiPainter *p) {
    if (!p) return JGE_OK;
    const auto status = jui::paint::ownerStatus(p);
    if (status == JGE_OK) delete p;
    return status;
}

bool jui_painter_hardware(const JuiPainter *p) {
    return jui::paint::ownerStatus(p) == JGE_OK && p->hardware;
}

JgeStatus jui_painter_upload_bitmap(JuiPainter *p, uint32_t width, uint32_t height,
                                   const void *pixels, size_t size, uint32_t stride, JuiBitmap **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    const auto owner = jui::paint::ownerStatus(p);
    if (owner != JGE_OK) return owner;
    if (!pixels || !width || !height || uint64_t(width) * 4 > stride ||
        uint64_t(stride) * (height - 1) + uint64_t(width) * 4 > size) return JGE_INVALID_ARGUMENT;
    const JgeTextureDesc desc{sizeof(desc), JGE_ABI_VERSION, width, height, JGE_TEXTURE_BGRA8_UNORM};
    JgeTexture *texture = nullptr;
    auto result = jge_texture_create(p->device, &desc, &texture);
    if (result != JGE_OK) return result;
    result = jge_texture_write(texture, {0, 0, width, height}, pixels, size, stride);
    if (result == JGE_OK) *out = texture;
    else jge_texture_destroy(texture);
    return result;
}

void jui_bitmap_destroy(JuiBitmap *bitmap) { jge_texture_destroy(bitmap); }

JgeStatus jui_painter_stats(const JuiPainter *p, JuiPainterStats *out) {
    if (!out || out->size < sizeof *out || out->abi_version != JUI_ABI_VERSION)
        return JGE_INVALID_ARGUMENT;
    const auto status = jui::paint::ownerStatus(p);
    if (status != JGE_OK) return status;
    const uint64_t geometry = uint64_t(p->quadCapacity) * 6 * sizeof(Vertex);
    *out = {sizeof *out, JUI_ABI_VERSION,
        sizeof(JuiPainter) + geometry + uint64_t(p->batchCapacity) * sizeof(JgeDraw),
        geometry, p->uploadCount, p->uploadedBytes, p->quadCount, p->batchCount};
    return JGE_OK;
}

JgeStatus jui_painter_begin(JuiPainter *p, uint32_t width, uint32_t height) {
    const auto status = jui::paint::ownerStatus(p);
    if (status != JGE_OK) return status;
    if (!width || !height) return JGE_INVALID_ARGUMENT;
    if (width > p->extentLimit || height > p->extentLimit) return JGE_LIMIT;
    p->width = width; p->height = height;
    p->quadCount = p->batchCount = 0;
    p->regionBytes.clear(); // Keeps capacity: steady frames do not allocate.
    p->dirty = false;
    p->textBegun = false;
    return JGE_OK;
}

JgeStatus jui_painter_text_parameters(JuiPainter *p, const JuiTextRenderParams *params) {
    const auto status=jui::paint::ownerStatus(p);
    if (status!=JGE_OK) return status;
    if (!params) { p->textParameters={}; return JGE_OK; }
    for (float c:params->gamma_ratios) if (!std::isfinite(c)) return JGE_INVALID_ARGUMENT;
    if (!std::isfinite(params->grayscale_contrast) || params->grayscale_contrast<0 ||
        !std::isfinite(params->contrast) || params->contrast<0 ||
        !std::isfinite(params->cleartype_level)) return JGE_INVALID_ARGUMENT;
    const auto display = params->pixel_geometry == 1 || params->pixel_geometry == 2;
    p->textParameters={params->gamma_ratios[0],params->gamma_ratios[1],params->gamma_ratios[2],params->gamma_ratios[3],
        params->grayscale_contrast,params->contrast,display ? std::clamp(params->cleartype_level,0.f,1.f) : 0.f,
        params->pixel_geometry==2 ? 1.f : 0.f};
    return JGE_OK;
}

JgeStatus jui_painter_opaque_text(JuiPainter *p, bool lcd) {
    const auto status = jui::paint::ownerStatus(p);
    if (status != JGE_OK) return status;
    p->opaqueText = lcd;
    return JGE_OK;
}

JgeStatus jui_painter_surface(JuiPainter *p, JgeSurface *surface, JgeColor clear) {
    const auto status = jui::paint::ownerStatus(p);
    if (status != JGE_OK) return status;
    uint32_t width = 0, height = 0;
    auto result = jge_surface_size(surface, &width, &height);
    if (result != JGE_OK) return result;
    if (!p->width || width != p->width || height != p->height) return JGE_INVALID_ARGUMENT;
    // Wait-free capacity check precedes uploads and proves device ownership.
    result = jge_surface_ready(surface, p->device);
    if (result != JGE_OK) return result;
    JgeRenderPass pass{};
    result = prepare(*p, clear, pass);
    return result == JGE_OK ? jge_surface_render(surface, &pass) : result;
}

JgeStatus jui_painter_target(JuiPainter *p, JgeTexture *target, JgeColor clear, JgeLoadOp load) {
    const auto status = jui::paint::ownerStatus(p);
    if (status != JGE_OK) return status;
    JgeTextureDesc desc{sizeof desc, JGE_ABI_VERSION};
    auto result = jge_texture_info(target, &desc);
    if (result != JGE_OK) return result;
    if (!p->width || desc.width != p->width || desc.height != p->height) return JGE_INVALID_ARGUMENT;
    JgeRenderPass pass{};
    result = prepare(*p, clear, pass);
    return result == JGE_OK ? jge_target_render(target, &pass, load) : result;
}

JgeShaderCode jui::paint::vertexStage() noexcept { return {jui_painter_vs, sizeof jui_painter_vs, JGE_SHADER_DXBC}; }
const JgeVertexAttribute *jui::paint::vertexAttributes(uint32_t &count) noexcept {
    count = uint32_t(std::size(attributes));
    return attributes;
}
