#include <jui.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <thread>

namespace {
using BYTE = unsigned char;
#include "JuiRegionTest_ps.h"
}

extern "C" JgeStatus recordPainterScene(JuiPainter *, const JgeTexture *, const JgeTexture *);

#define CHECK(value) do { if (!(value)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #value); std::exit(1); } } while (0)

namespace {
using Microsoft::WRL::ComPtr;
constexpr uint32_t side = 64;
using Pixels = std::array<std::array<uint8_t, 4>, side * side>;

Pixels read(JgeDevice *device, JgeTexture *texture) {
    JgeD3D11Interop interop{sizeof interop, JGE_ABI_VERSION};
    CHECK(jge_d3d11_interop(device, &interop) == JGE_OK);
    JgeD3D11TextureInterop borrowed{sizeof borrowed, JGE_ABI_VERSION};
    CHECK(jge_d3d11_texture_interop(texture, &borrowed) == JGE_OK);
    CHECK(borrowed.texture && borrowed.sample_view && borrowed.target_view);
    auto *source = borrowed.texture;
    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);
    CHECK(desc.Width == side && desc.Height == side && desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM);
    desc.BindFlags = desc.MiscFlags = 0;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    CHECK(SUCCEEDED(interop.device->CreateTexture2D(&desc, nullptr, &staging)));
    interop.context->CopyResource(staging.Get(), source);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CHECK(SUCCEEDED(interop.context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)));
    Pixels pixels{};
    for (uint32_t y = 0; y < side; ++y)
        std::memcpy(pixels.data() + y * side, static_cast<const uint8_t *>(mapped.pData) + y * mapped.RowPitch, side * 4);
    interop.context->Unmap(staging.Get(), 0);
    return pixels;
}

void pixel(const Pixels &pixels, unsigned x, unsigned y, int r, int g, int b, int a) {
    const auto &p = pixels[y * side + x];
    CHECK(std::abs(int(p[0]) - b) <= 2 && std::abs(int(p[1]) - g) <= 2 &&
          std::abs(int(p[2]) - r) <= 2 && std::abs(int(p[3]) - a) <= 2);
}

JgeTexture *target(JgeDevice *device, JgeTextureFormat format = JGE_TEXTURE_BGRA8_UNORM) {
    const JgeTextureDesc desc{sizeof desc, JGE_ABI_VERSION, side, side, format};
    JgeTexture *texture = nullptr;
    CHECK(jge_target_create(device, &desc, &texture) == JGE_OK);
    return texture;
}

JuiPaintQuad quad() {
    JuiPaintQuad q{};
    q.size = sizeof q; q.abi_version = JUI_ABI_VERSION;
    q.width = q.height = float(side);
    q.transform.xx = q.transform.yy = 1;
    q.clip = {0, 0, side, side};
    q.top = q.bottom = {1, 1, 1, 1};
    q.u1 = q.v1 = 1;
    return q;
}

