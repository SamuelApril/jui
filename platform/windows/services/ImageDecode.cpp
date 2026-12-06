// jui::decodeImage: full-size image decoding for viewers.
//
// Rasters go through WIC (every installed Windows codec), are converted to
// premultiplied BGRA before scaling so transparent edges cannot fringe, and
// get their EXIF orientation applied. SVG documents are drawn by Direct2D on
// a short-lived WARP device context at their intrinsic size (width/height,
// else viewBox, else 300 x 150 as browsers do). Both are fitted into the same
// pixel budget. All work runs on the calling thread so viewers can decode on
// a worker and hand the bitmap to the UI thread; JUI uploads it for drawing.
#include <jui.h>
#include "SvgStyle.h"
#include <windows.h>
#include <d2d1_3.h>
#include <d3d11.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <new>

namespace jui {
namespace {
using Microsoft::WRL::ComPtr;
constexpr uint32_t pixelLimit = 16 * 1024 * 1024 / 4, edgeLimit = 8192;
constexpr uint64_t svgByteLimit = 4 * 1024 * 1024;

DecodedImage failure(const char *message) {
    DecodedImage result;
    result.error = message;
    return result;
}
bool stopped(const std::atomic<bool> *cancelled) {
    return cancelled && cancelled->load(std::memory_order_relaxed);
}

struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

// Fits the pixel extent into the budget; false for empty or absurd sizes.
bool fit(DecodedImage &image,uint32_t maxEdge) {
    constexpr uint32_t maxLogicalSide = uint32_t(INT32_MAX) / 32;
    if (!image.width || !image.height || image.width > maxLogicalSide || image.height > maxLogicalSide) return false;
    const auto pixels = double(image.width) * image.height;
    const auto scale = std::min({1., std::sqrt(pixelLimit / pixels), double(std::clamp(maxEdge,1u,edgeLimit)) / std::max(image.width, image.height)});
    image.pixelWidth = std::max(1u, uint32_t(image.width * scale));
    image.pixelHeight = std::max(1u, uint32_t(image.height * scale));
    return true;
}

const char *formatName(REFGUID id) {
    if (id == GUID_ContainerFormatPng) return "PNG";
    if (id == GUID_ContainerFormatJpeg) return "JPEG";
    if (id == GUID_ContainerFormatGif) return "GIF";
    if (id == GUID_ContainerFormatBmp) return "BMP";
    if (id == GUID_ContainerFormatIco) return "ICO";
    if (id == GUID_ContainerFormatTiff) return "TIFF";
    if (id == GUID_ContainerFormatWebp) return "WebP";
    if (id == GUID_ContainerFormatHeif) return "HEIF";
    return "Image";
}

// EXIF orientation 1-8 from the usual JPEG, TIFF and PNG locations.
unsigned orientation(IWICBitmapFrameDecode *frame) {
    ComPtr<IWICMetadataQueryReader> properties;
    if (FAILED(frame->GetMetadataQueryReader(&properties))) return 1;
    for (const auto *path : {L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}", L"/eXIf/ifd/{ushort=274}"}) {
        PROPVARIANT value{};
        const auto found = properties->GetMetadataByName(path, &value);
        const auto result = SUCCEEDED(found) && value.vt == VT_UI2 ? unsigned(value.uiVal) : 0;
        PropVariantClear(&value);
        if (result >= 1 && result <= 8) return result;
    }
    return 1;
}

DecodedImage raster(IStream *stream,const std::atomic<bool> *cancelled,uint32_t maxEdge) {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)))
        return failure("No Windows codec could open this image");
    if (FAILED(decoder->GetFrame(0, &frame))) return failure("Cannot read the first image frame");
    GUID format{};
    decoder->GetContainerFormat(&format);
    DecodedImage result;
    result.format = formatName(format);
    if (FAILED(frame->GetSize(&result.width, &result.height)) || !fit(result,maxEdge))
        return failure("Image dimensions exceed the preview limit");
    if (stopped(cancelled)) return {};

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
            WICBitmapPaletteTypeCustom)))
        return failure("Cannot convert the image to a preview bitmap");
    // Scale premultiplied colors so transparent RGB cannot fringe a preview.
    // Reduce the pixel extent before the EXIF rotation and reflection.
    IWICBitmapSource *source = converter.Get();
    ComPtr<IWICBitmapScaler> scaler;
    if (result.width != result.pixelWidth || result.height != result.pixelHeight) {
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(source, result.pixelWidth, result.pixelHeight, WICBitmapInterpolationModeFant)))
            return failure("Cannot scale the image preview");
        source = scaler.Get();
    }
    const auto exif = orientation(frame.Get());
    constexpr WICBitmapTransformOptions rotations[]{WICBitmapTransformRotate0, WICBitmapTransformRotate0,
        WICBitmapTransformRotate180, WICBitmapTransformRotate0, WICBitmapTransformRotate90, WICBitmapTransformRotate90,
        WICBitmapTransformRotate270, WICBitmapTransformRotate270};
    ComPtr<IWICBitmapFlipRotator> rotation, reflection;
    if (rotations[exif - 1] != WICBitmapTransformRotate0) {
        if (FAILED(factory->CreateBitmapFlipRotator(&rotation)) || FAILED(rotation->Initialize(source, rotations[exif - 1])))
            return failure("Cannot rotate the image preview");
        source = rotation.Get();
    }
    if (exif == 2 || exif == 4 || exif == 5 || exif == 7) {
        const auto flip = exif == 4 ? WICBitmapTransformFlipVertical : WICBitmapTransformFlipHorizontal;
        if (FAILED(factory->CreateBitmapFlipRotator(&reflection)) || FAILED(reflection->Initialize(source, flip)))
            return failure("Cannot mirror the image preview");
        source = reflection.Get();
    }
    if (exif >= 5) {
        std::swap(result.width, result.height);
        std::swap(result.pixelWidth, result.pixelHeight);
    }
    if (stopped(cancelled)) return {};
    const auto stride = result.pixelWidth * 4;
    const auto bytes = stride * result.pixelHeight;
    result.bgra.resize(bytes);
    if (FAILED(source->CopyPixels(nullptr, stride, bytes, result.bgra.data())))
        return failure("Cannot decode the image pixels");
    return result;
}

