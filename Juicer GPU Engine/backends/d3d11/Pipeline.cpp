#include "Resources.h"
#include <new>
#include <utility>

namespace jge::d3d11 {
namespace {
DXGI_FORMAT inputFormat(JgeVertexFormat format) noexcept {
    switch (format) {
    case JGE_VERTEX_FLOAT2: return DXGI_FORMAT_R32G32_FLOAT;
    case JGE_VERTEX_FLOAT4: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case JGE_VERTEX_UNORM8X4: return DXGI_FORMAT_R8G8B8A8_UNORM;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

HRESULT ensureRasterizer(Device &device) noexcept {
    if (device.rasterizer)
        return S_OK;
    D3D11_RASTERIZER_DESC desc{};
    desc.FillMode = D3D11_FILL_SOLID;
    desc.CullMode = D3D11_CULL_NONE;
    desc.DepthClipEnable = TRUE;
    desc.ScissorEnable = TRUE;
    return device.native->CreateRasterizerState(&desc, &device.rasterizer);
}
}

JgeStatus createPipeline(JgeDevice &base, const JgePipelineDesc &desc, JgePipeline **out) noexcept {
    if (desc.vertex.format != JGE_SHADER_DXBC || desc.fragment.format != JGE_SHADER_DXBC)
        return JGE_UNSUPPORTED;
    auto &device = static_cast<Device &>(base);
    D3D11_INPUT_ELEMENT_DESC inputs[vertexAttributeLimit]{};
    for (uint32_t i = 0; i < desc.attribute_count; ++i)
        inputs[i] = {"ATTR", i, inputFormat(desc.attributes[i].format), 0, desc.attributes[i].offset,
                     D3D11_INPUT_PER_VERTEX_DATA, 0};

    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> fragment;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> blend;
    auto *native = device.native.Get();
    auto result = native->CreateVertexShader(desc.vertex.data, desc.vertex.bytes, nullptr, &vertex);
    if (SUCCEEDED(result))
        result = native->CreatePixelShader(desc.fragment.data, desc.fragment.bytes, nullptr, &fragment);
    if (SUCCEEDED(result))
        result = native->CreateInputLayout(inputs, desc.attribute_count, desc.vertex.data, desc.vertex.bytes, &layout);

    D3D11_SAMPLER_DESC sample{};
    sample.Filter = desc.filter == JGE_FILTER_NEAREST ? D3D11_FILTER_MIN_MAG_MIP_POINT :
                                                      D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sample.AddressU = sample.AddressV = sample.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (desc.filter == JGE_FILTER_LINEAR_REPEAT_X) sample.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    if (desc.filter == JGE_FILTER_LINEAR_MIRROR_X) sample.AddressU = D3D11_TEXTURE_ADDRESS_MIRROR;
    sample.MaxAnisotropy = 1;
    sample.ComparisonFunc = D3D11_COMPARISON_NEVER;
    if (SUCCEEDED(result))
        result = native->CreateSamplerState(&sample, &sampler);

    if (SUCCEEDED(result) && desc.blend != JGE_BLEND_REPLACE) {
        D3D11_BLEND_DESC state{};
        auto &target = state.RenderTarget[0];
        target.BlendEnable = TRUE;
        target.SrcBlend = target.SrcBlendAlpha = D3D11_BLEND_ONE;
        target.DestBlend = target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (desc.blend == JGE_BLEND_LCD || desc.blend == JGE_BLEND_INVERT) {
            target.SrcBlendAlpha = D3D11_BLEND_ZERO;
            target.DestBlendAlpha = D3D11_BLEND_ONE;
            target.DestBlend = D3D11_BLEND_INV_SRC1_COLOR;
            if (desc.blend == JGE_BLEND_INVERT) {
                target.SrcBlend = D3D11_BLEND_INV_DEST_COLOR;
                target.DestBlend = D3D11_BLEND_ZERO;
            }
        }
        result = native->CreateBlendState(&state, &blend);
    }
    if (FAILED(result))
        return result == E_INVALIDARG ? JGE_INVALID_ARGUMENT : fromResult(result, native);
    // Realize all draw state during pipeline creation, before accepting a frame.
    result = ensureRasterizer(device);
    if (FAILED(result))
        return fromResult(result, native);
    *out = new (std::nothrow) Pipeline{{&device, desc.stride}, std::move(layout), std::move(vertex),
                                     std::move(fragment), std::move(sampler), std::move(blend)};
    return *out ? JGE_OK : JGE_OUT_OF_MEMORY;
}

void destroyPipeline(JgePipeline *pipeline) noexcept {
    delete static_cast<Pipeline *>(pipeline);
}
}
