#include "Device.h"
#include <d3d10.h>
#include <new>
#include <utility>

namespace jge::d3d11 {
namespace {
void destroy(JgeDevice *device) noexcept {
    delete static_cast<Device *>(device);
}

constexpr Backend operations{
    destroy, status, destroySurface, resize, clear, present,
    createVertexBuffer, writeVertexBuffer, destroyVertexBuffer,
    createTexture, writeTexture, destroyTexture,
    createPipeline, destroyPipeline, ready, render,
    createCompletion, signal, poll, destroyCompletion, submit, renderTarget, readTexture};

JgeStatus create(D3D_DRIVER_TYPE driver, JgeDevice **out) noexcept {
    constexpr D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                          D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    ComPtr<ID3D11Device> native;
    ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level{};
    auto result = D3D11CreateDevice(nullptr, driver, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                    levels, UINT(sizeof levels / sizeof levels[0]), D3D11_SDK_VERSION,
                                    &native, &level, &context);
    if (FAILED(result))
        return fromResult(result);

    // The device's own factory also owns the swap chains and their adapter.
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIAdapter1> adapterInfo;
    ComPtr<IDXGIFactory2> factory;
    DXGI_ADAPTER_DESC1 description{};
    if (FAILED(result = native.As(&dxgi)) || FAILED(result = dxgi->GetAdapter(&adapter)) ||
        FAILED(result = adapter.As(&adapterInfo)) || FAILED(result = adapterInfo->GetDesc1(&description)) ||
        FAILED(result = adapter->GetParent(IID_PPV_ARGS(&factory))))
        return fromResult(result, native.Get());

    const bool software = driver == D3D_DRIVER_TYPE_WARP ||
                          (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
    if (driver == D3D_DRIVER_TYPE_HARDWARE && software)
        return JGE_UNSUPPORTED;
    JgeDeviceInfo info{};
    info.size = sizeof info;
    info.abi_version = JGE_ABI_VERSION;
    info.backend = JGE_BACKEND_D3D11;
    info.adapter = software ? JGE_ADAPTER_SOFTWARE : JGE_ADAPTER_HARDWARE;
    info.vendor_id = description.VendorId;
    info.device_id = description.DeviceId;
    info.texture_2d_limit = level >= D3D_FEATURE_LEVEL_11_0 ?
        D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION : D3D10_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    info.dedicated_video_bytes = description.DedicatedVideoMemory;
    // DXGI's fixed-size UTF-16 description fits in the public UTF-8 field.
    description.Description[(sizeof description.Description / sizeof(wchar_t)) - 1] = L'\0';
    WideCharToMultiByte(CP_UTF8, 0, description.Description, -1, info.name,
                        int(sizeof info.name), nullptr, nullptr);
    *out = new (std::nothrow) Device{{operations, info}, std::move(native), std::move(context), std::move(factory), {}};
    return *out ? JGE_OK : JGE_OUT_OF_MEMORY;
}
}

JgeStatus fromResult(HRESULT result, ID3D11Device *device) noexcept {
    switch (result) {
    case S_OK: return JGE_OK;
    case DXGI_STATUS_OCCLUDED: return JGE_OCCLUDED;
    case DXGI_ERROR_WAS_STILL_DRAWING:
    case DXGI_STATUS_MODE_CHANGE_IN_PROGRESS: return JGE_NOT_READY;
    case DXGI_ERROR_DEVICE_REMOVED:
    case DXGI_ERROR_DEVICE_RESET:
    case DXGI_ERROR_DEVICE_HUNG:
    case DXGI_ERROR_DRIVER_INTERNAL_ERROR: return JGE_DEVICE_LOST;
    case E_OUTOFMEMORY: return JGE_OUT_OF_MEMORY;
    case DXGI_ERROR_UNSUPPORTED: return JGE_UNSUPPORTED;
    default:
        if (SUCCEEDED(result))
            return JGE_OK;
        // Some operations report a generic failure once the device is lost.
        if (device && FAILED(device->GetDeviceRemovedReason()))
            return JGE_DEVICE_LOST;
        return JGE_PLATFORM_ERROR;
    }
}

JgeStatus status(const JgeDevice &device) noexcept {
    return SUCCEEDED(static_cast<const Device &>(device).native->GetDeviceRemovedReason()) ?
        JGE_OK : JGE_DEVICE_LOST;
}

JgeStatus createDevice(JgeAdapterMode adapter, JgeDevice **out) noexcept {
    if (adapter == JGE_ADAPTER_SOFTWARE)
        return create(D3D_DRIVER_TYPE_WARP, out);
    const auto result = create(D3D_DRIVER_TYPE_HARDWARE, out);
    // OOM is an allocation failure; a WARP device would also allocate memory.
    if (adapter == JGE_ADAPTER_AUTO && result != JGE_OK && result != JGE_OUT_OF_MEMORY)
        return create(D3D_DRIVER_TYPE_WARP, out);
    return result;
}
}

JgeStatus jge_d3d11_interop(const JgeDevice *device, JgeD3D11Interop *out) {
    if (!jge::valid(out))
        return JGE_INVALID_ARGUMENT;
    out->device = nullptr;
    out->context = nullptr;
    out->factory = nullptr;
    const auto status = jge::ownerStatus(device);
    if (status != JGE_OK)
        return status;
    if (device->info.backend != JGE_BACKEND_D3D11)
        return JGE_UNSUPPORTED;
    if (jge::d3d11::status(*device) != JGE_OK)
        return JGE_DEVICE_LOST;
    const auto &native = static_cast<const jge::d3d11::Device &>(*device);
    out->device = native.native.Get();
    out->context = native.context.Get();
    out->factory = native.factory.Get();
    return JGE_OK;
}
