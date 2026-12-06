#pragma once

#include "Device.h"
#include "src/core/Resources.h"

namespace jge::d3d11 {
struct VertexBuffer final : JgeVertexBuffer {
    ComPtr<ID3D11Buffer> native;
};

struct Texture final : JgeTexture {
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11Texture2D> native;
    ComPtr<ID3D11RenderTargetView> target; // Empty for sampled-only textures.
};

struct Pipeline final : JgePipeline {
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> fragment;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> blend;
};
}
