#include "Backend.h"
#include <limits>

JgeStatus jge_device_create(const JgeDeviceDesc *desc, JgeDevice **out) {
    if (!out)
        return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!jge::valid(desc) || desc->adapter > JGE_ADAPTER_SOFTWARE)
        return JGE_INVALID_ARGUMENT;
#ifdef JGE_HAS_D3D11
    if (desc->backend == JGE_BACKEND_AUTO || desc->backend == JGE_BACKEND_D3D11)
        return jge::d3d11::createDevice(desc->adapter, out);
#endif
    return JGE_UNSUPPORTED;
}

JgeStatus jge_device_retain(JgeDevice *device) {
    const auto status = jge::ownerStatus(device);
    if (status != JGE_OK)
        return status;
    if (device->references == std::numeric_limits<uint32_t>::max())
        return JGE_LIMIT;
    ++device->references;
    return JGE_OK;
}

JgeStatus jge_device_release(JgeDevice *device) {
    if (!device)
        return JGE_OK;
    const auto status = jge::ownerStatus(device);
    if (status != JGE_OK)
        return status;
    if (--device->references == 0)
        device->ops.destroyDevice(device);
    return JGE_OK;
}

JgeStatus jge_device_info(const JgeDevice *device, JgeDeviceInfo *out) {
    if (!jge::valid(out))
        return JGE_INVALID_ARGUMENT;
    const auto status = jge::ownerStatus(device);
    if (status == JGE_OK)
        *out = device->info;
    return status;
}

JgeStatus jge_device_status(const JgeDevice *device) {
    const auto status = jge::ownerStatus(device);
    return status == JGE_OK ? device->ops.deviceStatus(*device) : status;
}
