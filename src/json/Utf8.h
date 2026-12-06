#pragma once
#include <jui.h>

namespace jui::json {
constexpr size_t defaultBytes = 8u * 1024u * 1024u;

inline size_t utf8Width(const char *text, const char *end) {
    const auto first = static_cast<uint8_t>(*text);
    if (first < 0x80) return 1;
    if (first < 0xc2 || first > 0xf4) return 0;
    const size_t width = first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
    if (size_t(end - text) < width) return 0;
    const auto next = static_cast<uint8_t>(text[1]);
    // Exclude overlong encodings, UTF-16 surrogates and values beyond U+10FFFF.
    if ((first == 0xe0 && next < 0xa0) || (first == 0xed && next > 0x9f) ||
        (first == 0xf0 && next < 0x90) || (first == 0xf4 && next > 0x8f)) return 0;
    for (size_t i = 1; i < width; ++i)
        if ((static_cast<uint8_t>(text[i]) & 0xc0) != 0x80) return 0;
    return width;
}

inline size_t encodeUtf8(uint32_t codepoint, char (&out)[4]) {
    if (codepoint < 0x80) {
        out[0] = char(codepoint);
        return 1;
    }
    const size_t width = codepoint < 0x800 ? 2 : codepoint < 0x10000 ? 3 : 4;
    for (size_t i = width - 1; i; --i) {
        out[i] = char(0x80 | (codepoint & 0x3f));
        codepoint >>= 6;
    }
    constexpr uint8_t prefix[] = {0, 0, 0xc0, 0xe0, 0xf0};
    out[0] = char(prefix[width] | codepoint);
    return width;
}
}
