#include "Drawing.h"
#include "WindowsChecks.h"
#include <array>
#include <memory>
#include "Drawing_vs.h"
#include "Drawing_ps.h"

namespace {
using jge::d3d11::ComPtr;
using Buffer = std::unique_ptr<JgeVertexBuffer, decltype(&jge_vertex_buffer_destroy)>;
using Texture = std::unique_ptr<JgeTexture, decltype(&jge_texture_destroy)>;
using Pipeline = std::unique_ptr<JgePipeline, decltype(&jge_pipeline_destroy)>;
using Completion = std::unique_ptr<JgeCompletion, decltype(&jge_completion_destroy)>;
using Device = std::unique_ptr<JgeDevice, decltype(&jge_device_release)>;

struct Vertex {
    float x, y, u, v;
    std::array<uint8_t, 4> color;
};

// Both quads cover the target. Clips determine the visible painter order.
constexpr std::array<Vertex, 12> vertices{{
    {-1, -1, .5f, .5f, {200, 0, 0, 255}},
    {-1,  1, .5f, .5f, {200, 0, 0, 255}},
    { 1, -1, .5f, .5f, {200, 0, 0, 255}},
    {-1,  1, .5f, .5f, {200, 0, 0, 255}},
    { 1,  1, .5f, .5f, {200, 0, 0, 255}},
    { 1, -1, .5f, .5f, {200, 0, 0, 255}},
    {-1, -1, .5f, .5f, {0, 0, 220, 255}},
    {-1,  1, .5f, .5f, {0, 0, 220, 255}},
    { 1, -1, .5f, .5f, {0, 0, 220, 255}},
    {-1,  1, .5f, .5f, {0, 0, 220, 255}},
    { 1,  1, .5f, .5f, {0, 0, 220, 255}},
    { 1, -1, .5f, .5f, {0, 0, 220, 255}},
}};
constexpr uint32_t bufferBytes = sizeof vertices;
constexpr uint32_t maskSize = 3;
constexpr uint32_t maskBytes = maskSize * maskSize;

Buffer makeBuffer(JgeDevice *device) {
    const JgeVertexBufferDesc desc{sizeof desc, JGE_ABI_VERSION, bufferBytes};
    JgeVertexBuffer *buffer = nullptr;
    CHECK(jge_vertex_buffer_create(device, &desc, &buffer) == JGE_OK);
    CHECK(jge_vertex_buffer_write(buffer, vertices.data(), bufferBytes + 1) == JGE_INVALID_ARGUMENT);
    CHECK(jge_vertex_buffer_write(buffer, vertices.data(), bufferBytes) == JGE_OK);
    return {buffer, jge_vertex_buffer_destroy};
}

Texture makeTexture(JgeDevice *device, JgeTextureFormat format = JGE_TEXTURE_R8_UNORM) {
    const JgeTextureDesc desc{sizeof desc, JGE_ABI_VERSION, maskSize, maskSize, format};
    JgeTexture *texture = nullptr;
    CHECK(jge_texture_create(device, &desc, &texture) == JGE_OK);
    return {texture, jge_texture_destroy};
}

Pipeline makePipeline(JgeDevice *device, JgeFilter filter) {
    constexpr JgeVertexAttribute attributes[] = {
        {offsetof(Vertex, x), JGE_VERTEX_FLOAT2}, {offsetof(Vertex, u), JGE_VERTEX_FLOAT2},
        {offsetof(Vertex, color), JGE_VERTEX_UNORM8X4}
    };
    JgePipelineDesc desc{
        sizeof desc, JGE_ABI_VERSION, {drawing_vs, sizeof drawing_vs, JGE_SHADER_DXBC},
        {drawing_ps, sizeof drawing_ps, JGE_SHADER_DXBC}, attributes, 3, sizeof(Vertex),
        JGE_BLEND_PREMULTIPLIED, filter
    };
    JgePipeline *pipeline = nullptr;
    desc.stride -= 1;
    CHECK(jge_pipeline_create(device, &desc, &pipeline) == JGE_INVALID_ARGUMENT && !pipeline);
    desc.stride = sizeof(Vertex);
    CHECK(jge_pipeline_create(device, &desc, &pipeline) == JGE_OK);
    return {pipeline, jge_pipeline_destroy};
}

void expectPixels(JgeDevice *device, JgeSurface *surface) {
    JgeD3D11Interop native{sizeof native, JGE_ABI_VERSION, nullptr, nullptr, nullptr};
    CHECK(jge_d3d11_interop(device, &native) == JGE_OK);
    // The surface's drawing image holds the frame that present publishes.
    ComPtr<ID3D11Texture2D> target = static_cast<jge::d3d11::Surface *>(surface)->image;
    CHECK(target);
    D3D11_TEXTURE2D_DESC desc{};
    target->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    CHECK(SUCCEEDED(native.device->CreateTexture2D(&desc, nullptr, &staging)));
    native.context->CopyResource(staging.Get(), target.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CHECK(SUCCEEDED(native.context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)));
    for (unsigned y = 0; y < desc.Height; ++y) {
        for (unsigned x = 0; x < desc.Width; ++x) {
            const auto *pixel = static_cast<const uint8_t *>(mapped.pData) + y * mapped.RowPitch + x * 4;
            const bool red = x >= 7 && x < 40 && y >= 5 && y < 31;
            const bool blue = x >= 23 && x < 56 && y >= 17 && y < 43;
            CHECK(std::abs(int(pixel[0]) - (blue ? 110 : 0)) <= 1);
            CHECK(pixel[1] == 0);
            CHECK(std::abs(int(pixel[2]) - (red ? (blue ? 100 : 200) : 0)) <= 1);
            CHECK(pixel[3] == 255);
        }
    }
    native.context->Unmap(staging.Get(), 0);
}
}

