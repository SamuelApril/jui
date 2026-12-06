#include "Resources.h"
#include <cstring>
#include <new>
#include <utility>

namespace jge::d3d11 {
JgeStatus createVertexBuffer(JgeDevice &base, uint32_t bytes, JgeVertexBuffer **out) noexcept {
    auto &device = static_cast<Device &>(base);
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = bytes;
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ComPtr<ID3D11Buffer> native;
    const auto result = device.native->CreateBuffer(&desc, nullptr, &native);
    if (FAILED(result))
        return fromResult(result, device.native.Get());
    *out = new (std::nothrow) VertexBuffer{{&device, bytes}, std::move(native)};
    return *out ? JGE_OK : JGE_OUT_OF_MEMORY;
}

JgeStatus writeVertexBuffer(JgeVertexBuffer &base, const void *data, uint32_t bytes) noexcept {
    auto &buffer = static_cast<VertexBuffer &>(base);
    auto &device = *static_cast<Device *>(base.device);
    const auto available = status(device);
    if (available != JGE_OK)
        return available;
    // A write replaces the initialized range. Discard lets the driver rename
    // the buffer while an older frame is still reading its vertices.
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const auto result = device.context->Map(buffer.native.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(result)) return fromResult(result, device.native.Get());
    std::memcpy(mapped.pData, data, bytes);
    device.context->Unmap(buffer.native.Get(), 0);
    return JGE_OK;
}

void destroyVertexBuffer(JgeVertexBuffer *buffer) noexcept {
    delete static_cast<VertexBuffer *>(buffer);
}

JgeStatus createTexture(JgeDevice &base, const JgeTextureDesc &desc, uint32_t texel,
                        bool renderable, JgeTexture **out) noexcept {
    auto &device = static_cast<Device &>(base);
    D3D11_TEXTURE2D_DESC info{};
    info.Width = desc.width;
    info.Height = desc.height;
    info.MipLevels = 1;
    info.ArraySize = 1;
    switch (desc.format) {
    case JGE_TEXTURE_R8_UNORM: info.Format = DXGI_FORMAT_R8_UNORM; break;
    case JGE_TEXTURE_BGRA8_UNORM: info.Format = DXGI_FORMAT_B8G8R8A8_UNORM; break;
    case JGE_TEXTURE_RGBA8_UNORM: info.Format = DXGI_FORMAT_R8G8B8A8_UNORM; break;
    case JGE_TEXTURE_RGBA32_FLOAT: info.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; break;
    default: return JGE_UNSUPPORTED;
    }
    info.SampleDesc.Count = 1;
    info.Usage = D3D11_USAGE_DEFAULT;
    info.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (renderable) {
        UINT support = 0;
        const auto checked = device.native->CheckFormatSupport(info.Format, &support);
        if (FAILED(checked))
            return fromResult(checked, device.native.Get());
        constexpr UINT required = D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_BLENDABLE |
                                  D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
        if ((support & required) != required)
            return JGE_UNSUPPORTED;
        info.BindFlags |= D3D11_BIND_RENDER_TARGET;
    }
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11Texture2D> native;
    auto result = device.native->CreateTexture2D(&info, nullptr, &native);
    if (SUCCEEDED(result))
        result = device.native->CreateShaderResourceView(native.Get(), nullptr, &view);
    if (SUCCEEDED(result) && renderable)
        result = device.native->CreateRenderTargetView(native.Get(), nullptr, &target);
    if (FAILED(result))
        return fromResult(result, device.native.Get());
    *out = new (std::nothrow) Texture{{&device, desc.width, desc.height, texel, renderable, desc.format},
                                   std::move(view), std::move(native), std::move(target)};
    return *out ? JGE_OK : JGE_OUT_OF_MEMORY;
}

JgeStatus writeTexture(JgeTexture &base, JgeRect region, const void *data, uint32_t pitch) noexcept {
    auto &texture = static_cast<Texture &>(base);
    auto &device = *static_cast<Device *>(base.device);
    const auto available = status(device);
    if (available != JGE_OK)
        return available;
    // DEFAULT textures accept subrect updates without a CPU-side atlas mirror.
    const D3D11_BOX box{region.x, region.y, 0, region.x + region.width, region.y + region.height, 1};
    device.context->UpdateSubresource(texture.native.Get(), 0, &box, data, pitch, 0);
    return JGE_OK;
}

void destroyTexture(JgeTexture *texture) noexcept {
    delete static_cast<Texture *>(texture);
}

JgeStatus readTexture(const JgeTexture &base, JgeRect region, void *output, uint32_t pitch) noexcept {
    const auto &texture = static_cast<const Texture &>(base);
    auto &device = *static_cast<Device *>(base.device);
    if (const auto available = status(device); available != JGE_OK) return available;
    D3D11_TEXTURE2D_DESC desc{};
    texture.native->GetDesc(&desc);
    desc.Width = region.width;
    desc.Height = region.height;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> capture;
    const auto opened = device.native->CreateTexture2D(&desc, nullptr, &capture);
    if (FAILED(opened)) return fromResult(opened, device.native.Get());
    const D3D11_BOX box{region.x, region.y, 0, region.x + region.width, region.y + region.height, 1};
    device.context->CopySubresourceRegion(capture.Get(), 0, 0, 0, 0, texture.native.Get(), 0, &box);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const auto result = device.context->Map(capture.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(result)) return fromResult(result, device.native.Get());
    auto *dst = static_cast<unsigned char *>(output);
    auto *src = static_cast<const unsigned char *>(mapped.pData);
    for (uint32_t y = 0; y < region.height; ++y)
        std::memcpy(dst + size_t(y) * pitch, src + size_t(y) * mapped.RowPitch,
                    size_t(region.width) * base.bytesPerTexel);
    device.context->Unmap(capture.Get(), 0);
    return JGE_OK;
}
}
