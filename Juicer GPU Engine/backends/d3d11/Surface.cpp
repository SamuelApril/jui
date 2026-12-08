#include "Surface.h"
#include <cstddef>
#include <memory>
#include <new>
#include <utility>

namespace jge::d3d11 {
namespace {
constexpr UINT swapFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

Device &owner(Surface &surface) noexcept {
    return *static_cast<Device *>(surface.device);
}

JgeStatus makeTarget(Surface &surface) noexcept {
    auto &device = owner(surface);
    ComPtr<ID3D11Texture2D> buffer;
    auto result = surface.chain->GetBuffer(0, IID_PPV_ARGS(&buffer));
    if (SUCCEEDED(result))
        result = device.native->CreateRenderTargetView(buffer.Get(), nullptr, &surface.target);
    return fromResult(result, device.native.Get());
}

JgeStatus open(Surface &surface, uint32_t width, uint32_t height) noexcept {
    auto &device = owner(surface);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    // Composition chains require STRETCH. An HWND chain must preserve the
    // previous frame's pixel size while its replacement is being drawn.
    desc.Scaling = surface.transparent ? DXGI_SCALING_STRETCH : DXGI_SCALING_NONE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Flags = swapFlags;

    ComPtr<IDXGISwapChain1> chain;
    ComPtr<IDXGISwapChain2> paced;
    HRESULT result = S_OK;
    if (surface.transparent) {
        // Composition chains carry premultiplied alpha; the documented
        // contract for CreateSwapChainForComposition is the flip-sequential model.
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        result = device.factory->CreateSwapChainForComposition(device.native.Get(), &desc, nullptr, &chain);
    } else {
        result = device.factory->CreateSwapChainForHwnd(device.native.Get(), surface.window, &desc,
                                                        nullptr, nullptr, &chain);
    }
    if (FAILED(result) || FAILED(result = chain.As(&paced)) ||
        FAILED(result = paced->SetMaximumFrameLatency(1)))
        return fromResult(result, device.native.Get());
    if (surface.transparent) {
        if (!surface.composition) {
            ComPtr<IDXGIDevice> dxgi;
            if (FAILED(result = device.native.As(&dxgi)) ||
                FAILED(result = DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&surface.composition))) ||
                // The material belongs behind native child slots. A topmost
                // visual blends the window's theme over the child's pixels.
                FAILED(result = surface.composition->CreateTargetForHwnd(surface.window, FALSE, &surface.compositionTarget)) ||
                FAILED(result = surface.composition->CreateVisual(&surface.visual)) ||
                FAILED(result = surface.compositionTarget->SetRoot(surface.visual.Get()))) {
                surface.visual.Reset();
                surface.compositionTarget.Reset();
                surface.composition.Reset();
                return fromResult(result, device.native.Get());
            }
        }
    }
    HANDLE event = paced->GetFrameLatencyWaitableObject();
    if (!event)
        return JGE_PLATFORM_ERROR;
    // Publish the composition content only after acquiring the pacing handle.
    if (surface.transparent &&
        (FAILED(result = surface.visual->SetContent(chain.Get())) ||
         FAILED(result = surface.composition->Commit()))) {
        const auto failure = fromResult(result, device.native.Get());
        // A failed open must not retain an unowned chain in the visual tree.
        if (FAILED(surface.visual->SetContent(nullptr)) ||
            FAILED(surface.composition->Commit())) {
            surface.visual.Reset();
            surface.compositionTarget.Reset();
            surface.composition.Reset();
        }
        CloseHandle(event);
        return failure;
    }
    surface.readyEvent = event;
    surface.chain = std::move(paced);
    // The host owns window mode and keyboard shortcuts.
    device.factory->MakeWindowAssociation(surface.window, DXGI_MWA_NO_ALT_ENTER);
    return JGE_OK;
}

JgeStatus live(Surface &surface) noexcept {
    if (status(*surface.device) != JGE_OK)
        return JGE_DEVICE_LOST;
    return IsWindow(surface.window) ? JGE_OK : JGE_PLATFORM_ERROR;
}

bool visible(const Surface &surface) noexcept {
    return surface.chain && IsWindowVisible(surface.window) &&
           !IsIconic(GetAncestor(surface.window, GA_ROOT));
}

