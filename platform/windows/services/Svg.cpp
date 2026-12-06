// SVG rasterization through the system renderer.
//
// Direct2D draws an ID2D1SvgDocument into a WIC bitmap render target on the
// calling thread; the pixels are copied out as premultiplied BGRA8. The
// factories live for the call. A tint replaces each pixel's color and keeps its coverage, which
// recolors monochrome line icons without editing their markup.
#include <jui.h>
#include "SvgStyle.h"
#include <d2d1_3.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace {
constexpr uint32_t sizeLimit = 1024;
constexpr size_t markupLimit = 1u << 20;

// Factories live for one call, like Raster.cpp and ImageDecode.cpp. A
// thread_local cache was released by the thread-exit destructor after the
// host had already uninitialized COM (Qt does at shutdown), which crashed
// the process on exit. Icons rasterize once per size and are then reused,
// so creating the factories per call costs nothing on any hot path.
struct Factories {
    ComPtr<ID2D1Factory1> d2d;
    ComPtr<IWICImagingFactory> wic;
    bool ready() {
        return SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf())) &&
            SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    }
};

void tint(uint8_t *pixels, size_t count, uint32_t rgba) {
    const uint32_t r = rgba >> 24, g = (rgba >> 16) & 255, b = (rgba >> 8) & 255, a = rgba & 255;
    for (size_t i = 0; i < count; ++i, pixels += 4) {
        // Coverage is the rendered alpha; scale it by the tint alpha, then
        // premultiply the tint color by the result.
        const uint32_t coverage = pixels[3] * a / 255;
        pixels[0] = uint8_t(b * coverage / 255);
        pixels[1] = uint8_t(g * coverage / 255);
        pixels[2] = uint8_t(r * coverage / 255);
        pixels[3] = uint8_t(coverage);
    }
}
// Icons declare a fixed size (`width="24" height="24"`). Direct2D honours
// it instead of scaling to the requested bitmap, so a 24-unit icon drawn at
// 16 px kept only its top-left two thirds. Give the root a viewBox (from
// the fixed size when it has none) and make it fill the viewport, so the
// whole drawing scales to width x height.
void fitToViewport(ID2D1SvgDocument *document) {
    ComPtr<ID2D1SvgElement> root;
    document->GetRoot(&root);
    if (!root) return;
    D2D1_SVG_VIEWBOX box{};
    const bool hasBox = SUCCEEDED(root->GetAttributeValue(L"viewBox", D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX, &box,
        sizeof(box))) && box.width > 0 && box.height > 0;
    if (!hasBox) {
        D2D1_SVG_LENGTH w{}, h{};
        if (FAILED(root->GetAttributeValue(L"width", &w)) || FAILED(root->GetAttributeValue(L"height", &h)) ||
            w.units != D2D1_SVG_LENGTH_UNITS_NUMBER || h.units != D2D1_SVG_LENGTH_UNITS_NUMBER ||
            w.value <= 0 || h.value <= 0) return; // No intrinsic size: Direct2D already fills the viewport.
        box = {0, 0, w.value, h.value};
        root->SetAttributeValue(L"viewBox", D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX, &box, sizeof(box));
    }
    const D2D1_SVG_LENGTH full{100, D2D1_SVG_LENGTH_UNITS_PERCENTAGE};
    root->SetAttributeValue(L"width", full);
    root->SetAttributeValue(L"height", full);
}
} // namespace

JgeStatus jui_svg_rasterize(const char *svg, size_t bytes, uint32_t width, uint32_t height,
                            uint32_t tint_rgba, void *bgra, size_t capacity) {
    if (!svg || !bytes || bytes > markupLimit || !width || !height || width > sizeLimit || height > sizeLimit ||
        !bgra || capacity < size_t(width) * height * 4)
        return JGE_INVALID_ARGUMENT;
    Factories factories;
    if (!factories.ready()) return JGE_PLATFORM_ERROR;
    ComPtr<IWICBitmap> bitmap;
    if (FAILED(factories.wic->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap)))
        return JGE_OUT_OF_MEMORY;
    const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    ComPtr<ID2D1RenderTarget> target;
    if (FAILED(factories.d2d->CreateWicBitmapRenderTarget(bitmap.Get(), properties, &target))) return JGE_PLATFORM_ERROR;
    ComPtr<ID2D1DeviceContext5> context;
    if (FAILED(target.As(&context))) return JGE_UNSUPPORTED; // SVG needs Windows 10 1703+
    // Direct2D ignores <style>; apply the sheet as attributes first. Markup
    // without a sheet is streamed as-is with no copy.
    const auto styled = jui::detail::inlineSvgStyles({svg, bytes});
    if (!styled.empty()) { svg = styled.data(); bytes = styled.size(); }
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE *>(svg), UINT(bytes)));
    if (!stream) return JGE_OUT_OF_MEMORY;
    ComPtr<ID2D1SvgDocument> document;
    if (FAILED(context->CreateSvgDocument(stream.Get(), D2D1::SizeF(float(width), float(height)), &document)))
        return JGE_INVALID_ARGUMENT;
    fitToViewport(document.Get());
    context->BeginDraw();
    context->Clear(D2D1::ColorF(0, 0, 0, 0));
    context->DrawSvgDocument(document.Get());
    if (FAILED(context->EndDraw())) return JGE_PLATFORM_ERROR;
    const UINT stride = width * 4;
    if (FAILED(bitmap->CopyPixels(nullptr, stride, UINT(size_t(stride) * height), static_cast<BYTE *>(bgra))))
        return JGE_PLATFORM_ERROR;
    if (tint_rgba & 255) tint(static_cast<uint8_t *>(bgra), size_t(width) * height, tint_rgba);
    return JGE_OK;
}
