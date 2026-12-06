#include "Backend.h"

namespace {
JgeStatus ownerStatus(const JgeSurface *surface) noexcept {
    return jge::ownerStatus(surface ? surface->device : nullptr);
}
}

JgeStatus jge_surface_resize(JgeSurface *surface, uint32_t width, uint32_t height) {
    const auto status = ownerStatus(surface);
    if (status != JGE_OK)
        return status;
    const auto &device = *surface->device;
    if (!jge::fitsSurface(device, width, height))
        return JGE_LIMIT;
    return device.ops.resize(*surface, width, height);
}

JgeStatus jge_surface_clear(JgeSurface *surface, JgeColor color) {
    if (!jge::normalized(color))
        return JGE_INVALID_ARGUMENT;
    const auto status = ownerStatus(surface);
    return status == JGE_OK ? surface->device->ops.clear(*surface, color) : status;
}

JgeStatus jge_surface_present(JgeSurface *surface) {
    const auto status = ownerStatus(surface);
    return status == JGE_OK ? surface->device->ops.present(*surface) : status;
}

JgeStatus jge_surface_destroy(JgeSurface *surface) {
    if (!surface)
        return JGE_OK;
    const auto status = ownerStatus(surface);
    if (status != JGE_OK)
        return status;
    auto *device = surface->device;
    device->ops.destroySurface(surface);
    return jge_device_release(device);
}
