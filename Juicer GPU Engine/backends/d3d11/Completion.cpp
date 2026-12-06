#include "Device.h"
#include "src/core/Resources.h"
#include <new>
#include <utility>

namespace jge::d3d11 {
namespace {
struct Completion final : JgeCompletion {
    ComPtr<ID3D11Query> event;
    bool signaled = false;
    bool pending = false;
};
}

JgeStatus createCompletion(JgeDevice &base, JgeCompletion **out) noexcept {
    auto &device = static_cast<Device &>(base);
    const D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT, 0};
    ComPtr<ID3D11Query> event;
    const auto result = device.native->CreateQuery(&desc, &event);
    if (FAILED(result))
        return fromResult(result, device.native.Get());
    *out = new (std::nothrow) Completion{{&device}, std::move(event)};
    return *out ? JGE_OK : JGE_OUT_OF_MEMORY;
}

JgeStatus signal(JgeCompletion &base) noexcept {
    auto &completion = static_cast<Completion &>(base);
    auto &device = *static_cast<Device *>(base.device);
    const auto available = status(device);
    if (available != JGE_OK)
        return available;
    if (completion.pending)
        return JGE_NOT_READY;
    device.context->End(completion.event.Get());
    completion.signaled = true;
    completion.pending = true;
    return JGE_OK;
}

JgeStatus poll(JgeCompletion &base) noexcept {
    auto &completion = static_cast<Completion &>(base);
    auto &device = *static_cast<Device *>(base.device);
    const auto available = status(device);
    if (available != JGE_OK)
        return available;
    if (!completion.signaled)
        return JGE_NOT_READY;
    if (!completion.pending)
        return JGE_OK;
    // Status-only polling keeps the immediate context from flushing on each check.
    const auto result = device.context->GetData(completion.event.Get(), nullptr, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if (result == S_FALSE)
        return JGE_NOT_READY;
    if (result == S_OK)
        completion.pending = false;
    return fromResult(result, device.native.Get());
}

void destroyCompletion(JgeCompletion *completion) noexcept {
    delete static_cast<Completion *>(completion);
}

JgeStatus submit(JgeDevice &base) noexcept {
    auto &device = static_cast<Device &>(base);
    const auto available = status(device);
    if (available == JGE_OK)
        device.context->Flush();
    return available;
}
}
