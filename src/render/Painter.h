#pragma once

#include <jui.h>
#include <array>
#include <memory>
#include <thread>
#include <vector>

namespace jui::paint {
class GlyphAtlas;
// Packed colors keep glyph/image vertices compact; no per-operation allocation.
struct Vertex {
    float x, y, u, v, localX, localY;
    uint32_t top, bottom;
    float halfWidth, halfHeight, radius, stroke;
    float kind, reserved;
};
}

struct JuiPainter {
    JgeDevice *device = nullptr;
    JgeVertexBuffer *buffer = nullptr;
    JgePipeline *pipeline = nullptr;
    JgePipeline *lcdPipeline = nullptr;
    JgePipeline *blobPipeline = nullptr; // Created on the first jui_painter_blob.
    std::unique_ptr<jui::paint::Vertex[]> vertices;
    std::unique_ptr<JgeDraw[]> draws;
    // Shader-region data for the current recording. Draws keep offsets here
    // (parameterOffsets, one per batch) and get pointers when the pass is
    // prepared, because the bytes vector may move while recording.
    std::vector<unsigned char> regionBytes;
    std::unique_ptr<uint32_t[]> parameterOffsets;
    std::shared_ptr<jui::paint::GlyphAtlas> atlas;
    std::array<float, 8> textParameters{};
    const std::thread::id owner = std::this_thread::get_id();
    uint32_t quadCapacity = 0, batchCapacity = 0, extentLimit = 0;
    uint32_t width = 0, height = 0, quadCount = 0, batchCount = 0;
    uint64_t uploadCount = 0, uploadedBytes = 0;
    bool dirty = false, textBegun = false, hardware = false, opaqueText = false;

    ~JuiPainter() {
        atlas.reset();
        jge_pipeline_destroy(blobPipeline);
        jge_pipeline_destroy(lcdPipeline);
        jge_pipeline_destroy(pipeline);
        jge_vertex_buffer_destroy(buffer);
        if (device) jge_device_release(device);
    }
};

namespace jui::paint {
JgeStatus ensureLcdPipeline(JuiPainter &);
JgeStatus appendQuad(JuiPainter *, const JuiPaintQuad *, bool lcd = false);
// Append one shader-region quad (PainterRegion.cpp); parameters are copied.
JgeStatus appendRegion(JuiPainter *, JgePipeline *, float x, float y, float width, float height,
    JgeRect clip, const void *parameters, uint32_t parameterBytes);
// The painter's vertex stage, shared with shader regions (Painter.cpp).
JgeShaderCode vertexStage() noexcept;
const JgeVertexAttribute *vertexAttributes(uint32_t &count) noexcept;
inline JgeStatus ownerStatus(const JuiPainter *p) noexcept {
    if (!p) return JGE_INVALID_ARGUMENT;
    return p->owner == std::this_thread::get_id() ? JGE_OK : JGE_WRONG_THREAD;
}
}
