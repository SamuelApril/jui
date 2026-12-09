#pragma once

#include "Composition.h"
#include "Device.h"
#include "FrameWait.h"

namespace jge::d3d11 {
// A window surface. Frames are drawn into `image`; present copies the image
// into a DirectComposition surface shown by the window's visual (see
// Composition.h). The swap chain's frame-latency object is emulated by
// `readyEvent`, signalled after the compositor's next frame.
struct Surface final : JgeSurface {
    const HWND window;
    // Premultiplied alpha, so window pixels may be translucent over a
    // system backdrop. Opaque surfaces ignore alpha.
    const bool transparent;
    ComPtr<ID3D11Texture2D> image;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<IDCompositionSurface> shown; // The composition surface in the tree.
    uint32_t shownWidth = 0, shownHeight = 0;
    composition::Node *node = nullptr;
    HANDLE readyEvent = nullptr;
    FrameWait frameWait;
    bool permit = false;
    bool prepared = false;

    Surface(Device *device, HWND hwnd, bool alpha) noexcept : JgeSurface{device}, window(hwnd), transparent(alpha) {}
    ~Surface();
};
}