void releaseBuffers(Surface &surface) noexcept {
    surface.target.Reset();
    surface.frameWait.close();
    if (surface.readyEvent) {
        CloseHandle(surface.readyEvent);
        surface.readyEvent = nullptr;
    }
    if (surface.chain) {
        if (surface.visual) {
            surface.visual->SetContent(nullptr);
            surface.composition->Commit();
        }
        surface.chain.Reset();
        // D3D11 defers deletion. Flush after releasing the chain so the host
        // can recreate it on the same HWND. Ordinary frames never flush.
        owner(surface).context->Flush();
    }
    surface.width = surface.height = 0;
    surface.prepared = false;
    surface.permit = false;
    surface.backgroundSet = false;
}
}

Surface::~Surface() {
    releaseBuffers(*this);
}

void destroySurface(JgeSurface *surface) noexcept {
    delete static_cast<Surface *>(surface);
}

JgeStatus resize(JgeSurface &base, uint32_t width, uint32_t height) noexcept {
    auto &surface = static_cast<Surface &>(base);
    const auto available = live(surface);
    if (available != JGE_OK)
        return available;
    surface.prepared = false;
    if (!width || !height) {
        releaseBuffers(surface);
        return JGE_OK;
    }
    if (!surface.chain || width != surface.width || height != surface.height) {
        if (surface.chain) {
            // Pass completion unbinds the target. Release its view before
            // requesting new back buffers from DXGI.
            surface.target.Reset();
            auto &device = owner(surface);
            const auto result = surface.chain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, swapFlags);
            const auto resized = fromResult(result, device.native.Get());
            if (resized != JGE_OK)
                return resized;
        } else {
            const auto opened = open(surface, width, height);
            if (opened != JGE_OK)
                return opened;
        }
        surface.width = width;
        surface.height = height;
    }
    if (!surface.target) {
        const auto target = makeTarget(surface);
        if (target != JGE_OK)
            return target;
    }
    return JGE_OK;
}

JgeStatus ready(JgeSurface &base) noexcept {
    auto &surface = static_cast<Surface &>(base);
    const auto available = live(surface);
    if (available != JGE_OK)
        return available;
    if (!visible(surface))
        return JGE_OCCLUDED;
    if (!surface.target)
        return JGE_NOT_READY;
    if (!surface.permit && surface.frameWait.armed()) {
        switch (surface.frameWait.take()) {
        case FrameWait::Result::pending: return JGE_NOT_READY;
        case FrameWait::Result::failed: return JGE_PLATFORM_ERROR;
        case FrameWait::Result::signaled: surface.permit = true; break;
        case FrameWait::Result::timeout: break;
        }
    }
    if (!surface.permit) {
        const auto result = WaitForSingleObject(surface.readyEvent, 0);
        if (result != WAIT_OBJECT_0)
            return result == WAIT_TIMEOUT ? JGE_NOT_READY : JGE_PLATFORM_ERROR;
        surface.permit = true;
    }
    return JGE_OK;
}

JgeStatus queueFrameWake(JgeSurface *base, HWND window, UINT message, WPARAM ticket) noexcept {
    auto &surface = *static_cast<Surface *>(base);
    if (const auto available = live(surface); available != JGE_OK)
        return available;
    if (!visible(surface))
        return JGE_OCCLUDED;
    // A caller that already owns a permit can be blocked inside Present or
    // resizing. DXGI owes no new frame signal until a frame is submitted.
    if (!surface.target || surface.permit || surface.frameWait.armed())
        return JGE_NOT_READY;
    return surface.frameWait.arm(surface.readyEvent, window, message, ticket);
}

bool frameWakeCompleted(const JgeSurface *base) noexcept {
    return static_cast<const Surface *>(base)->frameWait.completed();
}

void cancelFrameWake(JgeSurface *base) noexcept {
    auto &surface = *static_cast<Surface *>(base);
    if (surface.frameWait.cancel())
        surface.permit = true;
}

