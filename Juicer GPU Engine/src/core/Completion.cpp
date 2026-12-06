#include "Resources.h"

JgeStatus jge_completion_create(JgeDevice *device, JgeCompletion **out) {
    if (!out)
        return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    return jge::createChild(device, [&] { return device->ops.createCompletion(*device, out); });
}

JgeStatus jge_completion_signal(JgeCompletion *completion) {
    const auto status = jge::childOwner(completion);
    return status == JGE_OK ? completion->device->ops.signal(*completion) : status;
}

JgeStatus jge_completion_status(JgeCompletion *completion) {
    const auto status = jge::childOwner(completion);
    return status == JGE_OK ? completion->device->ops.poll(*completion) : status;
}

JgeStatus jge_completion_destroy(JgeCompletion *completion) {
    return jge::destroyChild(completion, &jge::Backend::destroyCompletion);
}

JgeStatus jge_device_submit(JgeDevice *device) {
    const auto status = jge::ownerStatus(device);
    return status == JGE_OK ? device->ops.submit(*device) : status;
}