float axis(ID2D1SvgElement *root, const wchar_t *name) {
    D2D1_SVG_LENGTH length{};
    if (SUCCEEDED(root->GetAttributeValue(name, &length)) && length.units == D2D1_SVG_LENGTH_UNITS_NUMBER)
        return length.value;
    return 0;
}

DecodedImage svg(IStream *file,const std::atomic<bool> *cancelled,uint32_t maxEdge) {
    STATSTG stats{};
    if (FAILED(file->Stat(&stats, STATFLAG_NONAME)) || stats.cbSize.QuadPart > svgByteLimit)
        return failure("SVG source exceeds the 4 MiB preview limit");
    // Read the markup once so a <style> sheet can be applied (Direct2D
    // ignores it), then hand Direct2D a memory stream.
    std::string markup(size_t(stats.cbSize.QuadPart), '\0');
    ULONG read = 0;
    if (!markup.empty() && (FAILED(file->Read(markup.data(), ULONG(markup.size()), &read)) || read != markup.size()))
        return failure("Cannot read the SVG file");
    if (auto styled = detail::inlineSvgStyles(markup); !styled.empty()) markup = std::move(styled);
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE *>(markup.data()), UINT(markup.size())));
    if (!stream) return failure("Image preview ran out of memory");

    ComPtr<ID3D11Device> rasterDevice;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<ID2D1Device> device;
    ComPtr<ID2D1DeviceContext> base;
    ComPtr<ID2D1DeviceContext5> context;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
            D3D11_SDK_VERSION, &rasterDevice, nullptr, nullptr)) ||
        FAILED(rasterDevice.As(&dxgi)) || FAILED(D2D1CreateDevice(dxgi.Get(), nullptr, &device)) ||
        FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &base)) || FAILED(base.As(&context)))
        return failure("Windows SVG rasterization is unavailable");

    ComPtr<ID2D1SvgDocument> document;
    if (FAILED(context->CreateSvgDocument(stream.Get(), D2D1::SizeF(300, 150), &document)))
        return failure("Cannot parse this SVG");
    ComPtr<ID2D1SvgElement> root;
    document->GetRoot(&root);
    wchar_t tag[4]{};
    if (!root || FAILED(root->GetTagName(tag, 4)) || std::wcscmp(tag, L"svg") != 0)
        return failure("The document has no SVG root");
    float width = axis(root.Get(), L"width"), height = axis(root.Get(), L"height");
    D2D1_SVG_VIEWBOX box{};
    if (SUCCEEDED(root->GetAttributeValue(L"viewBox", D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX, &box, sizeof(box))) &&
        box.width > 0 && box.height > 0) {
        if (width <= 0) width = height > 0 ? height * box.width / box.height : box.width;
        if (height <= 0) height = width * box.height / box.width;
    }
    if (width <= 0) width = 300;
    if (height <= 0) height = 150;
    if (!std::isfinite(width) || !std::isfinite(height) || width >= INT32_MAX / 32.f || height >= INT32_MAX / 32.f)
        return failure("SVG dimensions exceed the preview limit");
    DecodedImage result;
    result.width = uint32_t(std::ceil(width));
    result.height = uint32_t(std::ceil(height));
    result.format = "SVG";
    if (!fit(result,maxEdge)) return failure("SVG dimensions exceed the preview limit");
    if (stopped(cancelled)) return {};

    const auto size = D2D1::SizeU(result.pixelWidth, result.pixelHeight);
    const auto format = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    const auto targetOptions = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, format, 96, 96);
    const auto readOptions = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, format, 96, 96);
    ComPtr<ID2D1Bitmap1> target, readback;
    if (FAILED(context->CreateBitmap(size, nullptr, 0, targetOptions, &target)) ||
        FAILED(context->CreateBitmap(size, nullptr, 0, readOptions, &readback)) ||
        FAILED(document->SetViewportSize(D2D1::SizeF(width, height))))
        return failure("Cannot allocate the SVG preview target");
    context->SetTarget(target.Get());
    context->SetDpi(96, 96);
    context->SetTransform(D2D1::Matrix3x2F::Scale(size.width / width, size.height / height));
    context->BeginDraw();
    context->Clear(D2D1::ColorF(0, 0.f));
    context->DrawSvgDocument(document.Get());
    const auto drawn = context->EndDraw();
    context->SetTarget(nullptr);
    if (FAILED(drawn) || FAILED(readback->CopyFromBitmap(nullptr, target.Get(), nullptr)))
        return failure("Cannot draw the SVG preview");
    if (stopped(cancelled)) return {};
    const auto stride = size.width * 4;
    result.bgra.resize(size_t(stride) * size.height);
    D2D1_MAPPED_RECT pixels{};
    if (FAILED(readback->Map(D2D1_MAP_OPTIONS_READ, &pixels))) return failure("Cannot read the SVG preview");
    for (uint32_t row = 0; row < size.height; ++row)
        std::memcpy(result.bgra.data() + size_t(row) * stride, pixels.bits + size_t(row) * pixels.pitch, stride);
    readback->Unmap();
    return result;
}
} // namespace

