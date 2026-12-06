#pragma once

#include "Device.h"
#include "FrameWait.h"
#include <dcomp.h>

namespace jge::d3d11 {
struct Surface final : JgeSurface {
    const HWND window;
    ComPtr<IDXGISwapChain2> chain;
    ComPtr<ID3D11RenderTargetView> target;
    HANDLE readyEvent = nullptr;
    FrameWait frameWait;
    bool permit = false;
    bool prepared = false;
    // Transparent surfaces present through one DirectComposition visual that
    // holds the swap chain; the visual tree outlives chain recreation.
    const bool transparent;
    JgeColor background{};
    bool backgroundSet = false;
    ComPtr<IDCompositionDevice> composition;
    ComPtr<IDCompositionTarget> compositionTarget;
    ComPtr<IDCompositionVisual> visual;

    Surface(Device *device, HWND hwnd, bool alpha) noexcept : JgeSurface{device}, window(hwnd), transparent(alpha) {}
    ~Surface();
};
}
