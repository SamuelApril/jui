#include "Motion.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace jui {
namespace {
// CSS cubic-bezier(x1, y1, x2, y2): solve x(s) = t for s, return y(s).
// Newton steps from s = t, then bisection if the slope is too flat, as in
// WebKit's UnitBezier. Precision 1e-4 is below one 8-bit channel step.
float bezier(float x1, float y1, float x2, float y2, float t) noexcept {
    const float cx = 3 * x1, bx = 3 * (x2 - x1) - cx, ax = 1 - cx - bx;
    const float cy = 3 * y1, by = 3 * (y2 - y1) - cy, ay = 1 - cy - by;
    const auto x = [&](float s) { return ((ax * s + bx) * s + cx) * s; };
    const auto dx = [&](float s) { return (3 * ax * s + 2 * bx) * s + cx; };
    float s = t;
    for (int i = 0; i < 8; ++i) {
        const float error = x(s) - t, slope = dx(s);
        if (std::abs(error) < 1e-4f) return ((ay * s + by) * s + cy) * s;
        if (std::abs(slope) < 1e-6f) break;
        s -= error / slope;
    }
    float low = 0, high = 1;
    s = t;
    for (int i = 0; i < 24 && high - low > 1e-5f; ++i) {
        if (x(s) < t) low = s; else high = s;
        s = (low + high) * .5f;
    }
    return ((ay * s + by) * s + cy) * s;
}
// Underdamped unit step response, x(t) = 1 - e^(-zwt)(cos(wd t) + z/sqrt(1-z^2) sin(wd t)).
// Damping 0.7 overshoots by about 4.6%; zw = 6.2 leaves 0.2% at t = 1.
float spring(float t) noexcept {
    constexpr float damping = .7f, omega = 6.2f / damping;
    const float root = std::sqrt(1 - damping * damping), wd = omega * root;
    return 1 - std::exp(-damping * omega * t) * (std::cos(wd * t) + damping / root * std::sin(wd * t));
}
float lerp(float a, float b, float t) noexcept { return a + (b - a) * t; }
// Straight-alpha RRGGBBAA in and out; interpolation happens premultiplied so
// fading from transparent never passes through a darkened color.
Color blend(Color a, Color b, float t) noexcept {
    if (a == b) return a;
    const float aa = float(a & 255) / 255, ba = float(b & 255) / 255;
    const float alpha = std::clamp(lerp(aa, ba, t), 0.f, 1.f);
    Color out = Color(std::lround(alpha * 255));
    for (int shift = 24; shift >= 8; shift -= 8) {
        const float ca = float((a >> shift) & 255) * aa, cb = float((b >> shift) & 255) * ba;
        const float value = alpha > 0 ? lerp(ca, cb, t) / alpha : 0;
        out |= Color(std::clamp(std::lround(value), 0l, 255l)) << shift;
    }
    return out;
}
}

bool samePaint(const Paint &a, const Paint &b) noexcept {
    return a.fill == b.fill && a.fill2 == b.fill2 && a.border == b.border && a.text == b.text &&
           a.shadow == b.shadow && a.radius == b.radius && a.borderWidth == b.borderWidth &&
           a.shadowX == b.shadowX && a.shadowY == b.shadowY && a.shadowBlur == b.shadowBlur &&
           a.shadowSpread == b.shadowSpread && a.opacity == b.opacity && a.shade == b.shade && a.focus == b.focus;
}

float ease(Easing easing, float t) noexcept {
    t = std::clamp(t, 0.f, 1.f);
    switch (easing) {
    case Easing::linear: return t;
    case Easing::easeIn: return bezier(.42f, 0, 1, 1, t);
    case Easing::easeOut: return bezier(0, 0, .58f, 1, t);
    case Easing::easeInOut: return bezier(.42f, 0, .58f, 1, t);
    case Easing::spring: return t >= 1 ? 1.f : spring(t);
    case Easing::ease: break;
    }
    return bezier(.25f, .1f, .25f, 1, t);
}

Paint mix(const Paint &a, const Paint &b, float t) noexcept {
    Paint out;
    out.fill = blend(a.fill, b.fill, t);
    out.fill2 = blend(a.fill2, b.fill2, t);
    out.border = blend(a.border, b.border, t);
    out.text = blend(a.text, b.text, t);
    // A shadow that appears grows from the other's geometry, not from 0,0.
    const auto &ga = (a.shadow & 255) ? a : b, &gb = (b.shadow & 255) ? b : a;
    out.shadow = blend(a.shadow, b.shadow, t);
    out.shadowX = lerp(ga.shadowX, gb.shadowX, t);
    out.shadowY = lerp(ga.shadowY, gb.shadowY, t);
    out.shadowBlur = std::max(0.f, lerp(ga.shadowBlur, gb.shadowBlur, t));
    out.shadowSpread = lerp(ga.shadowSpread, gb.shadowSpread, t);
    out.radius = std::max(0.f, lerp(a.radius, b.radius, t));
    out.borderWidth = std::max(0.f, lerp(a.borderWidth, b.borderWidth, t));
    out.opacity = std::clamp(lerp(a.opacity, b.opacity, t), 0.f, 1.f);
    out.shade = lerp(a.shade, b.shade, t);
    out.focus = std::clamp(lerp(a.focus, b.focus, t), 0.f, 1.f);
    return out;
}

Paint Motion::at(double now) const noexcept {
    if (!running(now)) return to;
    return mix(from, to, ease(easing, float((now - start) / duration)));
}

Color mixColor(Color a, Color b, float t) noexcept { return blend(a, b, t); }

void Motion::retarget(const Paint &target, double now) noexcept {
    if (samePaint(target, to)) return;
    const bool reversing = running(now) && samePaint(target, from);
    float shortening = 1;
    if (reversing && duration > 0) {
        // CSS Transitions 2: the reversing shortening factor.
        const float progress = std::clamp(ease(easing, float((now - start) / duration)), 0.f, 1.f);
        shortening = std::clamp(progress * factor + (1 - factor), 0.f, 1.f);
    }
    from = at(now);
    to = target;
    start = now;
    easing = curve;
    factor = shortening;
    duration = time * shortening;
}

double motionClock() noexcept {
    using namespace std::chrono;
    static const auto epoch = steady_clock::now();
    return duration<double, std::milli>(steady_clock::now() - epoch).count();
}
}
