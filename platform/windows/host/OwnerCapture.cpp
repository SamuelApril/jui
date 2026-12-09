#include "OwnerCapture.h"
#include <algorithm>
#include <atomic>
#include <d3d11.h>
#include <dwmapi.h>
#include <roapi.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/wrappers/corewrappers.h>
#include <windows.foundation.h>
#include <windows.graphics.capture.h>
#include <windows.graphics.directx.direct3d11.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <Windows.Graphics.Capture.Interop.h>

// Windows Graphics Capture through the raw WinRT ABI (Windows SDK and WRL
// only): GraphicsCaptureItem for the owner HWND, a free-threaded frame pool
// on JUI's D3D11 device, and a session without cursor or the yellow capture
// border. See learn.microsoft.com "Screen capture" (Windows.Graphics.Capture).

namespace wgc = ABI::Windows::Graphics::Capture;
namespace wd3d = ABI::Windows::Graphics::DirectX::Direct3D11;
namespace wf = ABI::Windows::Foundation;
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HStringReference;

namespace jui {
struct OwnerCapture::State {
    HWND owner = nullptr;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<wd3d::IDirect3DDevice> winrtDevice;
    ComPtr<wgc::IGraphicsCaptureItem> item;
    ComPtr<wgc::IDirect3D11CaptureFramePool> pool;
    ComPtr<wgc::IGraphicsCaptureSession> session;
    EventRegistrationToken arrived{};
    ComPtr<ID3D11Texture2D> latest;      // Most recent owner frame.
    ComPtr<wgc::IDirect3D11CaptureFrame> holding;  // Keeps latest's buffer.
    ABI::Windows::Graphics::SizeInt32 size{};
    std::atomic<bool> posted{false};
};

namespace {
template <class T>
HRESULT factory(const wchar_t *name, ComPtr<T> &out) {
    return RoGetActivationFactory(HStringReference(name).Get(), IID_PPV_ARGS(&out));
}
}

std::unique_ptr<OwnerCapture> OwnerCapture::start(HWND owner, HWND glass, UINT message, JgeDevice *device) noexcept {
    try {
        JgeD3D11Interop native{sizeof(native), JGE_ABI_VERSION};
        if (!owner || jge_d3d11_interop(device, &native) != JGE_OK || !native.device) return nullptr;
        auto capture = std::unique_ptr<OwnerCapture>(new OwnerCapture);
        auto &s = *(capture->state = std::make_unique<State>());
        s.owner = owner;
        s.device = native.device;
        s.context = native.context;
        // The frame pool allocates on its own thread while this thread draws.
        if (ComPtr<ID3D10Multithread> guard; SUCCEEDED(s.device.As(&guard))) guard->SetMultithreadProtected(TRUE);

        ComPtr<IGraphicsCaptureItemInterop> items;
        if (FAILED(factory(RuntimeClass_Windows_Graphics_Capture_GraphicsCaptureItem, items)) ||
            FAILED(items->CreateForWindow(owner, IID_PPV_ARGS(&s.item))) || FAILED(s.item->get_Size(&s.size)))
            return nullptr;
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IInspectable> inspectable;
        if (FAILED(s.device.As(&dxgi)) || FAILED(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), &inspectable)) ||
            FAILED(inspectable.As(&s.winrtDevice)))
            return nullptr;
        ComPtr<wgc::IDirect3D11CaptureFramePoolStatics2> pools;
        if (FAILED(factory(RuntimeClass_Windows_Graphics_Capture_Direct3D11CaptureFramePool, pools)) ||
            FAILED(pools->CreateFreeThreaded(s.winrtDevice.Get(),
                ABI::Windows::Graphics::DirectX::DirectXPixelFormat_B8G8R8A8UIntNormalized, 2, s.size, &s.pool)))
            return nullptr;
        // Frames arrive on the pool's thread: only wake the glass window, once
        // until it has painted.
        auto *flag = &s.posted;
        // The pool raises the event on its own thread, so the delegate is agile.
        using Arrived = wf::ITypedEventHandler<wgc::Direct3D11CaptureFramePool *, IInspectable *>;
        const auto handler = Callback<Microsoft::WRL::Implements<
            Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, Arrived, Microsoft::WRL::FtmBase>>(
            [glass, message, flag](wgc::IDirect3D11CaptureFramePool *, IInspectable *) -> HRESULT {
                if (!flag->exchange(true)) PostMessageW(glass, message, 0, 0);
                return S_OK;
            });
        if (HRESULT hr = s.pool->add_FrameArrived(handler.Get(), &s.arrived); FAILED(hr))
            return nullptr;
        if (HRESULT hr = s.pool->CreateCaptureSession(s.item.Get(), &s.session); FAILED(hr))
            return nullptr;
        if (ComPtr<wgc::IGraphicsCaptureSession2> cursor; SUCCEEDED(s.session.As(&cursor)))
            cursor->put_IsCursorCaptureEnabled(false);
        if (ComPtr<wgc::IGraphicsCaptureSession3> border; SUCCEEDED(s.session.As(&border)))
            border->put_IsBorderRequired(false);
        if (HRESULT hr = s.session->StartCapture(); FAILED(hr)) return nullptr;
        return capture;
    } catch (...) {
        return nullptr;
    }
}

