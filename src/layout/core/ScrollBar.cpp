#include <jui.h>
#include <algorithm>
#include <cmath>

namespace {
struct Thumb { double start, size; };

Thumb thumb(const JuiScrollBar &bar) noexcept {
    if (!bar.maximum || !bar.track) return {0, double(bar.track)};
    const double length = bar.track;
    const double size = std::clamp(length * bar.page / (double(bar.maximum) + bar.page),
                                   std::min<double>(bar.minimum_thumb, length), length);
    return {(length - size) * bar.value / bar.maximum, size};
}
}

void jui_scrollbar_range(JuiScrollBar *bar, int32_t maximum, int32_t page, int32_t track, int32_t minimum_thumb) {
    if (!bar) return;
    bar->maximum = std::max(0, maximum);
    bar->page = std::max(1, page);
    bar->track = std::max(0, track);
    bar->minimum_thumb = std::max(1, minimum_thumb);
    jui_scrollbar_value(bar, bar->value);
}

bool jui_scrollbar_value(JuiScrollBar *bar, int64_t value) {
    if (!bar) return false;
    const auto next = int32_t(std::clamp<int64_t>(value, 0, bar->maximum));
    if (next == bar->value) return false;
    bar->value = next;
    return true;
}

void jui_scrollbar_thumb(const JuiScrollBar *bar, float *start, float *length) {
    const auto rect = bar ? thumb(*bar) : Thumb{};
    if (start) *start = float(rect.start);
    if (length) *length = float(rect.size);
}

uint32_t jui_scrollbar_pointer(JuiScrollBar *bar, JuiInputKind kind, int32_t offset, bool inside, uint32_t button) {
    if (!bar) return 0;
    if (kind == JUI_INPUT_CANCEL || kind == JUI_INPUT_CAPTURE_LOST) {
        const uint32_t changed = bar->dragging || bar->hovered ? JUI_SCROLL_REDRAW : 0;
        const uint32_t captured = bar->dragging ? JUI_SCROLL_HANDLED | JUI_SCROLL_RELEASE : 0;
        bar->dragging = bar->hovered = false;
        return changed | captured;
    }
    const bool active = bar->track > 0 && bar->maximum > 0;
    const auto rect = thumb(*bar);
    const bool over = active && inside && offset >= rect.start && offset < rect.start + rect.size;
    const bool down = kind == JUI_INPUT_POINTER_DOWN || kind == JUI_INPUT_POINTER_DOUBLE_CLICK;
    switch (kind) {
    case JUI_INPUT_POINTER_MOVE: case JUI_INPUT_POINTER_ENTER: case JUI_INPUT_POINTER_LEAVE:
    case JUI_INPUT_POINTER_DOWN: case JUI_INPUT_POINTER_DOUBLE_CLICK: case JUI_INPUT_POINTER_UP: break;
    default: return 0;
    }
    uint32_t result = over != bar->hovered ? JUI_SCROLL_REDRAW : 0;
    bar->hovered = over;
    if (bar->dragging) {
        if (kind == JUI_INPUT_POINTER_UP && button == JUI_BUTTON_LEFT) {
            bar->dragging = false;
            return result | JUI_SCROLL_HANDLED | JUI_SCROLL_RELEASE | JUI_SCROLL_REDRAW;
        }
        if (kind == JUI_INPUT_POINTER_MOVE && bar->track > rect.size) {
            // Keep the point grabbed within the thumb stable if the page changes.
            const auto value = (offset - bar->grab * rect.size) * bar->maximum / (bar->track - rect.size);
            if (jui_scrollbar_value(bar, std::llround(std::clamp(value, 0.0, double(bar->maximum)))))
                result |= JUI_SCROLL_CHANGED;
        }
        return result | JUI_SCROLL_HANDLED;
    }
    if (!active || !inside) return result;
    if (down && button == JUI_BUTTON_LEFT) {
        if (over && bar->track > rect.size) {
            bar->grab = (offset - rect.start) / rect.size;
            bar->dragging = true;
            result |= JUI_SCROLL_CAPTURE | JUI_SCROLL_REDRAW;
        } else if (!over) {
            const int64_t step = offset < rect.start ? -bar->page : bar->page;
            if (jui_scrollbar_value(bar, int64_t(bar->value) + step)) result |= JUI_SCROLL_CHANGED;
        }
    }
    return result | JUI_SCROLL_HANDLED;
}
