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
    if (!layout || row >= layout->lines.size() || !out) return JGE_INVALID_ARGUMENT;
    *out = layout->lines[row];
    return JGE_OK;
}

JgeStatus jui_text_layout_caret(const JuiTextLayout *layout, uint32_t byte, JuiTextHit *out) {
    if (!layout || !out || byte > layout->byte.back()) return JGE_INVALID_ARGUMENT;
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
    if (!layout || !sink || start > end || end > layout->byte.back()) return JGE_INVALID_ARGUMENT;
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