void verifyDrawing(JgeDevice *device, JgeSurface *surface, bool hardware) {
    constexpr uint64_t budget = bufferBytes + 2 * maskBytes;
    CHECK(jge_device_resource_limit(device, budget) == JGE_OK);
    auto buffer = makeBuffer(device);
    auto full = makeTexture(device);
    auto half = makeTexture(device);
    {
        // Exactly at the budget. Allocation failure and a failed limit edit
        // must leave the current reservations intact.
        const JgeTextureDesc desc{sizeof desc, JGE_ABI_VERSION, 1, 1, JGE_TEXTURE_BGRA8_UNORM};
        JgeTexture *extra = nullptr;
        CHECK(jge_texture_create(device, &desc, &extra) == JGE_LIMIT && !extra);
        CHECK(jge_device_resource_limit(device, budget - 1) == JGE_LIMIT);
    }
    JgeResourceStats stats{sizeof stats, JGE_ABI_VERSION};
    CHECK(jge_device_resource_stats(device, &stats) == JGE_OK);
    CHECK(stats.limit_bytes == budget && stats.vertex_bytes == bufferBytes && stats.texture_bytes == 2 * maskBytes);

    // Padded rows and a partial center-texel update exercise atlas writes.
    constexpr std::array<uint8_t, 11> initial{255, 255, 255, 7, 255, 255, 255, 7, 255, 255, 255};
    const JgeRect fullRect{0, 0, maskSize, maskSize};
    CHECK(jge_texture_write(full.get(), fullRect, initial.data(), initial.size() - 1, 4) == JGE_INVALID_ARGUMENT);
    CHECK(jge_texture_write(full.get(), fullRect, initial.data(), initial.size(), 2) == JGE_INVALID_ARGUMENT);
    CHECK(jge_texture_write(full.get(), fullRect, initial.data(), initial.size(), 4) == JGE_OK);
    CHECK(jge_texture_write(half.get(), fullRect, initial.data(), initial.size(), 4) == JGE_OK);
    constexpr uint8_t center = 128;
    CHECK(jge_texture_write(half.get(), {3, 1, 1, 1}, &center, 1, 1) == JGE_INVALID_ARGUMENT);
    CHECK(jge_texture_write(half.get(), {1, 1, 1, 1}, &center, 1, 1) == JGE_OK);

    auto point = makePipeline(device, JGE_FILTER_NEAREST);
    auto linear = makePipeline(device, JGE_FILTER_LINEAR);
    JgeDraw draws[]{
        {point.get(), full.get(), 0, 6, {7, 5, 33, 26}},
        {linear.get(), half.get(), 6, 6, {23, 17, 33, 26}}
    };
    const JgeRenderPass pass{sizeof pass, JGE_ABI_VERSION, buffer.get(), draws, 2, {0, 0, 0, 1}};
    draws[1].first_vertex = 8;
    CHECK(jge_surface_render(surface, &pass) == JGE_INVALID_ARGUMENT);
    draws[1].first_vertex = 6;
    CHECK(jge_surface_present(surface) == JGE_NOT_READY);

    const JgeDeviceDesc secondDesc{sizeof secondDesc, JGE_ABI_VERSION, JGE_BACKEND_D3D11,
        hardware ? JgeAdapterMode(JGE_ADAPTER_HARDWARE) : JgeAdapterMode(JGE_ADAPTER_SOFTWARE)};
    JgeDevice *other = nullptr;
    CHECK(jge_device_create(&secondDesc, &other) == JGE_OK);
    Device second(other, jge_device_release);
    CHECK(jge_surface_ready(surface, other) == JGE_INVALID_ARGUMENT);
    auto foreign = makeTexture(other);
    draws[1].texture = foreign.get();
    CHECK(jge_surface_render(surface, &pass) == JGE_INVALID_ARGUMENT);
    draws[1].texture = half.get();
    foreign.reset();
    second.reset();

    JgeCompletion *marker = nullptr;
    CHECK(jge_completion_create(device, &marker) == JGE_OK);
    Completion completion(marker, jge_completion_destroy);
    CHECK(jge_completion_status(marker) == JGE_NOT_READY);
    CHECK(retry([&] { return jge_surface_render(surface, &pass); }) == JGE_OK);
    expectPixels(device, surface);
    CHECK(retry([&] { return jge_surface_present(surface); }) == JGE_OK);
    // Repeat with the center red channel supplied by BGRA data, so a format
    // swap or a wrong byte offset can't pass the same readback.
    CHECK(jge_device_resource_limit(device, budget + 4 * maskBytes) == JGE_OK);
    auto color = makeTexture(device, JGE_TEXTURE_BGRA8_UNORM);
    const std::array<uint8_t, 4> bgra{255, 11, center, 255};
    CHECK(jge_texture_write(color.get(), {1, 1, 1, 1}, bgra.data(), bgra.size(), 4) == JGE_OK);
    draws[1].pipeline = point.get();
    draws[1].texture = color.get();
    CHECK(retry([&] { return jge_surface_render(surface, &pass); }) == JGE_OK);
    CHECK(jge_completion_signal(marker) == JGE_OK);
    CHECK(jge_completion_signal(marker) == JGE_NOT_READY);
    // Native resources remain valid for queued work after their handles close.
    buffer.reset();
    full.reset();
    half.reset();
    color.reset();
    point.reset();
    linear.reset();
    CHECK(jge_device_resource_stats(device, &stats) == JGE_OK);
    CHECK(stats.vertex_bytes == 0 && stats.texture_bytes == 0);
    expectPixels(device, surface);
    CHECK(retry([&] { return jge_surface_present(surface); }) == JGE_OK);
    CHECK(retry([&] { return jge_completion_status(marker); }) == JGE_OK);
    CHECK(jge_completion_signal(marker) == JGE_OK);
    CHECK(jge_device_submit(device) == JGE_OK);
    CHECK(retry([&] { return jge_completion_status(marker); }) == JGE_OK);
    std::puts("Verified ordered clipped draws, R8 and BGRA8 uploads, resource lifetime and completion");
}