void exercise(JgeDevice *device) {
    auto *layer = target(device), *mask = target(device, JGE_TEXTURE_R8_UNORM), *image = target(device);
    const JgeRenderPass empty{sizeof empty, JGE_ABI_VERSION, nullptr, nullptr, 0, {.5f, 0, 0, 1}};
    CHECK(jge_target_render(mask, &empty, JGE_LOAD_CLEAR) == JGE_OK);
    auto clear = empty;
    clear.clear = {0, 0, .25f, .5f};
    CHECK(jge_target_render(image, &clear, JGE_LOAD_CLEAR) == JGE_OK);
    const JuiPainterDesc desc{sizeof desc, JUI_ABI_VERSION, 8, 8};
    JuiPainter *p = nullptr;
    CHECK(jui_painter_create(device, &desc, &p) == JGE_OK);
    CHECK(jui_painter_begin(p, side, side) == JGE_OK);
    CHECK(recordPainterScene(p, mask, image) == JGE_OK);
    CHECK(jui_painter_target(p, layer, {0, 0, 0, 0}, JGE_LOAD_CLEAR) == JGE_OK);
    const auto original = read(device, layer);
    JuiPainterStats stats{sizeof stats, JUI_ABI_VERSION};
    CHECK(jui_painter_stats(p, &stats) == JGE_OK);
    CHECK(stats.quad_count == 5 && stats.batch_count == 3 && stats.upload_count == 1);
    pixel(original, 14, 14, 255, 0, 0, 255);
    pixel(original, 4, 4, 0, 0, 0, 0);
    pixel(original, 33, 14, 0, 255, 0, 255);
    pixel(original, 42, 14, 0, 0, 0, 0);
    pixel(original, 14, 32, 0, 6, 249, 255);
    pixel(original, 14, 51, 0, 249, 6, 255);
    pixel(original, 35, 35, 128, 128, 128, 128);
    pixel(original, 47, 35, 0, 0, 64, 128);
    // A warm render reuses recorded geometry, and a failed self-read cannot clear it.
    CHECK(jui_painter_target(p, layer, {0, 0, 0, 0}, JGE_LOAD_CLEAR) == JGE_OK);
    CHECK(read(device, layer) == original);
    CHECK(jui_painter_stats(p, &stats) == JGE_OK && stats.upload_count == 1);
    CHECK(jui_painter_begin(p, side, side) == JGE_OK);
    auto q = quad(); q.kind = JUI_PAINT_IMAGE; q.texture = layer;
    CHECK(jui_painter_quad(p, &q) == JGE_OK);
    CHECK(jui_painter_target(p, layer, {1, 1, 1, 1}, JGE_LOAD_CLEAR) == JGE_INVALID_ARGUMENT);
    CHECK(read(device, layer) == original);
    // Sampling a previous pass's output must work without a CPU copy or wait.
    CHECK(jui_painter_target(p, image, {0, 0, 0, 0}, JGE_LOAD_CLEAR) == JGE_OK);
    CHECK(read(device, image) == original);
    CHECK(jui_painter_begin(p, side, side) == JGE_OK);
    q = quad(); q.top = q.bottom = {0, 0, 1, .5f}; q.clip = {8, 8, 4, 4};
    CHECK(jui_painter_quad(p, &q) == JGE_OK);
    CHECK(jui_painter_target(p, layer, {}, JGE_LOAD_PRESERVE) == JGE_OK);
    auto blended = read(device, layer);
    pixel(blended, 9, 9, 127, 0, 128, 255);
    pixel(blended, 14, 14, 255, 0, 0, 255);
    // Rotate local geometry by 90 degrees and verify target-space clipping.
    CHECK(jui_painter_begin(p, side, side) == JGE_OK);
    q = quad(); q.width = 10; q.height = 20;
    q.transform = {0, -1, 1, 0, 30, 10};
    q.clip = {15, 0, 49, 64};
    CHECK(jui_painter_quad(p, &q) == JGE_OK);
    CHECK(jui_painter_target(p, layer, {}, JGE_LOAD_CLEAR) == JGE_OK);
    const auto rotated = read(device, layer);
    pixel(rotated, 20, 15, 255, 255, 255, 255);
    pixel(rotated, 12, 15, 0, 0, 0, 0);
    pixel(rotated, 20, 25, 0, 0, 0, 0);
    JgeTexture *sampled = nullptr;
    const JgeTextureDesc sampledDesc{sizeof sampledDesc, JGE_ABI_VERSION, side, side, JGE_TEXTURE_BGRA8_UNORM};
    CHECK(jge_texture_create(device, &sampledDesc, &sampled) == JGE_OK);
    CHECK(jge_target_render(sampled, &empty, JGE_LOAD_CLEAR) == JGE_INVALID_ARGUMENT);
    CHECK(jge_texture_destroy(sampled) == JGE_OK);
    // The shadow extends outside a bounded card and keeps the caster clear.
    CHECK(jui_painter_begin(p, side, side) == JGE_OK);
    q = quad();
    q.kind = JUI_PAINT_SHADOW;
    q.x = q.y = 20; q.width = q.height = 24;
    q.radius = 4; q.stroke = 5; q.u0 = 0; q.v0 = 6;
    q.top = q.bottom = {1, 1, 1, .5f};
    CHECK(jui_painter_quad(p, &q) == JGE_OK);
    CHECK(jui_painter_target(p, layer, {}, JGE_LOAD_CLEAR) == JGE_OK);
    const auto shadow = read(device, layer);
    pixel(shadow, 32, 32, 0, 0, 0, 0);
    pixel(shadow, 4, 4, 0, 0, 0, 0);
    CHECK(shadow[48 * side + 32][3] > 40);
    CHECK(shadow[53 * side + 32][3] < shadow[48 * side + 32][3]);
    // Capacity failures preserve earlier operations and never silently flush.
    CHECK(jui_painter_begin(p, side, side) == JGE_OK);
    q = quad();
    for (unsigned i = 0; i < desc.quad_capacity; ++i) CHECK(jui_painter_quad(p, &q) == JGE_OK);
    CHECK(jui_painter_quad(p, &q) == JGE_LIMIT);
    CHECK(jui_painter_target(p, layer, {}, JGE_LOAD_CLEAR) == JGE_OK);
    pixel(read(device, layer), 32, 32, 255, 255, 255, 255);
    q.transform.xx = std::numeric_limits<float>::quiet_NaN();
    CHECK(jui_painter_quad(p, &q) == JGE_INVALID_ARGUMENT);
    std::thread worker([&] {
        CHECK(jui_painter_begin(p, side, side) == JGE_WRONG_THREAD);
        CHECK(jui_painter_destroy(p) == JGE_WRONG_THREAD);
        CHECK(jge_target_render(layer, &empty, JGE_LOAD_CLEAR) == JGE_WRONG_THREAD);
    });
    worker.join();
    CHECK(jui_painter_destroy(p) == JGE_OK);
    CHECK(jge_texture_destroy(layer) == JGE_OK);
    CHECK(jge_texture_destroy(mask) == JGE_OK);
    CHECK(jge_texture_destroy(image) == JGE_OK);
    JgeResourceStats resources{sizeof resources, JGE_ABI_VERSION};
    CHECK(jge_device_resource_stats(device, &resources) == JGE_OK);
    CHECK(resources.vertex_bytes == 0 && resources.texture_bytes == 0);
    const JgeTextureDesc td{sizeof td, JGE_ABI_VERSION, side, side, JGE_TEXTURE_BGRA8_UNORM};
    CHECK(jge_device_resource_limit(device, side * side * 4 - 1) == JGE_OK);
    JgeTexture *rejected = nullptr;
    CHECK(jge_target_create(device, &td, &rejected) == JGE_LIMIT && !rejected);
}
}

