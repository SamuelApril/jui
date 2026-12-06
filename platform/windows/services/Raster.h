#pragma once
#include <jui.h>
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace jui::windows {
struct RasterApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~RasterApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    bool available() const { return SUCCEEDED(result) || result == RPC_E_CHANGED_MODE; }
};

// The frame borrows the encoded bytes through its WIC stream.
struct RasterFrame {
    Microsoft::WRL::ComPtr<IWICStream> stream;
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    uint32_t width = 0, height = 0;
    JgeStatus open(IWICImagingFactory &, const void *bytes, uint32_t count);
    JgeStatus copy(IWICImagingFactory &, uint32_t width, uint32_t height,
                   uint8_t *dest, uint32_t stride, uint32_t capacity) const;
};
}
