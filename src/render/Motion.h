#pragma once

#include "layout/core/View.h"

// JSS transitions. An item with `transition: <time> [<easing>]` animates
// between the looks its state produces instead of jumping. The scene keeps
// one Motion per such item; the window renders frames only while one runs.
namespace jui {
// The animatable look of one item after the control's defaults are applied:
// fill and gradient stop, border, label color, radius, one shadow, opacity,
// and the built-in hover shading and focus ring of controls JUI draws itself.
struct Paint {
    Color fill = 0, fill2 = 0, border = 0, text = 0, shadow = 0;
    float radius = 0, borderWidth = 0;
    float shadowX = 0, shadowY = 0, shadowBlur = 0, shadowSpread = 0;
    float opacity = 1;
    float shade = 0;   // Channel offset of the built-in hover/pressed shading.
    float focus = 0;   // 0..1 toward the focus ring.
};
bool samePaint(const Paint &a, const Paint &b) noexcept;

struct Motion {
    Index node = none;
    Kind kind = Kind::column;
    Easing easing = Easing::ease;
    Paint from, to;
    double start = 0;      // Milliseconds on the scene clock.
    float duration = 0;    // Milliseconds; 0 means settled at `to`.
    float factor = 1;      // CSS reversing shortening factor.
    float time = 0;        // The item's declared transition, in milliseconds.
    Easing curve = Easing::ease;
    uint32_t seen = 0;     // Arrangement that last found the item.

    // The look at `now`: `to` once the duration has passed.
    Paint at(double now) const noexcept;
    bool running(double now) const noexcept { return duration > 0 && now < start + duration; }
    // Aim at a new look from wherever the item is now. Returning to the
    // look a running transition came from takes only the time already spent,
    // as CSS transitions do, so quick hover in/out never lags.
    void retarget(const Paint &target, double now) noexcept;
};

// Eased progress for t in [0, 1]. Spring may exceed 1 briefly.
float ease(Easing easing, float t) noexcept;
// Interpolate a look; colors blend in premultiplied space, as CSS does.
Paint mix(const Paint &a, const Paint &b, float t) noexcept;
Color mixColor(Color a, Color b, float t) noexcept;
// Milliseconds since the first call on this process's steady clock.
double motionClock() noexcept;
}