DecodedImage decodeImage(std::string_view path,const std::atomic<bool> *cancelled,uint32_t maxEdge) {
    if (stopped(cancelled)) return {};
    try {
        Apartment apartment;
        if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE)
            return failure("Cannot initialize Windows imaging");
        const auto wide = filesystem::widePath(path);
        ComPtr<IStream> stream;
        if (FAILED(SHCreateStreamOnFileEx(wide.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &stream)))
            return failure("Cannot open the image file");
        if (_wcsicmp(PathFindExtensionW(wide.c_str()), L".svg") == 0) return svg(stream.Get(),cancelled,maxEdge);
        return raster(stream.Get(),cancelled,maxEdge);
    } catch (const std::bad_alloc &) {
        return failure("Image preview ran out of memory");
    } catch (...) {
        return failure("Image preview could not be decoded");
    }
}
DecodedImage decodeImageBytes(std::string_view bytes,bool vector,const std::atomic<bool> *cancelled,
                              uint32_t maxEdge) {
    if (bytes.empty() || bytes.size()>UINT32_MAX || stopped(cancelled)) return {};
    try {
        Apartment apartment;
        if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE)
            return failure("Cannot initialize Windows imaging");
        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE *>(bytes.data()),UINT(bytes.size())));
        if (!stream) return failure("Image preview ran out of memory");
        return vector ? svg(stream.Get(),cancelled,maxEdge) : raster(stream.Get(),cancelled,maxEdge);
    } catch (const std::bad_alloc &) {
        return failure("Image preview ran out of memory");
    } catch (...) {
        return failure("Image preview could not be decoded");
    }
}
} // namespace jui
