#include "Resources.h"
#include "Surface.h"
#include <cstring>

namespace jge::d3d11 {
namespace {
JgeStatus prepareParameters(Device &device, const JgeRenderPass &pass) noexcept {
    const auto bytes = passParameterBytes(pass);
    if (!bytes) return JGE_OK;
    if (bytes > device.parameterCapacity) {
        uint32_t capacity = 256;
        while (capacity < bytes) capacity *= 2;
        D3D11_BUFFER_DESC desc{capacity, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER,
                              D3D11_CPU_ACCESS_WRITE, 0, 0};
        ComPtr<ID3D11Buffer> candidate;
        const auto allocated = device.native->CreateBuffer(&desc, nullptr, &candidate);
        if (FAILED(allocated)) return fromResult(allocated, device.native.Get());
        device.parameters.Swap(candidate);
        device.parameterCapacity = capacity;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const auto result = device.context->Map(device.parameters.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(result)) return fromResult(result, device.native.Get());
    std::memcpy(mapped.pData, pass.parameters, bytes);
    // Make the tail deterministic even if a shader declares a larger block.
    std::memset(static_cast<char *>(mapped.pData) + bytes, 0, device.parameterCapacity - bytes);
    device.context->Unmap(device.parameters.Get(), 0);
    return JGE_OK;
}

// Shader regions carry their own data. Allocate the b1 buffer once, at the
// per-draw limit, before any pixels change so a failure leaves the pass undone.
JgeStatus prepareDrawParameters(Device &device, const JgeRenderPass &pass) noexcept {
    if (device.drawParameters) return JGE_OK;
    bool needed = false;
    for (uint32_t i = 0; i < pass.draw_count && !needed; ++i) needed = pass.draws[i].parameter_bytes != 0;
    if (!needed) return JGE_OK;
    D3D11_BUFFER_DESC desc{passParameterLimit, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER,
                          D3D11_CPU_ACCESS_WRITE, 0, 0};
    const auto created = device.native->CreateBuffer(&desc, nullptr, &device.drawParameters);
    return FAILED(created) ? fromResult(created, device.native.Get()) : JGE_OK;
}

// Writes one draw's data (zero-filled tail) and binds it at b1.
JgeStatus bindDrawParameters(Device &device, const JgeDraw &draw) noexcept {
    auto &context = *device.context.Get();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const auto result = context.Map(device.drawParameters.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(result)) return fromResult(result, device.native.Get());
    std::memcpy(mapped.pData, draw.parameters, draw.parameter_bytes);
    std::memset(static_cast<char *>(mapped.pData) + draw.parameter_bytes, 0, passParameterLimit - draw.parameter_bytes);
    context.Unmap(device.drawParameters.Get(), 0);
    auto *buffer = device.drawParameters.Get();
    context.VSSetConstantBuffers(1, 1, &buffer);
    context.PSSetConstantBuffers(1, 1, &buffer);
    return JGE_OK;
}

void bindPipeline(ID3D11DeviceContext &context, const Pipeline &pipeline) noexcept {
    context.IASetInputLayout(pipeline.layout.Get());
    context.VSSetShader(pipeline.vertex.Get(), nullptr, 0);
    context.PSSetShader(pipeline.fragment.Get(), nullptr, 0);
    auto *sampler = pipeline.sampler.Get();
    context.PSSetSamplers(0, 1, &sampler);
    context.OMSetBlendState(pipeline.blend.Get(), nullptr, UINT_MAX);
}

bool equal(JgeRect a, JgeRect b) noexcept {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}
// Windows and layers use exactly the same ordered draw/state path.
JgeStatus drawPass(Device &device, ID3D11RenderTargetView *target, uint32_t width, uint32_t height,
              const JgeRenderPass &pass) noexcept {
    if (!pass.draw_count)
        return JGE_OK;
    auto &context = *device.context.Get();
    context.OMSetRenderTargets(1, &target, nullptr);
    context.OMSetDepthStencilState(nullptr, 0);
    context.RSSetState(device.rasterizer.Get());
    const D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
    context.RSSetViewports(1, &viewport);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.GSSetShader(nullptr, nullptr, 0);
    context.HSSetShader(nullptr, nullptr, 0);
    context.DSSetShader(nullptr, nullptr, 0);
    context.SOSetTargets(0, nullptr, nullptr);
    context.SetPredication(nullptr, FALSE);
    auto *parameters = passParameterBytes(pass) ? device.parameters.Get() : nullptr;
    context.VSSetConstantBuffers(0, 1, &parameters);
    context.PSSetConstantBuffers(0, 1, &parameters);

    auto *buffer = static_cast<const VertexBuffer *>(pass.vertices)->native.Get();
    const UINT offset = 0;
    const Pipeline *activePipeline = nullptr;
    ID3D11ShaderResourceView *activeView = nullptr;
    JgeRect activeClip{};
    bool drawParametersBound = false;
    JgeStatus result = JGE_OK;
    for (uint32_t i = 0; i < pass.draw_count; ++i) {
        const auto &draw = pass.draws[i];
        auto *pipeline = static_cast<const Pipeline *>(draw.pipeline);
        if (pipeline != activePipeline) {
            if (!activePipeline || pipeline->stride != activePipeline->stride)
                context.IASetVertexBuffers(0, 1, &buffer, &pipeline->stride, &offset);
            bindPipeline(context, *pipeline);
            activePipeline = pipeline;
        }
        auto *view = draw.texture ? static_cast<const Texture *>(draw.texture)->view.Get() : nullptr;
        if (i == 0 || view != activeView) {
            context.PSSetShaderResources(0, 1, &view);
            activeView = view;
        }
        if (!equal(draw.clip, activeClip)) {
            const auto &clip = draw.clip;
            const D3D11_RECT rect{LONG(clip.x), LONG(clip.y), LONG(clip.x + clip.width), LONG(clip.y + clip.height)};
            context.RSSetScissorRects(1, &rect);
            activeClip = clip;
        }
        if (draw.parameter_bytes) {
            result = bindDrawParameters(device, draw);
            if (result != JGE_OK) break;
            drawParametersBound = true;
        } else if (drawParametersBound) {
            // b1 belongs only to the draw that supplied parameters.
            ID3D11Buffer *empty = nullptr;
            context.VSSetConstantBuffers(1, 1, &empty);
            context.PSSetConstantBuffers(1, 1, &empty);
            drawParametersBound = false;
        }
        context.Draw(draw.vertex_count, draw.first_vertex);
    }

    // DXGI resize needs the RTV unbound. Drop texture and stream bindings as
    // well so closed views do not keep buffers alive in the device context.
    context.OMSetRenderTargets(0, nullptr, nullptr);
    activeView = nullptr;
    context.PSSetShaderResources(0, 1, &activeView);
    buffer = nullptr;
    context.IASetVertexBuffers(0, 1, &buffer, &offset, &offset);
    context.IASetInputLayout(nullptr);
    context.VSSetShader(nullptr, nullptr, 0);
    context.PSSetShader(nullptr, nullptr, 0);
    parameters = nullptr;
    context.VSSetConstantBuffers(0, 1, &parameters);
    context.PSSetConstantBuffers(0, 1, &parameters);
    context.VSSetConstantBuffers(1, 1, &parameters);
    context.PSSetConstantBuffers(1, 1, &parameters);
    ID3D11SamplerState *sampler = nullptr;
    context.PSSetSamplers(0, 1, &sampler);
    context.OMSetBlendState(nullptr, nullptr, UINT_MAX);
    return result;
}
}

JgeStatus render(JgeSurface &base, const JgeRenderPass &pass) noexcept {
    auto &surface = static_cast<Surface &>(base);
    auto &device = *static_cast<Device *>(base.device);
    if (const auto available = ready(base); available != JGE_OK) return available;
    if (const auto prepared = prepareParameters(device, pass); prepared != JGE_OK) return prepared;
    if (const auto prepared = prepareDrawParameters(device, pass); prepared != JGE_OK) return prepared;
    const auto available = clear(base, pass.clear);
    if (available != JGE_OK)
        return available;
    const auto drawn = drawPass(device, surface.target.Get(), base.width, base.height, pass);
    // Clear marks the frame prepared before drawing. A failed draw may have
    // changed only part of the target; never present that incomplete frame.
    // Keep the permit so a subsequent render can replace it without waiting
    // for a presentation that never happened.
    if (drawn != JGE_OK) surface.prepared = false;
    return drawn;
}

JgeStatus renderTarget(JgeTexture &base, const JgeRenderPass &pass, JgeLoadOp load) noexcept {
    auto &texture = static_cast<Texture &>(base);
    auto &device = *static_cast<Device *>(base.device);
    const auto available = status(device);
    if (available != JGE_OK)
        return available;
    if (pass.draw_count) {
        if (const auto prepared = prepareParameters(device, pass); prepared != JGE_OK) return prepared;
        if (const auto prepared = prepareDrawParameters(device, pass); prepared != JGE_OK) return prepared;
    }
    // Offscreen work has no frame-capacity permit. Immediate-context ordering
    // makes the stored image available to the next dependent draw without a wait.
    if (load == JGE_LOAD_CLEAR) {
        const float color[]{pass.clear.r, pass.clear.g, pass.clear.b, pass.clear.a};
        device.context->ClearRenderTargetView(texture.target.Get(), color);
    }
    const auto drawn = drawPass(device, texture.target.Get(), base.width, base.height, pass);
    return drawn == JGE_OK ? status(device) : drawn;
}
}
