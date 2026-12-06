#include "Style.h"

namespace jui {
namespace {
unsigned digit(char value) noexcept {
    if (value >= '0' && value <= '9')
        return unsigned(value - '0');
    if (value >= 'a' && value <= 'f')
        return unsigned(value - 'a') + 10;
    if (value >= 'A' && value <= 'F')
        return unsigned(value - 'A') + 10;
    return 16;
}
}

bool operator==(const Palette &a, const Palette &b) noexcept {
    return a.window == b.window && a.button == b.button && a.value == b.value &&
           a.text == b.text && a.sectionText == b.sectionText && a.disabledText == b.disabledText &&
           a.border == b.border && a.focus == b.focus && a.accent == b.accent;
}

bool parseColor(const char *hex, Color &out) noexcept {
    if (!hex || *hex != '#')
        return false;
    Color packed = 0;
    unsigned count = 0;
    for (++hex; *hex; ++hex) {
        const auto value = digit(*hex);
        if (count == 8 || value > 15)
            return false;
        packed = packed << 4 | value;
        ++count;
    }
    // Short CSS hex notation repeats the digit in each channel.
    if (count == 3 || count == 4) {
        Color expanded = 0;
        for (unsigned shift = count * 4; shift > 0; shift -= 4)
            expanded = expanded << 8 | (((packed >> (shift - 4)) & 15) * 17);
        packed = expanded;
        count *= 2;
    }
    if (count == 6)
        packed = packed << 8 | 255;
    else if (count != 8)
        return false;
    out = packed;
    return true;
}

bool applyTheme(const JuiTheme *theme, Palette &out) noexcept {
    Palette next{};
    if (theme) {
        struct Property { const char *hex; Color &value; };
        const Property colors[] = {
            {theme->window_background, next.window}, {theme->button_background, next.button},
            {theme->value_background, next.value}, {theme->text_color, next.text},
            {theme->section_text_color, next.sectionText}, {theme->disabled_text_color, next.disabledText},
            {theme->button_border_color, next.border}, {theme->focus_color, next.focus}
        };
        for (const auto &property : colors)
            if (property.hex && !parseColor(property.hex, property.value))
                return false;
    }
    // The client surface presents to an opaque Windows window.
    next.window |= 255;
    out = next;
    return true;
}
}
