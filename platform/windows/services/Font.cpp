#include <jui.h>
#include <windows.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cmath>
#include <string>

namespace {
using Microsoft::WRL::ComPtr;

bool wide(const char *utf8, std::wstring &out) {
    if (!utf8 || !*utf8) return true;
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, nullptr, 0);
    if (count < 1 || count > 32768) return false;
    out.resize(size_t(count));
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, out.data(), count)) return false;
    out.pop_back();
    return true;
}

HRESULT fileFace(IDWriteFactory &factory, const wchar_t *path, IDWriteFontFace **face) {
    ComPtr<IDWriteFontFile> file;
    auto result = factory.CreateFontFileReference(path, nullptr, &file);
    if (FAILED(result)) return result;
    BOOL supported = FALSE;
    DWRITE_FONT_FILE_TYPE fileType{};
    DWRITE_FONT_FACE_TYPE faceType{};
    UINT32 faces = 0;
    result = file->Analyze(&supported, &fileType, &faceType, &faces);
    if (FAILED(result)) return result;
    if (!supported || !faces) return DWRITE_E_FILEFORMAT;
    const auto source = file.Get();
    return factory.CreateFontFace(faceType, 1, &source, 0, DWRITE_FONT_SIMULATIONS_NONE, face);
}

HRESULT familyFace(IDWriteFactory &factory, const wchar_t *name, IDWriteFontFace **face) {
    ComPtr<IDWriteFontCollection> system;
    auto result = factory.GetSystemFontCollection(&system);
    if (FAILED(result)) return result;
    UINT32 index = 0;
    BOOL found = FALSE;
    result = system->FindFamilyName(name, &index, &found);
    if (FAILED(result)) return result;
    if (!found) return DWRITE_E_NOFONT;
    ComPtr<IDWriteFontFamily> family;
    result = system->GetFontFamily(index, &family);
    if (FAILED(result)) return result;
    ComPtr<IDWriteFont> font;
    result = family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, &font);
    return FAILED(result) ? result : font->CreateFontFace(face);
}
}

int jui_font_metrics(const JuiFontDesc *desc, JuiFontMetrics *out) {
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION || !out ||
        !std::isfinite(desc->em_size) || desc->em_size <= 0 || desc->scalar > 0x10ffff ||
        (desc->scalar >= 0xd800 && desc->scalar <= 0xdfff)) return JUI_INVALID_VIEW;
    try {
        std::wstring file, family;
        if (!wide(desc->file, file) || !wide(desc->family, family) || (file.empty() && family.empty()))
            return JUI_INVALID_VIEW;
        ComPtr<IDWriteFactory> factory;
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown **>(factory.GetAddressOf())))) return JUI_PLATFORM_ERROR;
        ComPtr<IDWriteFontFace> face;
        auto result = file.empty() ? DWRITE_E_NOFONT : fileFace(*factory.Get(), file.c_str(), &face);
        if (FAILED(result) && !family.empty()) result = familyFace(*factory.Get(), family.c_str(), &face);
        if (FAILED(result)) return JUI_PLATFORM_ERROR;
        DWRITE_FONT_METRICS metrics{};
        face->GetMetrics(&metrics);
        UINT16 glyph = 0;
        if (!metrics.designUnitsPerEm || FAILED(face->GetGlyphIndices(&desc->scalar, 1, &glyph)))
            return JUI_PLATFORM_ERROR;
        if (!glyph) return JUI_INVALID_VIEW;
        DWRITE_GLYPH_METRICS box{};
        if (FAILED(face->GetDesignGlyphMetrics(&glyph, 1, &box))) return JUI_PLATFORM_ERROR;
        // Convert all four measurements with the same design-units scale.
        const float scale = desc->em_size / metrics.designUnitsPerEm;
        const JuiFontMetrics measured{scale * box.advanceWidth, scale * metrics.ascent,
            scale * metrics.descent, scale * metrics.lineGap};
        if (!std::isfinite(measured.advance + measured.ascent + measured.descent + measured.line_gap))
            return JUI_INVALID_VIEW;
        *out = measured;
        return JUI_OK;
    } catch (...) { return JUI_PLATFORM_ERROR; }
}
