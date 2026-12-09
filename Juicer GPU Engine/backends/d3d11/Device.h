#pragma once

#include "Backend.h"
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

namespace jge::d3d11 {
using Microsoft::WRL::ComPtr;

struct Device final : JgeDevice {
    ComPtr<ID3D11Device> native;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<ID3D11RasterizerState> rasterizer;
    ComPtr<ID3D11Buffer> parameters;
    uint32_t parameterCapacity = 0;
    // Per-draw data at b1 (shader regions); created on first use at the
    // 4096-byte draw limit and rewritten with discard before each such draw.
    ComPtr<ID3D11Buffer> drawParameters;
    // Creates this device's composition surfaces (one shared tree, see
    // Composition.h); made on the first window present.
    ComPtr<IDCompositionSurfaceFactory> surfaceFactory;
};

JgeStatus fromResult(HRESULT result, ID3D11Device *device = nullptr) noexcept;
JgeStatus status(const JgeDevice &device) noexcept;
void destroySurface(JgeSurface *surface) noexcept;
JgeStatus resize(JgeSurface &surface, uint32_t width, uint32_t height) noexcept;
JgeStatus clear(JgeSurface &surface, JgeColor color) noexcept;
JgeStatus present(JgeSurface &surface) noexcept;
JgeStatus createVertexBuffer(JgeDevice &, uint32_t, JgeVertexBuffer **) noexcept;
JgeStatus writeVertexBuffer(JgeVertexBuffer &, const void *, uint32_t) noexcept;
void destroyVertexBuffer(JgeVertexBuffer *) noexcept;
JgeStatus createTexture(JgeDevice &, const JgeTextureDesc &, uint32_t, bool, JgeTexture **) noexcept;
JgeStatus writeTexture(JgeTexture &, JgeRect, const void *, uint32_t) noexcept;
JgeStatus readTexture(const JgeTexture &, JgeRect, void *, uint32_t) noexcept;
void destroyTexture(JgeTexture *) noexcept;
JgeStatus createPipeline(JgeDevice &, const JgePipelineDesc &, JgePipeline **) noexcept;
void destroyPipeline(JgePipeline *) noexcept;
JgeStatus ready(JgeSurface &) noexcept;
JgeStatus render(JgeSurface &, const JgeRenderPass &) noexcept;
JgeStatus createCompletion(JgeDevice &, JgeCompletion **) noexcept;
JgeStatus signal(JgeCompletion &) noexcept;
JgeStatus poll(JgeCompletion &) noexcept;
void destroyCompletion(JgeCompletion *) noexcept;
JgeStatus submit(JgeDevice &) noexcept;
JgeStatus renderTarget(JgeTexture &, const JgeRenderPass &, JgeLoadOp) noexcept;
}
