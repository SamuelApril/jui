#include "WindowsChecks.h"
#include "Drawing.h"
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace {
using jge::d3d11::ComPtr;
using Device = std::unique_ptr<JgeDevice, decltype(&jge_device_release)>;
using Surface = std::unique_ptr<JgeSurface, decltype(&jge_surface_destroy)>;
using Window = std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)>;

Window createWindow() {
    // The test exercises real presentation without taking keyboard focus.
    Window window(CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"Juicer GPU test",
                                  WS_POPUP, 8, 8, 64, 48, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr),
                  DestroyWindow);
    CHECK(window);
    ShowWindow(window.get(), SW_SHOWNOACTIVATE);
    return window;
}

Surface createSurface(JgeDevice *device, HWND window, uint32_t width, uint32_t height) {
    const JgeWin32SurfaceDesc desc{sizeof desc, JGE_ABI_VERSION, window, width, height};
    JgeSurface *surface = nullptr;
    CHECK(jge_win32_surface_create(device, &desc, &surface) == JGE_OK);
    CHECK(surface);
    return {surface, jge_surface_destroy};
}

void verifyFrame(const JgeD3D11Interop &native, JgeSurface *surface, uint32_t width, uint32_t height,
                 JgeColor color) {
    CHECK(retry([&] { return jge_surface_clear(surface, color); }) == JGE_OK);

    // The test alone reads the back buffer. Map waits for the clear/copy to
    // complete, then checks the full physical extent against the expected BGRA.
    ComPtr<ID3D11Texture2D> back;
    auto *chain = static_cast<jge::d3d11::Surface *>(surface)->chain.Get();
    CHECK(SUCCEEDED(chain->GetBuffer(0, IID_PPV_ARGS(&back))));
    D3D11_TEXTURE2D_DESC desc{};
    back->GetDesc(&desc);
    CHECK(desc.Width == width && desc.Height == height && desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    CHECK(SUCCEEDED(native.device->CreateTexture2D(&desc, nullptr, &staging)));
    native.context->CopyResource(staging.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE data{};
    CHECK(SUCCEEDED(native.context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &data)));
    const float expected[]{color.b, color.g, color.r, color.a};
    for (uint32_t y = 0; y < height; ++y) {
        const auto *row = static_cast<const uint8_t *>(data.pData) + size_t(y) * data.RowPitch;
        for (uint32_t x = 0; x < width; ++x)
            for (unsigned channel = 0; channel < 4; ++channel)
                CHECK(std::abs(int(row[size_t(x) * 4 + channel]) - std::lround(expected[channel] * 255)) <= 1);
    }
    native.context->Unmap(staging.Get(), 0);
    back.Reset();
    CHECK(retry([&] { return jge_surface_present(surface); }) == JGE_OK);
    CHECK(jge_surface_present(surface) == JGE_NOT_READY);
}
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    const bool hardware = std::strcmp(argv[1], "--hardware") == 0;
    CHECK(hardware || std::strcmp(argv[1], "--warp") == 0);
    const JgeAdapterMode mode = hardware ? JGE_ADAPTER_HARDWARE : JGE_ADAPTER_SOFTWARE;
    const JgeDeviceDesc desc{sizeof desc, JGE_ABI_VERSION, JGE_BACKEND_D3D11, mode};
    JgeDevice *handle = nullptr;
    const auto created = jge_device_create(&desc, &handle);
    if (hardware && created == JGE_UNSUPPORTED) {
        std::puts("No supported D3D11 hardware adapter");
        return 77;
    }
    CHECK(created == JGE_OK && handle);
    Device device(handle, jge_device_release);
    JgeDeviceInfo info{};
    info.size = sizeof info;
    info.abi_version = JGE_ABI_VERSION;
    CHECK(jge_device_info(handle, &info) == JGE_OK);
    CHECK(info.adapter == desc.adapter && info.backend == JGE_BACKEND_D3D11 && info.name[0]);
    CHECK(info.texture_2d_limit >= 64);
    CHECK(jge_device_status(handle) == JGE_OK);
    std::printf("D3D11 %s: %s, texture limit %u, adapter memory %llu bytes\n",
                hardware ? "hardware" : "WARP", info.name, info.texture_2d_limit,
                static_cast<unsigned long long>(info.dedicated_video_bytes));

    JgeD3D11Interop native{sizeof native, JGE_ABI_VERSION, nullptr, nullptr, nullptr};
    CHECK(jge_d3d11_interop(handle, &native) == JGE_OK);
    CHECK(native.device && native.context && native.factory);
    auto window = createWindow();
    auto surface = createSurface(handle, window.get(), 0, 0);
    constexpr JgeColor first{1, .25f, 0, 1}, next{0, .5f, 1, 1};
    CHECK(!static_cast<jge::d3d11::Surface *>(surface.get())->chain);
    CHECK(jge_surface_clear(surface.get(), first) == JGE_OCCLUDED);
    CHECK(jge_surface_resize(surface.get(), info.texture_2d_limit + 1, 48) == JGE_LIMIT);
    CHECK(jge_surface_resize(surface.get(), 64, 48) == JGE_OK);
    CHECK(jge_surface_clear(surface.get(), {0, 0, 0, std::numeric_limits<float>::quiet_NaN()}) == JGE_INVALID_ARGUMENT);
    CHECK(jge_surface_present(surface.get()) == JGE_NOT_READY);
    const auto &swapchain = static_cast<jge::d3d11::Surface *>(surface.get())->chain;
    DXGI_SWAP_CHAIN_DESC1 swapDesc{};
    CHECK(SUCCEEDED(swapchain->GetDesc1(&swapDesc)) && swapDesc.Scaling == DXGI_SCALING_NONE);
    verifyFrame(native, surface.get(), 64, 48, first);
    DXGI_RGBA paper{};
    CHECK(SUCCEEDED(swapchain->GetBackgroundColor(&paper)) && paper.r == first.r && paper.g == first.g);
    verifyDrawing(handle, surface.get(), hardware);

    std::thread other([&] {
        CHECK(jge_device_retain(handle) == JGE_WRONG_THREAD);
        CHECK(jge_device_release(handle) == JGE_WRONG_THREAD);
        CHECK(jge_surface_clear(surface.get(), next) == JGE_WRONG_THREAD);
        CHECK(jge_surface_destroy(surface.get()) == JGE_WRONG_THREAD);
        JgeD3D11Interop borrowed{sizeof borrowed, JGE_ABI_VERSION, nullptr, nullptr, nullptr};
        CHECK(jge_d3d11_interop(handle, &borrowed) == JGE_WRONG_THREAD && !borrowed.device);
    });
    other.join();

    CHECK(SetWindowPos(window.get(), nullptr, 0, 0, 52, 37, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOZORDER));
    CHECK(jge_surface_resize(surface.get(), 52, 37) == JGE_OK);
    verifyFrame(native, surface.get(), 52, 37, next);
    ShowWindow(window.get(), SW_HIDE);
    CHECK(jge_surface_clear(surface.get(), first) == JGE_OCCLUDED);
    CHECK(jge_surface_present(surface.get()) == JGE_OCCLUDED);
    ShowWindow(window.get(), SW_SHOWNOACTIVATE);
    CHECK(jge_surface_resize(surface.get(), 52, 0) == JGE_OK);
    CHECK(!static_cast<jge::d3d11::Surface *>(surface.get())->chain);
    CHECK(jge_surface_resize(surface.get(), 52, 37) == JGE_OK);
    verifyFrame(native, surface.get(), 52, 37, first);

    surface.reset();
    surface = createSurface(handle, window.get(), 52, 37);
    // An active surface retains the device even after its host releases it.
    device.reset();
    verifyFrame(native, surface.get(), 52, 37, next);
    CHECK(jge::d3d11::fromResult(DXGI_ERROR_DEVICE_REMOVED) == JGE_DEVICE_LOST);
    CHECK(jge::d3d11::fromResult(DXGI_ERROR_WAS_STILL_DRAWING) == JGE_NOT_READY);
    CHECK(jge::d3d11::fromResult(E_OUTOFMEMORY) == JGE_OUT_OF_MEMORY);
    return 0;
}
