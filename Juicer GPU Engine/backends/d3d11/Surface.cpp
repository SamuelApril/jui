#include "Surface.h"
#include <cstddef>
#include <memory>
#include <new>
#include <utility>

// Window surfaces present through the shared DirectComposition tree
// (Composition.h): draw into a private image, copy it into the window's
// composition surface on present, publish with one Commit. Several windows
// updated in one geometry frame therefore reach the screen together.
namespace jge::d3d11 {
namespace {
Device &owner(Surface &surface) noexcept {
    return *static_cast<Device *>(surface.device);
}

IDCompositionSurfaceFactory *factory(Device &device) noexcept {
    if (!device.surfaceFactory) {
        auto *tree = composition::device();
        if (!tree || FAILED(tree->CreateSurfaceFactory(device.native.Get(), &device.surfaceFactory)))
            return nullptr;
    }
    return device.surfaceFactory.Get();
}

JgeStatus live(Surface &surface) noexcept {
    if (status(*surface.device) != JGE_OK)
        return JGE_DEVICE_LOST;
    return IsWindow(surface.window) ? JGE_OK : JGE_PLATFORM_ERROR;
}

bool visible(const Surface &surface) noexcept {
    return surface.image && IsWindowVisible(surface.window) &&
           !IsIconic(GetAncestor(surface.window, GA_ROOT));
}

// Suspension releases the drawing image. The composition surface stays in
// the tree until the next frame replaces it, so nothing flashes meanwhile.
void releaseBuffers(Surface &surface) noexcept {
    surface.target.Reset();
    surface.image.Reset();
    surface.width = surface.height = 0;
    surface.prepared = false;
}
}

Surface::~Surface() {
    frameWait.close();
    if (node) {
        composition::releaseContent(node, shown.Get());
        composition::detach(node);
    }
    shown.Reset();
    if (readyEvent) CloseHandle(readyEvent);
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
    if (surface.image && width == surface.width && height == surface.height)
        return JGE_OK;
    auto &device = owner(surface);
    releaseBuffers(surface);
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    auto result = device.native->CreateTexture2D(&desc, nullptr, &surface.image);
    if (SUCCEEDED(result))
        result = device.native->CreateRenderTargetView(surface.image.Get(), nullptr, &surface.target);
    if (FAILED(result)) {
        releaseBuffers(surface);
        return fromResult(result, device.native.Get());
    }
    surface.width = width;
    surface.height = height;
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
    // A caller that already owns a permit can present without waiting.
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

// A composition surface may be updated again before the compositor showed
// the previous update: the next Commit replaces it atomically. A geometry
// frame therefore takes its permit at once and never waits for the clock.
JgeStatus awaitFramePermit(JgeSurface *base, DWORD) noexcept {
    auto &surface = *static_cast<Surface *>(base);
    if (const auto available = live(surface); available != JGE_OK)
        return available;
    if (!visible(surface))
        return JGE_OCCLUDED;
    if (!surface.target)
        return JGE_NOT_READY;
    if (!surface.permit) {
        surface.frameWait.cancel();
        WaitForSingleObject(surface.readyEvent, 0); // Consume a pending tick.
        surface.permit = true;
    }
    return JGE_OK;
}

JgeStatus clear(JgeSurface &base, JgeColor color) noexcept {
    const auto available = ready(base);
    if (available != JGE_OK)
        return available;
    auto &surface = static_cast<Surface &>(base);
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
    auto &device = owner(surface);
    auto *surfaces = factory(device);
    if (!surfaces)
        return JGE_PLATFORM_ERROR;
    if (!surface.node && !(surface.node = composition::attach(surface.window)))
        return JGE_PLATFORM_ERROR;
    // A new size needs a new composition surface. It replaces the old one in
    // the same Commit as its first contents, so the window never shows an
    // empty or stretched frame.
    auto next = surface.shown;
    const bool replaced = !next || surface.shownWidth != surface.width || surface.shownHeight != surface.height;
    if (replaced) {
        next.Reset();
        const auto created = surfaces->CreateSurface(surface.width, surface.height, DXGI_FORMAT_B8G8R8A8_UNORM,
            surface.transparent ? DXGI_ALPHA_MODE_PREMULTIPLIED : DXGI_ALPHA_MODE_IGNORE, &next);
        if (FAILED(created))
            return fromResult(created, device.native.Get());
    }
    ComPtr<ID3D11Texture2D> canvas;
    POINT offset{};
    auto result = next->BeginDraw(nullptr, IID_PPV_ARGS(&canvas), &offset);
    if (FAILED(result))
        return fromResult(result, device.native.Get());
    device.context->CopySubresourceRegion(canvas.Get(), 0, UINT(offset.x), UINT(offset.y), 0,
                                          surface.image.Get(), 0, nullptr);
    canvas.Reset();
    device.context->Flush();
    result = next->EndDraw();
    if (FAILED(result))
        return fromResult(result, device.native.Get());
    // Always claim the window: another surface on it may have presented
    // since this one last did (setContent skips an unchanged content).
    composition::setContent(surface.node, next.Get());
    if (replaced) {
        surface.shown = std::move(next);
        surface.shownWidth = surface.width;
        surface.shownHeight = surface.height;
    }
    composition::changed();
    surface.prepared = false;
    surface.permit = false;
    composition::signalAfterComposition(surface.readyEvent);
    return JGE_OK;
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
    // Signalled: the first frame may render at once (see Composition.h).
    surface->readyEvent = CreateEventW(nullptr, FALSE, TRUE, nullptr);
    if (!surface->readyEvent)
        return JGE_PLATFORM_ERROR;
    const auto result = jge_surface_resize(surface.get(), desc->width, desc->height);
    if (result != JGE_OK)
        return result;
    const auto retained = jge_device_retain(device);
    if (retained != JGE_OK)
        return retained;
    *out = surface.release();
    return JGE_OK;
}

// Fill the top-level window behind `base` with one colour (0xRRGGBBAA,
// alpha ignored) beneath every presented surface. Area the window gains
// before its content presents then shows this colour instead of whatever
// is behind the window (top-level JUI windows have no redirection bitmap).
JgeStatus jge_win32_surface_backdrop(JgeSurface *base, uint32_t rgba) {
    if (!base)
        return JGE_INVALID_ARGUMENT;
    auto &surface = static_cast<jge::d3d11::Surface &>(*base);
    auto &device = *static_cast<jge::d3d11::Device *>(surface.device);
    if (jge::d3d11::status(device) != JGE_OK)
        return JGE_DEVICE_LOST;
    auto *surfaces = jge::d3d11::factory(device);
    if (!surfaces)
        return JGE_PLATFORM_ERROR;
    Microsoft::WRL::ComPtr<IDCompositionSurface> pixel;
    auto result = surfaces->CreateSurface(1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_IGNORE, &pixel);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    POINT offset{};
    if (SUCCEEDED(result))
        result = pixel->BeginDraw(nullptr, IID_PPV_ARGS(&texture), &offset);
    if (FAILED(result))
        return jge::d3d11::fromResult(result, device.native.Get());
    // Copy from an immutable 1x1 texture: the composition surface may be a
    // region of a larger atlas, so only that pixel is written.
    const uint32_t bgra = (rgba >> 8 & 255) | (rgba >> 16 & 255) << 8 | (rgba >> 24 & 255) << 16 | 0xff000000u;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = desc.Height = desc.MipLevels = desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data{&bgra, sizeof(bgra), sizeof(bgra)};
    Microsoft::WRL::ComPtr<ID3D11Texture2D> colour;
    result = device.native->CreateTexture2D(&desc, &data, &colour);
    if (SUCCEEDED(result))
        device.context->CopySubresourceRegion(texture.Get(), 0, UINT(offset.x), UINT(offset.y), 0, colour.Get(), 0, nullptr);
    texture.Reset();
    const auto ended = pixel->EndDraw();
    if (FAILED(result) || FAILED(ended))
        return jge::d3d11::fromResult(FAILED(result) ? result : ended, device.native.Get());
    return jge::d3d11::composition::backdrop(surface.window, pixel.Get());
}
