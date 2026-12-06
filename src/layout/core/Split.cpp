#include <jui.h>
#include <algorithm>
#include <limits>

namespace {
int minimum(const JuiSplitItem &item) {
    return item.collapsible && item.preferred <= 0 ? 0 : std::max(0, item.minimum);
}
int weight(const JuiSplitItem &item) {
    return std::max(0, std::max(0, item.preferred) - minimum(item));
}
}

void jui_split_layout(JuiSplitItem *items, size_t count, int32_t available, int32_t gap) {
    if (!items || !count || count > size_t(INT32_MAX)) return;
    available = std::max(0, available);
    gap = count > 1 ? std::clamp(gap, 0, available / int(count - 1)) : 0;
    int space = available - gap * int(count - 1);
    int64_t minima = 0, weights = 0, open = 0;
    for (size_t i = 0; i < count; ++i) {
        minima += minimum(items[i]);
        weights += weight(items[i]);
        open += !items[i].collapsible || items[i].preferred > 0;
    }
    const bool compressed = minima > space;
    const bool equal = !weights;
    const bool allClosed = !open;
    if (equal) weights = allClosed ? int64_t(count) : open;
    if (!compressed) space -= int(minima);
    int offset = 0;
    for (size_t i = 0; i < count; ++i) {
        auto &item = items[i];
        const int base = minimum(item);
        const int share = equal ? int(allClosed || !item.collapsible || item.preferred > 0) : weight(item);
        const int64_t divisor = compressed ? minima : weights;
        // Remainders stay with the next child, preserving the exact client width.
        const int part = divisor ? int(int64_t(space) * (compressed ? base : share) / divisor) : 0;
        item.offset = offset;
        item.extent = part + (compressed ? 0 : base);
        offset += item.extent;
        if (i + 1 < count) offset += gap;
        space -= part;
        minima -= base;
        weights -= share;
    }
}

void jui_split_layout_pinned(JuiSplitItem *items, int32_t available, int32_t gap,
                             uint32_t pinned, int32_t maximum, uint32_t hidden) {
    if (!items || pinned > 1) return;
    available = std::max(0, available);
    gap = std::clamp(gap, 0, available);
    if (hidden & 3u) {
        const int first = hidden & 1u ? 0 : available;
        items[0].offset = 0;
        items[0].extent = first;
        items[1].offset = first;
        items[1].extent = hidden & 2u ? 0 : available;
        return;
    }
    auto &fixed = items[pinned];
    auto &flexible = items[1 - pinned];
    const int space = available - gap;
    const int lower = std::max(0, fixed.minimum);
    const int upper = std::max(lower, std::min(maximum, space - std::max(0, flexible.minimum)));
    const int preferred = fixed.preferred;
    fixed.preferred = std::clamp(preferred, lower, upper);
    flexible.preferred = std::max(0, space - fixed.preferred);
    jui_split_layout(items, 2, available, gap);
    fixed.preferred = preferred;
}

size_t jui_split_hit(const JuiSplitItem *items, size_t count, int32_t at) {
    if (!items || at < 0) return 0;
    for (size_t i = 1; i < count && at < items[count - 1].offset; ++i)
        if (at >= items[i-1].offset + items[i-1].extent && at < items[i].offset) return i;
    return 0;
}

bool jui_split_move(JuiSplitItem *items, size_t count, size_t divider, int32_t delta) {
    if (!items || !divider || divider >= count || !delta) return false;
    auto &left = items[divider - 1];
    auto &right = items[divider];
    const int total = left.extent + right.extent;
    const int low = std::min(total, std::max(0, left.minimum));
    const int high = std::max(low, total - std::max(0, right.minimum));
    const auto wanted = std::clamp<int64_t>(int64_t(left.extent) + delta, 0, total);
    int position = int(std::clamp<int64_t>(wanted, low, high));
    if (left.collapsible && wanted <= low / 2) position = 0;
    if (right.collapsible && total - wanted <= (total - high) / 2) position = total;
    if (position == left.extent) return false;
    // Persist the current sizes as the next resize weights, including siblings.
    for (size_t i = 0; i < count; ++i) items[i].preferred = items[i].extent;
    left.preferred = position;
    right.preferred = total - position;
    return true;
}