OwnerCapture::~OwnerCapture() {
    if (!state) return;
    if (state->pool) state->pool->remove_FrameArrived(state->arrived);
    for (IUnknown *closable : {static_cast<IUnknown *>(state->session.Get()), static_cast<IUnknown *>(state->pool.Get())})
        if (ComPtr<wf::IClosable> close; closable && SUCCEEDED(closable->QueryInterface(IID_PPV_ARGS(&close)))) close->Close();
}

void OwnerCapture::frameHandled() noexcept { state->posted = false; }

bool OwnerCapture::copyUnder(HWND glass, JgeTexture *target) noexcept {
    auto &s = *state;
    // Keep only the newest frame; older ones return to the pool.
    for (ComPtr<wgc::IDirect3D11CaptureFrame> frame; SUCCEEDED(s.pool->TryGetNextFrame(&frame)) && frame; frame.Reset()) {
        ComPtr<wd3d::IDirect3DSurface> surface;
        ComPtr<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess> access;
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(frame->get_Surface(&surface)) || FAILED(surface.As(&access)) ||
            FAILED(access->GetInterface(IID_PPV_ARGS(&texture))))
            continue;
        ABI::Windows::Graphics::SizeInt32 content{};
        frame->get_ContentSize(&content);
        if (content.Width != s.size.Width || content.Height != s.size.Height) {
            // The owner resized: reallocate the buffers at its new size.
            s.size = content;
            s.pool->Recreate(s.winrtDevice.Get(), ABI::Windows::Graphics::DirectX::DirectXPixelFormat_B8G8R8A8UIntNormalized,
                             2, s.size);
        }
        s.latest = texture;
        s.holding = frame;
    }
    if (!s.latest) return false;
    JgeD3D11TextureInterop out{sizeof(out), JGE_ABI_VERSION};
    if (jge_d3d11_texture_interop(target, &out) != JGE_OK || !out.texture) return false;
    // The captured frame covers the owner's visible bounds (DWM's extended
    // frame bounds); the glass window's client area is somewhere inside it.
    RECT frame{}, client{};
    POINT origin{};
    if (FAILED(DwmGetWindowAttribute(s.owner, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) ||
        !GetClientRect(glass, &client) || !ClientToScreen(glass, &origin))
        return false;
    D3D11_TEXTURE2D_DESC source{}, destination{};
    s.latest->GetDesc(&source);
    out.texture->GetDesc(&destination);
    if (out.target_view) {
        const float clear[4]{};
        s.context->ClearRenderTargetView(out.target_view, clear);
    }
    const LONG left = origin.x - frame.left, top = origin.y - frame.top;
    const LONG x0 = std::max(0L, left), y0 = std::max(0L, top);
    const LONG x1 = std::min({LONG(source.Width), LONG(s.size.Width), left + LONG(destination.Width)});
    const LONG y1 = std::min({LONG(source.Height), LONG(s.size.Height), top + LONG(destination.Height)});
    if (x1 <= x0 || y1 <= y0) return true;
    const D3D11_BOX box{UINT(x0), UINT(y0), 0, UINT(x1), UINT(y1), 1};
    s.context->CopySubresourceRegion(out.texture, 0, UINT(x0 - left), UINT(y0 - top), 0, s.latest.Get(), 0, &box);
    return true;
}
}
