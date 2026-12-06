#include <jui.h>
#include <windows.h>
#include <icu.h>
#include <cstring>

namespace {
template<class Function>
Function symbol(HMODULE module, const char *name) noexcept {
    const auto address = GetProcAddress(module, name);
    Function function = nullptr;
    static_assert(sizeof(function) == sizeof(address));
    std::memcpy(&function, &address, sizeof(function));
    return function;
}

struct BreakApi {
    decltype(&u_charType) category = nullptr;
    decltype(&u_isUWhiteSpace) space = nullptr;
    decltype(&ubrk_open) open = nullptr;
    decltype(&ubrk_close) close = nullptr;
    decltype(&ubrk_setText) reset = nullptr;
    decltype(&ubrk_setUText) set = nullptr;
    decltype(&ubrk_preceding) previous = nullptr;
    decltype(&ubrk_following) next = nullptr;
    decltype(&utext_openUTF8) utf8 = nullptr;
    decltype(&utext_close) closeText = nullptr;

    explicit BreakApi() noexcept {
        // Use only OS-supplied ICU. Windows 10 before 1903 exposes these
        // common-library entry points in icuuc.dll (SDK icucommon.h).
        auto library = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library) library = LoadLibraryExW(L"icuuc.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (library) {
            category = symbol<decltype(category)>(library, "u_charType");
            space = symbol<decltype(space)>(library, "u_isUWhiteSpace");
            open = symbol<decltype(open)>(library, "ubrk_open");
            close = symbol<decltype(close)>(library, "ubrk_close");
            reset = symbol<decltype(reset)>(library, "ubrk_setText");
            set = symbol<decltype(set)>(library, "ubrk_setUText");
            previous = symbol<decltype(previous)>(library, "ubrk_preceding");
            next = symbol<decltype(next)>(library, "ubrk_following");
            utf8 = symbol<decltype(utf8)>(library, "utext_openUTF8");
            closeText = symbol<decltype(closeText)>(library, "utext_close");
            if (open && close && reset && set && previous && next && utf8 && closeText) return;
            space = nullptr;
            category = nullptr;
            FreeLibrary(library);
        }
        open = nullptr;
    }
};

const BreakApi &unicodeApi() { static const BreakApi api; return api; }
constexpr UChar empty = 0;

struct Iterator {
    const BreakApi &api;
    UBreakIterator *value = nullptr;

    ~Iterator() { if (value) api.close(value); }
    bool prepare() noexcept {
        if (!value) {
            UErrorCode status = U_ZERO_ERROR;
            value = api.open(UBRK_CHARACTER, "root", &empty, 0, &status);
        }
        return value != nullptr;
    }
    void detach() noexcept {
        // The break iterator shallow-clones UText. Release its reference to
        // caller memory before this function returns, even on lookup failure.
        UErrorCode status = U_ZERO_ERROR;
        api.reset(value, &empty, 0, &status);
        if (U_FAILURE(status)) {
            api.close(value);
            value = nullptr;
        }
    }
};
}

unsigned jui_text_category(uint32_t scalar) {
    if (scalar < 128) {
        if ((scalar >= 'a' && scalar <= 'z') || (scalar >= 'A' && scalar <= 'Z')) return JUI_TEXT_LETTER;
        return scalar >= '0' && scalar <= '9' ? JUI_TEXT_NUMBER : JUI_TEXT_OTHER;
    }
    if (scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff)) return JUI_TEXT_OTHER;
    const auto classify = unicodeApi().category;
    if (!classify) return JUI_TEXT_OTHER;
    const auto mask = U_MASK(classify(UChar32(scalar)));
    if (mask & U_GC_L_MASK) return JUI_TEXT_LETTER;
    if (mask & U_GC_N_MASK) return JUI_TEXT_NUMBER;
    return mask & U_GC_M_MASK ? JUI_TEXT_MARK : JUI_TEXT_OTHER;
}

