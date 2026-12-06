#pragma once

#include "Backend.h"

struct JgeVertexBuffer {
    JgeDevice *const device;
    const uint32_t capacity;
    uint32_t initialized = 0;
};

struct JgeTexture {
    JgeDevice *const device;
    const uint32_t width, height, bytesPerTexel;
    const bool renderable;
    const JgeTextureFormat format;

    uint64_t bytes() const noexcept { return uint64_t(width) * height * bytesPerTexel; }
};

struct JgePipeline {
    JgeDevice *const device;
    const uint32_t stride;
};

struct JgeCompletion {
    JgeDevice *const device;
};

namespace jge {
inline constexpr uint32_t passParameterLimit = 4096;
inline bool validPass(const JgeRenderPass *pass) noexcept {
    if (!pass || pass->size < offsetof(JgeRenderPass, parameters) || pass->abi_version != JGE_ABI_VERSION)
        return false;
    if (pass->size < sizeof(*pass))
        return true; // The original ABI ends after the clear color.
    const auto bytes = pass->parameter_bytes;
    return (!bytes || pass->parameters) && bytes <= passParameterLimit && bytes % 16 == 0;
}
inline uint32_t passParameterBytes(const JgeRenderPass &pass) noexcept {
    return pass.size >= sizeof(pass) ? pass.parameter_bytes : 0;
}
// Shared validation runs before either a window or offscreen pass mutates pixels.
JgeStatus validateDraws(const JgeDevice *, uint32_t, uint32_t,
                       const JgeRenderPass &, const JgeTexture *target = nullptr) noexcept;
inline constexpr uint32_t vertexAttributeLimit = 16;
inline constexpr uint32_t vertexStrideLimit = 2048;

template<class T>
JgeStatus childOwner(const T *child) noexcept {
    return ownerStatus(child ? child->device : nullptr);
}

// A failed native allocation leaves both the parent reference and budget unchanged.
template<class Allocate>
JgeStatus createChild(JgeDevice *device, Allocate allocate) noexcept {
    const auto retained = jge_device_retain(device);
    if (retained != JGE_OK)
        return retained;
    const auto result = allocate();
    if (result != JGE_OK)
        jge_device_release(device);
    return result;
}

template<class T, class Accounting = void (*)(T &)>
JgeStatus destroyChild(T *child, void (*Backend::*destroy)(T *) noexcept,
                       Accounting account = [](T &) {}) noexcept {
    if (!child)
        return JGE_OK;
    const auto status = childOwner(child);
    if (status != JGE_OK)
        return status;
    auto *device = child->device;
    account(*child);
    (device->ops.*destroy)(child);
    return jge_device_release(device);
}
}
