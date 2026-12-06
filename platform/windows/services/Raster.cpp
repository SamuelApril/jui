#include "Raster.h"
#include <algorithm>

namespace jui::windows {
using Microsoft::WRL::ComPtr;

JgeStatus RasterFrame::open(IWICImagingFactory &factory, const void *bytes, uint32_t count) {
    if (FAILED(factory.CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(static_cast<BYTE *>(const_cast<void *>(bytes)), count)) ||
        FAILED(factory.CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame))) return JGE_INVALID_ARGUMENT;
    UINT wide = 0, high = 0;
    if (FAILED(frame->GetSize(&wide, &high)) || !wide || !high) return JGE_INVALID_ARGUMENT;
    width = wide;
    height = high;
    return JGE_OK;
}

JgeStatus RasterFrame::copy(IWICImagingFactory &factory, uint32_t wide, uint32_t high,
                            uint8_t *dest, uint32_t stride, uint32_t capacity) const {
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory.CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return JGE_PLATFORM_ERROR;
    // Scale premultiplied pixels so transparent edges do not pick up a matte.
    ComPtr<IWICBitmapScaler> scaler;
    IWICBitmapSource *source = converter.Get();
    if (wide != width || high != height) {
        if (FAILED(factory.CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(source, wide, high, WICBitmapInterpolationModeFant)))
            return JGE_PLATFORM_ERROR;
        source = scaler.Get();
    }
    return SUCCEEDED(source->CopyPixels(nullptr, stride, capacity, dest)) ? JGE_OK : JGE_PLATFORM_ERROR;
}
}

JgeStatus jui_raster_thumbnail(const JuiRasterThumbnail *desc, void *bgra, size_t capacity,
                               uint32_t *width, uint32_t *height) {
    constexpr size_t maxEncoded = 4 * 1024 * 1024;
    constexpr uint64_t maxSourcePixels = 16 * 1024 * 1024;
    constexpr uint32_t maxEdge = 1024;
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION ||
        !desc->bytes || !desc->byte_count || desc->byte_count > maxEncoded || !desc->source_edge_limit ||
        !desc->width || !desc->height || desc->width > maxEdge || desc->height > maxEdge ||
        !bgra || !width || !height) return JGE_INVALID_ARGUMENT;
    jui::windows::RasterApartment apartment;
    if (!apartment.available()) return JGE_PLATFORM_ERROR;
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return JGE_PLATFORM_ERROR;
    jui::windows::RasterFrame image;
    const auto opened = image.open(*factory.Get(), desc->bytes, uint32_t(desc->byte_count));
    if (opened != JGE_OK) return opened;
    if (std::max(image.width, image.height) > desc->source_edge_limit ||
        uint64_t(image.width) * image.height > maxSourcePixels) return JGE_LIMIT;
    uint32_t wide = desc->width, high = desc->height;
    if (!desc->stretch) {
        if (uint64_t(wide) * image.height > uint64_t(high) * image.width)
            wide = std::max(1u, uint32_t(uint64_t(high) * image.width / image.height));
        else
            high = std::max(1u, uint32_t(uint64_t(wide) * image.height / image.width));
    }
    const uint32_t stride = wide * 4, bytes = stride * high;
    if (capacity < bytes) return JGE_LIMIT;
    const auto copied = image.copy(*factory.Get(), wide, high, static_cast<uint8_t *>(bgra), stride, bytes);
    if (copied != JGE_OK) return copied;
    *width = wide;
    *height = high;
    return JGE_OK;
}