namespace {
bool unicodeSpace(uint32_t scalar) {
    if (scalar < 128) return scalar == ' ' || (scalar >= '\t' && scalar <= '\r');
    if (scalar > 0x10ffff) return false;
    const auto classify = unicodeApi().space;
    return classify && classify(UChar32(scalar));
}
bool spaceAt(const char *text, size_t bytes, size_t at) {
    const auto lead = static_cast<unsigned char>(text[at]);
    if (lead < 128) return unicodeSpace(lead);
    size_t width = lead < 0xc2 ? 0 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : lead < 0xf5 ? 4 : 0;
    if (!width || width > bytes - at) return false;
    auto scalar = std::uint32_t(lead) & (0x7fu >> width);
    for (size_t i = 1; i < width; ++i) {
        const auto byte = static_cast<unsigned char>(text[at+i]);
        if ((byte & 0xc0u) != 0x80u) return false;
        scalar = (scalar << 6) | (byte & 0x3fu);
    }
    const auto minimum = width == 2 ? 0x80u : width == 3 ? 0x800u : 0x10000u;
    return scalar >= minimum && unicodeSpace(scalar);
}
}

size_t jui_text_trim(const char *utf8, size_t bytes, size_t *offset) {
    size_t first = 0, end = utf8 ? bytes : 0;
    while (first < end && spaceAt(utf8, end, first)) {
        const auto lead = uint8_t(utf8[first]);
        first += lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
    }
    while (end > first) {
        auto previous = end - 1;
        // Scan back at most one scalar. A stray continuation cannot join
        // whitespace and change the location of retained bytes.
        while (previous > first && end - previous < 4 && (uint8_t(utf8[previous]) & 0xc0u) == 0x80u) --previous;
        const auto lead = uint8_t(utf8[previous]);
        const auto width = lead < 0x80 ? 1u : lead < 0xe0 ? 2u : lead < 0xf0 ? 3u : 4u;
        if (width != end - previous || !spaceAt(utf8, end, previous)) break;
        end = previous;
    }
    if (offset) *offset = first;
    return end - first;
}

int jui_text_grapheme(const char *utf8, size_t bytes, size_t from, bool forward, size_t *boundary) {
    if (!boundary || from > bytes || bytes > INT32_MAX || (!utf8 && bytes)) return JUI_INVALID_VIEW;
    if (forward ? from == bytes : from == 0) {
        *boundary = from;
        return JUI_OK;
    }
    // Adjacent ASCII scalars break except CRLF. Non-ASCII neighbors may
    // attach to ASCII (combining marks or prepend characters).
    const auto ascii = [&](size_t index) { return uint8_t(utf8[index]) < 0x80; };
    if (forward && ascii(from) && (from + 1 == bytes || ascii(from + 1))) {
        *boundary = from + ((utf8[from] == '\r' && from + 1 < bytes && utf8[from + 1] == '\n') ? 2 : 1);
        return JUI_OK;
    }
    if (!forward && ascii(from - 1) && (from == 1 || ascii(from - 2)) &&
        (from == bytes || ascii(from))) {
        *boundary = from - ((utf8[from - 1] == '\n' && from > 1 && utf8[from - 2] == '\r') ? 2 : 1);
        return JUI_OK;
    }
    const auto &api = unicodeApi();
    if (!api.open) return JUI_PLATFORM_ERROR;
    thread_local Iterator iterator{api};
    if (!iterator.prepare()) return JUI_PLATFORM_ERROR;
    UText text = UTEXT_INITIALIZER;
    UErrorCode status = U_ZERO_ERROR;
    api.utf8(&text, utf8, int64_t(bytes), &status);
    if (U_SUCCESS(status)) api.set(iterator.value, &text, &status);
    const auto result = U_SUCCESS(status) ? (forward ? api.next : api.previous)(iterator.value, int32_t(from)) : UBRK_DONE;
    iterator.detach();
    api.closeText(&text);
    if (U_FAILURE(status)) return JUI_PLATFORM_ERROR;
    *boundary = result == UBRK_DONE ? (forward ? bytes : 0) : size_t(result);
    return JUI_OK;
}