namespace {
// Regions share a shader and keep their own b1 data, size and draw order.
// The parameterless region must see an unbound b1 slot.
void regions(JgeDevice *device) {
    auto *layer = target(device);
    const JuiPainterDesc desc{sizeof desc, JUI_ABI_VERSION, 8, 8};
    JuiPainter *p = nullptr;
    CHECK(jui_painter_create(device, &desc, &p) == JGE_OK);
    JuiShader *shader = nullptr;
    CHECK(jui_shader_create(device, {jui_region_test_ps, sizeof jui_region_test_ps, JGE_SHADER_DXBC}, &shader) == JGE_OK);
    struct alignas(16) Data { float color[4], expected[4]; };
    const Data red{{1, 0, 0, 1}, {32, 64, 0, 0}}, green{{0, 1, 0, 1}, {32, 32, 0, 0}};
    CHECK(jui_painter_begin(p, side, side) == JGE_OK);
    JuiPaintRegion left{sizeof left, JUI_ABI_VERSION, shader, 0, 0, 32, 64, {0, 0, side, side}, &red, sizeof red};
    JuiPaintRegion right = left;
    right.x = 32; right.height = 32; right.parameters = &green;
    CHECK(jui_painter_region(p, &left) == JGE_OK);
    CHECK(jui_painter_region(p, &right) == JGE_OK);
    JuiPaintRegion unbound = right;
    unbound.y = 32; unbound.parameters = nullptr; unbound.parameter_bytes = 0;
    CHECK(jui_painter_region(p, &unbound) == JGE_OK);
    auto over = quad(); // A white square drawn after the regions covers them.
    over.x = 40; over.y = 8; over.width = over.height = 8;
    CHECK(jui_painter_quad(p, &over) == JGE_OK);
    CHECK(jui_painter_target(p, layer, {0, 0, 0, 0}, JGE_LOAD_CLEAR) == JGE_OK);
    const auto pixels = read(device, layer);
    pixel(pixels, 10, 50, 255, 0, 0, 255);  // Left region, red data.
    pixel(pixels, 50, 24, 0, 255, 0, 255);  // Right region, green data.
    pixel(pixels, 44, 12, 255, 255, 255, 255); // Later quad stays on top.
    pixel(pixels, 50, 50, 0, 0, 255, 255); // Missing b1 gives the shader's blue fallback.
    JuiPainterStats stats{sizeof stats, JUI_ABI_VERSION};
    CHECK(jui_painter_stats(p, &stats) == JGE_OK && stats.batch_count == 4);
    // Invalid data sizes are rejected before recording.
    JuiPaintRegion bad = left;
    bad.parameter_bytes = 8;
    CHECK(jui_painter_region(p, &bad) == JGE_INVALID_ARGUMENT);
    jui_shader_destroy(shader);
    CHECK(jui_painter_destroy(p) == JGE_OK);
    CHECK(jge_texture_destroy(layer) == JGE_OK);
}
}

