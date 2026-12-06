#include <jui.h>
#include <algorithm>
#include <chrono>
#include <cmath>

namespace jui {
namespace {
constexpr uint64_t frameMs = 16;

uint64_t nowMs() {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
}

SplitInput::~SplitInput() { detach(); }

bool SplitInput::attach(void *window) {
    if (window && window_ == window && input_) return true;
    detach();
    if (!window || !host_.view) return false;
    const JuiInputPortDesc desc{sizeof(desc), JUI_ABI_VERSION, window,
        [](void *state, JuiInputPort *port, const JuiInputEvent *event) {
            return static_cast<SplitInput *>(state)->input(port, *event);
        }, this, JUI_PORT_POINTER, JUI_INPUT_TEXT_OFF};
    if (jui_win32_input_bind(&desc, &input_) != JGE_OK) return false;
    window_ = window;
    return true;
}

void SplitInput::detach() {
    cancel();
    window_ = nullptr;
    jui_tooltip_destroy(std::exchange(tip_, nullptr));
    jui_timer_destroy(std::exchange(timer_, nullptr));
    jui_input_unbind(std::exchange(input_, nullptr));
}

void SplitInput::redraw() const {
    if (host_.redraw) host_.redraw(host_.state);
}

bool SplitInput::enabled(size_t divider) const {
    return divider && (!host_.enabled || host_.enabled(host_.state, divider));
}

bool SplitInput::grip(size_t divider, Grip &bounds) const {
    if (!host_.view) return false;
    const auto view = host_.view(host_.state);
    if (!view.items || !divider || divider >= view.count || !enabled(divider)) return false;
    const auto &before = view.items[divider - 1];
    const double edge = double(before.offset) + before.extent;
    const double gap = view.items[divider].offset - edge;
    const int cross = view.horizontal ? view.height : view.width;
    if (gap < 1 || cross <= 0) return false;
    const double thin = std::min(3., gap), along = std::min(40., double(cross));
    const double start = edge + (gap - thin) * .5, center = (cross - along) * .5;
    const bool highlighted = divider == hovered_ || divider == dragging_;
    bounds = view.horizontal ? Grip{start, center, thin, along, highlighted} :
                               Grip{center, start, along, thin, highlighted};
    return true;
}

bool SplitInput::resizeDivider(size_t divider, int32_t delta) {
    if (!host_.view) return false;
    const auto view = host_.view(host_.state);
    if (!divider || divider >= view.count || !enabled(divider) ||
        !jui_split_move(view.items, view.count, divider, delta)) return false;
    if (host_.moved) host_.moved(host_.state);
    return true;
}

void SplitInput::move() {
    jui_timer_cancel(timer_);
    if (!std::exchange(pending_, false) || !dragging_) return;
    const auto view = host_.view(host_.state);
    if (!view.items || dragging_ >= view.count) return;
    const auto delta = pendingPosition_ - grab_ - view.items[dragging_].offset;
    nextMove_ = nowMs() + frameMs;
    resizeDivider(dragging_, delta);
}

void SplitInput::finish() {
    jui_timer_cancel(timer_);
    pending_ = false;
    if (!std::exchange(dragging_, 0)) return;
    // Clear drag state before release delivers a synchronous capture-loss event.
    if (input_) jui_input_capture(input_, false);
    redraw();
    if (host_.dragging) host_.dragging(host_.state, false);
}

void SplitInput::cancel() {
    const auto hovered = std::exchange(hovered_, 0);
    hinted_ = 0;
    jui_tooltip_hide(tip_);
    if (input_) jui_input_cursor(input_, JUI_CURSOR_DEFAULT);
    if (hovered && !dragging_) redraw();
    finish();
}

bool SplitInput::input(JuiInputPort *port, const JuiInputEvent &event) {
    if (event.kind == JUI_INPUT_CANCEL || event.kind == JUI_INPUT_CAPTURE_LOST) {
        finish();
        return false;
    }
    if (event.kind < JUI_INPUT_POINTER_MOVE || event.kind > JUI_INPUT_POINTER_LEAVE) return false;
    const auto &pointer = event.data.pointer;
    if (pointer.id) return false; // Allow promotion to the primary mouse action.
    const auto view = host_.view(host_.state);
    if (!(view.scale > 0.0) || !std::isfinite(view.scale) || !view.items) return false;
    const auto at = int32_t(std::lround((view.horizontal ? pointer.x : pointer.y) / view.scale));
    const auto hit = event.kind == JUI_INPUT_POINTER_LEAVE ? 0 : jui_split_hit(view.items, view.count, at);
    const auto active = enabled(hit) ? hit : 0;
    if (active != std::exchange(hovered_, active)) redraw();
    jui_input_cursor(port, (dragging_ || active) ?
        (view.horizontal ? JUI_CURSOR_RESIZE_HORIZONTAL : JUI_CURSOR_RESIZE_VERTICAL) : JUI_CURSOR_DEFAULT);

    const char *hint = !dragging_ && active && host_.hint ? host_.hint(host_.state, active) : nullptr;
    const size_t hintIndex = hint ? active : 0;
    if (hintIndex != std::exchange(hinted_, hintIndex)) {
        if (hint) {
            const auto px = [&](int value) { return uint32_t(std::lround(std::max(0, value) * view.scale)); };
            const auto &before = view.items[active - 1];
            const auto edge = px(before.offset + before.extent), end = px(view.items[active].offset);
            const auto area = view.horizontal ? JgeRect{edge, 0, end - edge, px(view.height)} :
                                                JgeRect{0, edge, px(view.width), end - edge};
            jui_win32_tooltip_set(window_, &tip_, hint, area, pointer.x, pointer.y);
        } else {
            jui_tooltip_hide(tip_);
        }
    }
    if (event.kind == JUI_INPUT_POINTER_MOVE && dragging_) {
        pendingPosition_ = at;
        const bool first = !std::exchange(pending_, true);
        const auto now = nowMs();
        if (!coalesce_ || now >= nextMove_) move();
        else if (first && jui_win32_after(window_, &timer_, uint32_t(nextMove_ - now),
                 [](void *state) { static_cast<SplitInput *>(state)->move(); }, this) != JGE_OK) move();
        return true;
    }
    if (pointer.button != JUI_BUTTON_LEFT) return false;
    if (event.kind == JUI_INPUT_POINTER_DOWN && active) {
        if (!jui_input_capture(port, true)) return false;
        dragging_ = active;
        grab_ = at - view.items[active].offset;
        nextMove_ = 0;
        hinted_ = 0;
        jui_tooltip_hide(tip_);
        if (host_.dragging) host_.dragging(host_.state, true);
        return true;
    }
    if (event.kind == JUI_INPUT_POINTER_UP && dragging_) {
        // The release can arrive while a move is queued at the frame limit.
        if (coalesce_ || pending_) {
            pendingPosition_ = at;
            pending_ = true;
            move();
        }
        finish();
        return true;
    }
    if (event.kind == JUI_INPUT_POINTER_DOUBLE_CLICK && active && host_.activated) {
        host_.activated(host_.state, active);
        return true;
    }
    return false;
}
}
