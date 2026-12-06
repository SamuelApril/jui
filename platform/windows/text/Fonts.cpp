#include "Text.h"
#include <array>
#include <cstring>
#include <cwchar>
#include <memory>

namespace jui::text {
IDWriteFactory4 *factory() noexcept {
    static const auto instance = [] {
        ComPtr<IDWriteFactory4> value;
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory4),
            reinterpret_cast<IUnknown **>(value.GetAddressOf()));
        return value;
    }();
    return instance.Get();
}

// Windows 11 ships Segoe UI Variable with optical-size families; earlier
// systems have Segoe UI. Resolve once per size class against the system
// collection so a missing family never falls through to another face.
const wchar_t *uiFamily(float em) noexcept {
    static constexpr const wchar_t *variable[] = {L"Segoe UI Variable Small", L"Segoe UI Variable Text",
                                                  L"Segoe UI Variable Display"};
    // Checked once, thread-safely, against the system collection.
    static const auto present = [] {
        std::array<bool, 3> found{};
        ComPtr<IDWriteFontCollection> collection;
        if (!factory() || FAILED(static_cast<IDWriteFactory *>(factory())->GetSystemFontCollection(&collection)))
            return found;
        for (size_t i = 0; i < found.size(); ++i) {
            BOOL exists = FALSE;
            UINT32 index = 0;
            found[i] = SUCCEEDED(collection->FindFamilyName(variable[i], &index, &exists)) && exists;
        }
        return found;
    }();
    const size_t size = em < 12 ? 0 : em < 20 ? 1 : 2;
    return present[size] ? variable[size] : L"Segoe UI";
}

bool wide(const char *utf8, size_t bytes, std::wstring &result) {
    result.clear();
    if (!bytes) return true;
    if (!utf8 || bytes > INT_MAX) return false;
    const int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, int(bytes), nullptr, 0);
    if (!units) return false;
    result.resize(size_t(units));
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, int(bytes), result.data(), units) == units;
}

// Empty family names select the first family in an explicit file collection.
// This also supports custom fonts whose registered name differs from the path.
static HRESULT firstFamily(IDWriteFontCollection *collection, std::wstring &name) {
    ComPtr<IDWriteFontFamily> family;
    auto result = collection->GetFontFamily(0, &family);
    ComPtr<IDWriteLocalizedStrings> names;
    if (SUCCEEDED(result)) result = family->GetFamilyNames(&names);
    UINT32 units = 0;
    if (SUCCEEDED(result)) result = names->GetStringLength(0, &units);
    if (FAILED(result)) return result;
    name.resize(size_t(units) + 1);
    result = names->GetString(0, name.data(), units + 1);
    name.resize(units);
    return result;
}
}

using namespace jui::text;

JgeStatus jui_text_fonts_create(const char *const *paths, size_t count, JuiTextFonts **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!paths || !count || count > UINT32_MAX) return JGE_INVALID_ARGUMENT;
    auto *dw = factory();
    if (!dw) return JGE_PLATFORM_ERROR;
    try {
        auto fonts = std::make_unique<JuiTextFonts>();
        ComPtr<IDWriteFontSetBuilder> builder;
        auto result = dw->CreateFontSetBuilder(&builder);
        if (FAILED(result)) return status(result);
        // Add face references from each local file. This also supports TTC
        // files and uses the factory available on the Windows 10 baseline.
        std::wstring path;
        for (size_t i = 0; i < count; ++i) {
            if (!paths[i] || !wide(paths[i], std::strlen(paths[i]), path) || path.empty()) return JGE_INVALID_ARGUMENT;
            ComPtr<IDWriteFontFile> file;
            result = dw->CreateFontFileReference(path.c_str(), nullptr, &file);
            if (FAILED(result)) return status(result);
            BOOL supported = FALSE;
            DWRITE_FONT_FILE_TYPE fileType{};
            DWRITE_FONT_FACE_TYPE faceType{};
            UINT32 faces = 0;
            result = file->Analyze(&supported, &fileType, &faceType, &faces);
            if (FAILED(result) || !supported) return FAILED(result) ? status(result) : JGE_UNSUPPORTED;
            for (UINT32 index = 0; index < faces; ++index) {
                ComPtr<IDWriteFontFaceReference> face;
                result = dw->CreateFontFaceReference(file.Get(), index, DWRITE_FONT_SIMULATIONS_NONE, &face);
                if (SUCCEEDED(result)) result = builder->AddFontFaceReference(face.Get());
                if (FAILED(result)) return status(result);
            }
        }
        ComPtr<IDWriteFontSet> set;
        result = builder->CreateFontSet(&set);
        if (SUCCEEDED(result)) result = dw->CreateFontCollectionFromFontSet(set.Get(), &fonts->collection);
        if (FAILED(result)) return status(result);
        *out = fonts.release();
        return JGE_OK;
    } catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
      catch (...) { return JGE_PLATFORM_ERROR; }
}

void jui_text_fonts_destroy(JuiTextFonts *fonts) { delete fonts; }

