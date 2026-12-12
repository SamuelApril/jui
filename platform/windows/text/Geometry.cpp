#include "Text.h"
#include <algorithm>
#include <array>

using namespace jui::text;

JgeStatus jui_text_layout_info(const JuiTextLayout *layout, JuiTextLayoutInfo *out) {
    if (!layout || !out) return JGE_INVALID_ARGUMENT;
    *out = layout->info;
    return JGE_OK;
}

JgeStatus jui_text_layout_line(const JuiTextLayout *layout, uint32_t row, JuiTextLine *out) {
    if (!layout || row >= layout->info.lines || !out) return JGE_INVALID_ARGUMENT;
    if (layout->continuation && row) {
        const auto result = jui_text_layout_line(layout->continuation.get(), row - 1, out);
        if (result != JGE_OK) return result;
        out->start += layout->byte.back();
        out->end += layout->byte.back();
        out->y += layout->lines.front().height;
    } else *out = layout->lines[row];
    return JGE_OK;
}

JgeStatus jui_text_layout_caret(const JuiTextLayout *layout, uint32_t byte, JuiTextHit *out) {
    if (!layout || !out) return JGE_INVALID_ARGUMENT;
    if (layout->continuation && byte >= layout->byte.back()) {
        const auto base = layout->byte.back();
        const auto result = jui_text_layout_caret(layout->continuation.get(), byte - base, out);
        if (result != JGE_OK) return result;
        out->byte += base;
        out->cluster_start += base;
        out->cluster_end += base;
        out->x += layout->continuationX;
        out->y += layout->lines.front().height;
        return JGE_OK;
    }
    if (byte > layout->byte.back()) return JGE_INVALID_ARGUMENT;
    auto unit = layout->unit(byte);
    const auto length = uint32_t(layout->byte.size() - 1);
    const bool trailing = unit == length && length != 0;
    if (trailing) --unit;
    DWRITE_HIT_TEST_METRICS hit{};
    float x = 0, y = 0;
    const auto result = layout->native->HitTestTextPosition(unit, trailing, &x, &y, &hit);
    if (FAILED(result)) return status(result);
    const auto start = std::min<size_t>(hit.textPosition, length), end = std::min<size_t>(hit.textPosition + hit.length, length);
    *out = {byte, layout->byte[start], layout->byte[end], x, y, hit.height, true};
    return JGE_OK;
}

JgeStatus jui_text_layout_hit(const JuiTextLayout *layout, float x, float y, JuiTextHit *out) {
    if (!layout || !out || !std::isfinite(x) || !std::isfinite(y)) return JGE_INVALID_ARGUMENT;
    if (layout->continuation && y >= layout->lines.front().height) {
        const auto result = jui_text_layout_hit(layout->continuation.get(), x - layout->continuationX,
            y - layout->lines.front().height, out);
        if (result != JGE_OK) return result;
        out->byte += layout->byte.back();
        out->cluster_start += layout->byte.back();
        out->cluster_end += layout->byte.back();
        out->x += layout->continuationX;
        out->y += layout->lines.front().height;
        return JGE_OK;
    }
    DWRITE_HIT_TEST_METRICS hit{};
    BOOL trailing = FALSE, inside = FALSE;
    const auto result = layout->native->HitTestPoint(x, y, &trailing, &inside, &hit);
    if (FAILED(result)) return status(result);
    const auto units = layout->byte.size() - 1;
    const auto start = std::min<size_t>(hit.textPosition, units), end = std::min<size_t>(hit.textPosition + hit.length, units);
    *out = {layout->byte[trailing ? end : start], layout->byte[start], layout->byte[end],
        hit.left, hit.top, hit.height, inside != FALSE};
    return JGE_OK;
}

JgeStatus jui_text_layout_regions(const JuiTextLayout *layout, uint32_t start, uint32_t end,
                                  JuiTextRectSink sink, void *context) {
    if (!layout || !sink || start > end) return JGE_INVALID_ARGUMENT;
    if (layout->continuation && end > layout->byte.back()) {
        const auto base = layout->byte.back();
        if (end - base > layout->continuation->byte.back()) return JGE_INVALID_ARGUMENT;
        struct Shift {
            JuiTextRectSink sink;
            void *context;
            float x = 0, y = 0;
            bool stopped = false;
            static bool emit(void *context, const JuiTextRect *rect) {
                auto &self = *static_cast<Shift *>(context);
                const JuiTextRect shifted{rect->x + self.x, rect->y + self.y, rect->width, rect->height};
                self.stopped = !self.sink(self.context, &shifted);
                return !self.stopped;
            }
        } shift{sink, context};
        if (start < base) {
            // The head is already the layout's native first row. Stop its
            // traversal at the split before translating the continuation.
            const auto result = jui_text_layout_regions(layout, start, base, Shift::emit, &shift);
            if (result != JGE_OK || shift.stopped) return result;
        }
        shift.x = layout->continuationX;
        shift.y = layout->lines.front().height;
        return jui_text_layout_regions(layout->continuation.get(), std::max(start, base) - base,
            end - base, Shift::emit, &shift);
    }
    if (end > layout->byte.back()) return JGE_INVALID_ARGUMENT;
    const auto first = layout->unit(start), last = layout->unit(end);
    if (first == last) return JGE_OK;
    try {
        std::array<DWRITE_HIT_TEST_METRICS, 8> stack;
        auto *ranges = stack.data();
        UINT32 count = 0;
        auto result = layout->native->HitTestTextRange(first, last - first, 0, 0, ranges, UINT32(stack.size()), &count);
        std::vector<DWRITE_HIT_TEST_METRICS> many;
        if (result == E_NOT_SUFFICIENT_BUFFER) {
            if (count > layout->region_limit / sizeof(DWRITE_HIT_TEST_METRICS)) return JGE_LIMIT;
            many.resize(count);
            ranges = many.data();
            result = layout->native->HitTestTextRange(first, last - first, 0, 0, ranges, count, &count);
        }
        if (FAILED(result)) return status(result);
        for (unsigned i = 0; i < count; ++i) {
            const auto &range = ranges[i];
            const JuiTextRect area{range.left, range.top, range.width, range.height};
            if (!sink(context, &area)) break;
        }
        return JGE_OK;
    } catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
      catch (...) { return JGE_PLATFORM_ERROR; }
}