JgeStatus awaitFramePermit(JgeSurface *base, DWORD timeoutMs) noexcept {
    auto &surface = *static_cast<Surface *>(base);
    if (const auto available = live(surface); available != JGE_OK)
        return available;
    if (!visible(surface))
        return JGE_OCCLUDED;
    if (!surface.target)
        return JGE_NOT_READY;
    if (surface.permit)
        return JGE_OK;
    // A pool wait may already hold the grant; collect it rather than wait.
    if (surface.frameWait.armed() && surface.frameWait.cancel()) {
        surface.permit = true;
        return JGE_OK;
    }
    const auto result = WaitForSingleObject(surface.readyEvent, timeoutMs);
    if (result != WAIT_OBJECT_0)
        return result == WAIT_TIMEOUT ? JGE_NOT_READY : JGE_PLATFORM_ERROR;
    surface.permit = true;
    return JGE_OK;
}

JgeStatus clear(JgeSurface &base, JgeColor color) noexcept {
    const auto available = ready(base);
    if (available != JGE_OK)
        return available;
    auto &surface = static_cast<Surface &>(base);
    if (!surface.transparent && (!surface.backgroundSet || surface.background.r != color.r ||
        surface.background.g != color.g || surface.background.b != color.b)) {
        // Fill a newly exposed strip during resize with this surface's paper.
        const DXGI_RGBA paper{color.r, color.g, color.b, 1.f};
        if (SUCCEEDED(surface.chain->SetBackgroundColor(&paper))) {
            surface.background = color;
            surface.backgroundSet = true;
        }
    }
    const float channels[]{color.r, color.g, color.b, color.a};
    owner(surface).context->ClearRenderTargetView(surface.target.Get(), channels);
    surface.prepared = true;
    return JGE_OK;
}

JgeStatus present(JgeSurface &base) noexcept {
    auto &surface = static_cast<Surface &>(base);
    const auto available = live(surface);
    if (available != JGE_OK)
        return available;
    if (!visible(surface)) {
        surface.prepared = false;
        return JGE_OCCLUDED;
    }
    if (!surface.prepared)
        return JGE_NOT_READY;
    const auto result = surface.chain->Present(1, DXGI_PRESENT_DO_NOT_WAIT);
    const auto presented = fromResult(result, owner(surface).native.Get());
    if (presented != JGE_NOT_READY) {
        surface.prepared = false;
        // Occlusion can reject presentation without enqueuing a new frame.
        if (presented != JGE_OCCLUDED)
            surface.permit = false;
    }
    return presented;
}
}

JgeStatus jge_win32_surface_create(JgeDevice *device, const JgeWin32SurfaceDesc *desc,
                                  JgeSurface **out) {
    if (!out)
        return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    // Descriptors from before `flags` end at `height`; they stay opaque.
    if (!desc || desc->size < offsetof(JgeWin32SurfaceDesc, flags) || desc->abi_version != JGE_ABI_VERSION || !desc->hwnd)
        return JGE_INVALID_ARGUMENT;
    const uint32_t flags = desc->size >= sizeof(*desc) ? desc->flags : 0;
    if (flags & ~uint32_t(JGE_WIN32_SURFACE_TRANSPARENT))
        return JGE_INVALID_ARGUMENT;
    const auto owned = jge::ownerStatus(device);
    if (owned != JGE_OK)
        return owned;
    if (device->info.backend != JGE_BACKEND_D3D11)
        return JGE_UNSUPPORTED;
    const auto window = static_cast<HWND>(desc->hwnd);
    DWORD process = 0;
    if (!GetWindowThreadProcessId(window, &process) || process != GetCurrentProcessId())
        return JGE_INVALID_ARGUMENT;
    if (!jge::fitsSurface(*device, desc->width, desc->height))
        return JGE_LIMIT;

    auto surface = std::unique_ptr<jge::d3d11::Surface>(
        new (std::nothrow) jge::d3d11::Surface(static_cast<jge::d3d11::Device *>(device), window,
                                               (flags & JGE_WIN32_SURFACE_TRANSPARENT) != 0));
    if (!surface)
        return JGE_OUT_OF_MEMORY;
    const auto result = jge_surface_resize(surface.get(), desc->width, desc->height);
    if (result != JGE_OK)
        return result;
    const auto retained = jge_device_retain(device);
    if (retained != JGE_OK)
        return retained;
    *out = surface.release();
    return JGE_OK;
}