JgeStatus jui_text_format_create(const JuiTextFormatDesc *desc, JuiTextFormat **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION ||
        !positive(desc->em) || !desc->family || !desc->weight || desc->weight > 999) return JGE_INVALID_ARGUMENT;
    auto *dw = factory();
    if (!dw) return JGE_PLATFORM_ERROR;
    try {
        std::wstring family;
        if (!wide(desc->family, std::strlen(desc->family), family)) return JGE_INVALID_ARGUMENT;
        if (family == L"" JUI_SYSTEM_UI) family = uiFamily(desc->em);
        auto format = std::make_unique<JuiTextFormat>();
        ComPtr<IDWriteFontCollection> collection;
        BOOL found = FALSE;
        UINT32 index = 0;
        if (desc->fonts) {
            const auto custom = desc->fonts->collection.Get();
            if (family.empty()) {
                const auto result = firstFamily(custom, family);
                if (FAILED(result)) return status(result);
                collection = custom;
            } else if (SUCCEEDED(custom->FindFamilyName(family.c_str(), &index, &found)) && found) {
                collection = custom;
            }
        }
        if (!collection) {
            auto result = static_cast<IDWriteFactory *>(dw)->GetSystemFontCollection(&collection);
            if (FAILED(result)) return status(result);
            result = collection->FindFamilyName(family.c_str(), &index, &found);
            if (FAILED(result)) return status(result);
            if (!found) {
                // Preserve a usable code font when an installed preference
                // disappears. The layout still uses system Unicode fallback.
                family = L"Consolas";
                result = collection->FindFamilyName(family.c_str(), &index, &found);
                if (FAILED(result) || !found) return JGE_PLATFORM_ERROR;
            }
        }
        const auto weight = DWRITE_FONT_WEIGHT(desc->weight);
        const auto style = desc->flags & JUI_TEXT_ITALIC ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
        wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
        GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH);
        auto result = dw->CreateTextFormat(family.c_str(), collection.Get(), weight, style,
            DWRITE_FONT_STRETCH_NORMAL, desc->em, locale, &format->native);
        ComPtr<IDWriteFontFamily> group;
        if (SUCCEEDED(result)) result = collection->GetFontFamily(index, &group);
        ComPtr<IDWriteFont> font;
        if (SUCCEEDED(result)) result = group->GetFirstMatchingFont(weight, DWRITE_FONT_STRETCH_NORMAL, style, &font);
        ComPtr<IDWriteFontFace> face;
        if (SUCCEEDED(result)) result = font->CreateFontFace(&face);
        if (FAILED(result)) return status(result);
        DWRITE_FONT_METRICS metrics{};
        face->GetMetrics(&metrics);
        UINT32 space = ' ';
        UINT16 glyph = 0;
        DWRITE_GLYPH_METRICS advance{};
        result = face->GetGlyphIndices(&space, 1, &glyph);
        if (SUCCEEDED(result)) result = face->GetDesignGlyphMetrics(&glyph, 1, &advance);
        if (FAILED(result) || !metrics.designUnitsPerEm) return JGE_PLATFORM_ERROR;
        const auto scale = desc->em / metrics.designUnitsPerEm;
        format->metrics = {float(advance.advanceWidth) * scale, metrics.ascent * scale,
            metrics.descent * scale, metrics.lineGap * scale};
        format->primary = std::move(face);
        format->underline = (desc->flags & JUI_TEXT_UNDERLINE) != 0;
        // Explicitly select system fallback even for an app-private collection.
        ComPtr<IDWriteTextFormat1> extended;
        ComPtr<IDWriteFontFallback> fallback;
        if (SUCCEEDED(format->native.As(&extended)) && SUCCEEDED(dw->GetSystemFontFallback(&fallback)))
            extended->SetFontFallback(fallback.Get());
        *out = format.release();
        return JGE_OK;
    } catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
      catch (...) { return JGE_PLATFORM_ERROR; }
}

void jui_text_format_destroy(JuiTextFormat *format) { delete format; }

JgeStatus jui_text_format_metrics(const JuiTextFormat *format, JuiFontMetrics *out) {
    if (!format || !out) return JGE_INVALID_ARGUMENT;
    *out = format->metrics;
    return JGE_OK;
}

const JuiTextFace *jui_text_format_face(const JuiTextFormat *format) {
    return format ? reinterpret_cast<const JuiTextFace *>(format->primary.Get()) : nullptr;
}

const char *jui_text_ui_family(float em) {
    // UTF-8 copies of the resolved wide names; the set is fixed.
    const auto *name = jui::text::uiFamily(em);
    if (std::wcscmp(name, L"Segoe UI Variable Small") == 0) return "Segoe UI Variable Small";
    if (std::wcscmp(name, L"Segoe UI Variable Text") == 0) return "Segoe UI Variable Text";
    if (std::wcscmp(name, L"Segoe UI Variable Display") == 0) return "Segoe UI Variable Display";
    return "Segoe UI";
}