namespace {
// A blob covers its boxes, leaves distant pixels empty and fills the concave
// corner where two rows of different width meet (the smooth union); a sharp
// union (blend 0) leaves that corner empty.
void blobs(JgeDevice *device) {
    auto *layer = target(device);
    const JuiPainterDesc desc{sizeof desc, JUI_ABI_VERSION, 8, 8};
    JuiPainter *p = nullptr;
    CHECK(jui_painter_create(device, &desc, &p) == JGE_OK);
    const float boxes[] = {8, 8, 32, 12, 8, 20, 48, 12};
    for (const float blend : {8.f, 0.f}) {
        JuiPaintBlob blob{sizeof blob, JUI_ABI_VERSION, boxes, 2, 4, blend, 0, 0,
            {1, 0, 0, 1}, {}, {}, {0, 0, side, side}};
        CHECK(jui_painter_begin(p, side, side) == JGE_OK);
        CHECK(jui_painter_blob(p, &blob) == JGE_OK);
        CHECK(jui_painter_target(p, layer, {0, 0, 0, 0}, JGE_LOAD_CLEAR) == JGE_OK);
        const auto pixels = read(device, layer);
        pixel(pixels, 20, 14, 255, 0, 0, 255);   // inside the first row
        pixel(pixels, 50, 26, 255, 0, 0, 255);   // inside the wider second row
        pixel(pixels, 60, 4, 0, 0, 0, 0);        // far outside
        const auto corner = pixels[18 * side + 42][3]; // above row 2, right of row 1
        CHECK(blend > 0 ? corner > 0 : corner == 0);
    }
    JuiPaintBlob bad{sizeof bad, JUI_ABI_VERSION, boxes, JUI_BLOB_MAX_BOXES + 1};
    CHECK(jui_painter_blob(p, &bad) == JGE_INVALID_ARGUMENT);
    CHECK(jui_painter_destroy(p) == JGE_OK);
    CHECK(jge_texture_destroy(layer) == JGE_OK);
}
}

int main(int argc, char **argv) {
    const bool hardware = argc > 1 && std::strcmp(argv[1], "--hardware") == 0;
    const JgeDeviceDesc desc{sizeof desc, JGE_ABI_VERSION, JGE_BACKEND_D3D11,
        JgeAdapterMode(hardware ? JGE_ADAPTER_HARDWARE : JGE_ADAPTER_SOFTWARE)};
    JgeDevice *device = nullptr;
    const auto status = jge_device_create(&desc, &device);
    if (hardware && status == JGE_UNSUPPORTED) return 77;
    CHECK(status == JGE_OK);
    regions(device);
    blobs(device);
    exercise(device);
    CHECK(jge_device_release(device) == JGE_OK);
    std::puts("Painter and offscreen composition passed.");
}
