#pragma once

#include <jui.h>

namespace jui {
using Color = uint32_t; // RRGGBBAA in sRGB byte order.

enum class Flow : uint8_t { column, row, grid, stack }; // stack layers children, later on top.
enum class Items : uint8_t { start, center, end };          // Cross-axis placement in rows.
enum class Family : uint8_t { standard, ui, mono };          // standard: the control's own face.
enum class Backdrop : uint8_t { none, blur, glass };
// Timing curves for transition. The cubic ones are CSS's named curves;
// spring is an underdamped spring that overshoots by about 5% and settles.
enum class Easing : uint8_t { ease, linear, easeIn, easeOut, easeInOut, spring };
// Window materials drawn by the system compositor behind a whole window.
// liquid: the window is one floating slab of clear liquid glass that refracts
// the owner window behind it (JUI captures the owner; no DWM material).
enum class WindowBackdrop : uint8_t { none, mica, acrylic, tabbed, liquid };

// Properties that change measurement or placement. Text faces belong here
// because they change a label's size.
struct LayoutStyle {
    float width = 0, gap = 8, padY = 0, padX = 0;
    float controlHeight = 0;     // 0: the control's built-in height (leaf controls only).
    float fontSize = 0;          // 0: the control's default size.
    uint16_t fontWeight = 0;     // 0: the control's default weight.
    Family fontFamily = Family::standard;
    Flow flow = Flow::column;
    Items items = Items::start;
    uint8_t columns = 1, span = 1;
    bool fill = false, alignEnd = false;
};
inline bool sameLayout(const LayoutStyle &a, const LayoutStyle &b) noexcept {
    return a.width == b.width && a.controlHeight == b.controlHeight && a.gap == b.gap && a.padY == b.padY && a.padX == b.padX &&
           a.fontSize == b.fontSize && a.fontWeight == b.fontWeight && a.fontFamily == b.fontFamily &&
           a.flow == b.flow && a.items == b.items && a.columns == b.columns && a.span == b.span &&
           a.fill == b.fill && a.alignEnd == b.alignEnd;
}

// Properties that only change pixels. Negative radius/border mean the
// control's built-in shape. Colors stay in StyleValues/Node, as before.
struct PaintStyle {
    float radius = -1, borderWidth = -1;
    Color border = 0;
    Color gradient = 0;          // Second background stop when hasGradient.
    float angle = 180;           // CSS degrees: 0 points up, 90 right, 180 down.
    float shadowX = 0, shadowY = 0, shadowBlur = 0, shadowSpread = 0;
    Color shadow = 0;            // Zero alpha: no shadow.
    float opacity = 1;           // Multiplies this item and its descendants.
    float backdropRadius = 0;    // Blur radius in dp for blur and glass.
    Backdrop backdrop = Backdrop::none;
    bool hasGradient = false;
    Easing easing = Easing::ease;
    uint16_t transition = 0;     // Milliseconds; paint changes animate over it.
};
inline bool samePaint(const PaintStyle &a, const PaintStyle &b) noexcept {
    return a.radius == b.radius && a.borderWidth == b.borderWidth && a.border == b.border &&
           a.gradient == b.gradient && a.angle == b.angle && a.shadowX == b.shadowX && a.shadowY == b.shadowY &&
           a.shadowBlur == b.shadowBlur && a.shadowSpread == b.shadowSpread && a.shadow == b.shadow &&
           a.opacity == b.opacity && a.backdropRadius == b.backdropRadius && a.backdrop == b.backdrop &&
           a.hasGradient == b.hasGradient && a.transition == b.transition && a.easing == b.easing;
}
// True when the item needs more than a flat fill and text color, so a
// color-only patch of retained vertices cannot express it.
inline bool richPaint(const PaintStyle &p) noexcept {
    return p.radius >= 0 || p.borderWidth >= 0 || p.hasGradient || (p.shadow & 255) || p.opacity < 1 ||
           p.backdrop != Backdrop::none;
}

// The order covers parser slots and cascade precedence as well as property masks.
enum StyleProperty : uint32_t {
    backgroundProperty = 1u << 0, textProperty = 1u << 1, widthProperty = 1u << 2,
    gapProperty = 1u << 3, layoutProperty = 1u << 4, paddingProperty = 1u << 5,
    fillProperty = 1u << 6, alignProperty = 1u << 7, columnsProperty = 1u << 8, spanProperty = 1u << 9,
    radiusProperty = 1u << 10, borderProperty = 1u << 11, shadowProperty = 1u << 12,
    opacityProperty = 1u << 13, backdropProperty = 1u << 14, fontSizeProperty = 1u << 15,
    fontWeightProperty = 1u << 16, fontProperty = 1u << 17, itemsProperty = 1u << 18,
    transitionProperty = 1u << 19, heightProperty = 1u << 20
};
constexpr size_t stylePropertyCount = 21;
constexpr uint32_t layoutProperties = widthProperty | gapProperty | layoutProperty | paddingProperty |
    fillProperty | alignProperty | columnsProperty | spanProperty | fontSizeProperty | fontWeightProperty |
    fontProperty | itemsProperty | heightProperty;
struct StyleValues : LayoutStyle, PaintStyle {
    Color background = 0, text = 0;
    uint32_t mask = 0;
    bool hasBackground = false, hasText = false, stateBackground = false;
};

// Window-wide roles for controls JUI draws itself. A stylesheet supplies
// them as :root tokens (--window, --surface, --field, --text, --muted,
// --disabled, --border, --focus, --accent); jui_theme supplies the base.
struct Palette {
    // A neutral dark theme with one clear accent.
    Color window = 0x18181bff;
    Color button = 0x2c2c32ff;
    Color value = 0x111113ff;     // Fields sit slightly below the window.
    Color text = 0xededf0ff;
    Color sectionText = 0xa1a1aaff;
    Color disabledText = 0x5c5c66ff;
    Color border = 0x3a3a42ff;
    Color focus = 0x60a5faff;
    Color accent = 0x2f6fedff;    // "primary" buttons, selected items and text selection.
};

bool operator==(const Palette &a, const Palette &b) noexcept;
bool parseColor(const char *hex, Color &out) noexcept;
bool applyTheme(const JuiTheme *theme, Palette &out) noexcept;
}
