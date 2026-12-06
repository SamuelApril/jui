#pragma once

#include <jui.h>
#include <thread>

namespace jge {
// One dispatch table serves all resources created by a backend.
struct Backend {
    void (*destroyDevice)(JgeDevice *) noexcept;
    JgeStatus (*deviceStatus)(const JgeDevice &) noexcept;
    void (*destroySurface)(JgeSurface *) noexcept;
    JgeStatus (*resize)(JgeSurface &, uint32_t, uint32_t) noexcept;
    JgeStatus (*clear)(JgeSurface &, JgeColor) noexcept;
    JgeStatus (*present)(JgeSurface &) noexcept;
    JgeStatus (*createVertexBuffer)(JgeDevice &, uint32_t, JgeVertexBuffer **) noexcept;
    JgeStatus (*writeVertexBuffer)(JgeVertexBuffer &, const void *, uint32_t) noexcept;
    void (*destroyVertexBuffer)(JgeVertexBuffer *) noexcept;
    JgeStatus (*createTexture)(JgeDevice &, const JgeTextureDesc &, uint32_t, bool, JgeTexture **) noexcept;
    JgeStatus (*writeTexture)(JgeTexture &, JgeRect, const void *, uint32_t) noexcept;
    void (*destroyTexture)(JgeTexture *) noexcept;
    JgeStatus (*createPipeline)(JgeDevice &, const JgePipelineDesc &, JgePipeline **) noexcept;
    void (*destroyPipeline)(JgePipeline *) noexcept;
    JgeStatus (*ready)(JgeSurface &) noexcept;
    JgeStatus (*render)(JgeSurface &, const JgeRenderPass &) noexcept;
    JgeStatus (*createCompletion)(JgeDevice &, JgeCompletion **) noexcept;
    JgeStatus (*signal)(JgeCompletion &) noexcept;
    JgeStatus (*poll)(JgeCompletion &) noexcept;
    void (*destroyCompletion)(JgeCompletion *) noexcept;
    JgeStatus (*submit)(JgeDevice &) noexcept;
    JgeStatus (*renderTarget)(JgeTexture &, const JgeRenderPass &, JgeLoadOp) noexcept;
    JgeStatus (*readTexture)(const JgeTexture &, JgeRect, void *, uint32_t) noexcept;
};
}

struct JgeDevice {
    const jge::Backend &ops;
    const JgeDeviceInfo info;
    const std::thread::id owner = std::this_thread::get_id();
    uint32_t references = 1;
    uint64_t resourceLimit = 64ull * 1024 * 1024;
    uint64_t vertexBytes = 0, textureBytes = 0;
};

struct JgeSurface {
    JgeDevice *const device;
    uint32_t width = 0, height = 0;
};

namespace jge {
template<class T>
bool valid(const T *value) noexcept {
    return value && value->size >= sizeof(T) && value->abi_version == JGE_ABI_VERSION;
}

inline JgeStatus ownerStatus(const JgeDevice *device) noexcept {
    if (!device)
        return JGE_INVALID_ARGUMENT;
    return device->owner == std::this_thread::get_id() ? JGE_OK : JGE_WRONG_THREAD;
}

inline bool fitsSurface(const JgeDevice &device, uint32_t width, uint32_t height) noexcept {
    return !width || !height ||
        (width <= device.info.texture_2d_limit && height <= device.info.texture_2d_limit);
}

inline bool inBounds(JgeRect rect, uint32_t width, uint32_t height) noexcept {
    return rect.width && rect.height && rect.x < width && rect.y < height &&
           rect.width <= width - rect.x && rect.height <= height - rect.y;
}

inline bool normalized(JgeColor color) noexcept {
    const auto inRange = [](float channel) { return channel >= 0.f && channel <= 1.f; };
    return inRange(color.r) && inRange(color.g) && inRange(color.b) && inRange(color.a);
}

#ifdef JGE_HAS_D3D11
namespace d3d11 {
JgeStatus createDevice(JgeAdapterMode adapter, JgeDevice **out) noexcept;
}
#endif
}
