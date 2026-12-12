#include "Text.h"
#include <algorithm>
#include <cfloat>
#include <memory>

namespace jui::text {
HRESULT Color::QueryInterface(REFIID id, void **out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (id != __uuidof(IUnknown)) return E_NOINTERFACE;
    *out = static_cast<IUnknown *>(this);
    AddRef();
    return S_OK;
}

ULONG Color::Release() {
    const auto count = --references_;
    if (!count) delete this;
    return count;
}
}

uint32_t JuiTextLayout::unit(uint32_t offset) const noexcept {
    return uint32_t(std::lower_bound(byte.begin(), byte.end(), offset) - byte.begin());
}

using namespace jui::text;
namespace {
bool rightToLeft(const std::wstring &text) noexcept {
    // Code normally starts with ASCII. For other scripts, use the first
    // strong directional character and keep the physical gutter on the left.
    for (size_t i = 0; i < text.size(); ++i) {
        const auto ch = text[i];
        if (ch < 128) {
            if ((ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z')) return false;
            continue;
        }
        const int units = ch >= 0xd800 && ch <= 0xdbff ? 2 : 1;
        WORD bidi[2]{};
        if (GetStringTypeW(CT_CTYPE2, text.data() + i, units, bidi)) {
            if (bidi[0] == C2_RIGHTTOLEFT) return true;
            if (bidi[0] == C2_LEFTTORIGHT) return false;
        }
        i += size_t(units - 1);
    }
    return false;
}

JgeStatus style(JuiTextLayout &out, const JuiTextFormat &format, const JuiTextLayoutDesc &desc) {
    if (format.underline) {
        const auto result = out.native->SetUnderline(TRUE, {0, uint32_t(out.byte.size() - 1)});
        if (FAILED(result)) return status(result);
    }
    std::vector<ComPtr<Color>> colors;
    uint32_t previous = 0;
    uint32_t first = 0;
    for (size_t i = 0; i < desc.span_count; ++i) {
        const auto &span = desc.spans[i];
        if (span.start < previous || span.start >= span.end || span.end > desc.bytes || span.weight > 999)
            return JGE_INVALID_ARGUMENT;
        // Style offsets can land inside a source scalar. Move to the next
        // scalar as the UTF-16 host used to, without styling half a pair.
        if (span.start != previous) first = out.unit(span.start);
        const auto last = out.unit(span.end);
        previous = span.end;
        if (last <= first) continue;
        const DWRITE_TEXT_RANGE range{first, last - first};
        first = last;
        auto color = std::find_if(colors.begin(), colors.end(), [&](const auto &item) { return item->rgba == span.rgba; });
        if (color == colors.end()) {
            if (colors.size() >= (desc.byte_limit - out.info.retained_bytes) / (sizeof(Color) + sizeof(ComPtr<Color>)))
                return JGE_LIMIT;
            ComPtr<Color> effect;
            effect.Attach(new Color(span.rgba));
            colors.push_back(std::move(effect));
            color = std::prev(colors.end());
        }
        auto result = out.native->SetDrawingEffect(color->Get(), range);
        if (SUCCEEDED(result) && span.weight) result = out.native->SetFontWeight(DWRITE_FONT_WEIGHT(span.weight), range);
        if (SUCCEEDED(result)) result = out.native->SetFontStyle(span.flags & JUI_TEXT_ITALIC
            ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, range);
        if (SUCCEEDED(result)) result = out.native->SetUnderline((span.flags & JUI_TEXT_UNDERLINE) != 0, range);
        if (SUCCEEDED(result) && (span.flags & JUI_TEXT_STRIKE)) result = out.native->SetStrikethrough(TRUE, range);
        if (FAILED(result)) return status(result);
    }
    out.info.retained_bytes += colors.size() * sizeof(Color);
    return JGE_OK;
}

// The first native row has already used the full width. Shape the remaining
// bytes in a narrower box, leaving both native layouts and source offsets
// intact. The ordinary single-row and unindented paths need no second layout.
JgeStatus wrapIndented(const JuiTextFormat *format, const JuiTextLayoutDesc &desc,
                       const std::wstring &text, std::unique_ptr<JuiTextLayout> &layout) {
    if (layout->info.lines < 2 || !(desc.flags & JUI_TEXT_WRAP_INDENT) ||
        text.find_first_of(L"\r\n") != text.npos) return JGE_OK;
    const auto leading = text.find_first_not_of(L" \t");
    const auto firstEnd = layout->lines.front().end;
    if (!leading || leading == text.npos || layout->byte[leading] >= firstEnd) return JGE_OK;
    DWRITE_HIT_TEST_METRICS hit{};
    float indent = 0, y = 0;
    if (FAILED(layout->native->HitTestTextPosition(uint32_t(leading), FALSE, &indent, &y, &hit)) ||
        indent <= 0 || indent >= desc.width * 0.75f) return JGE_OK;

    std::vector<JuiTextSpan> firstSpans, restSpans;
    for (size_t i = 0; i < desc.span_count; ++i) {
        const auto &span = desc.spans[i];
        if (span.start < firstEnd) {
            auto part = span;
            part.end = std::min(part.end, firstEnd);
            firstSpans.push_back(part);
        }
        if (span.end > firstEnd) {
            auto part = span;
            part.start = std::max(part.start, firstEnd) - firstEnd;
            part.end -= firstEnd;
            restSpans.push_back(part);
        }
    }
    auto head = desc;
    head.flags &= ~(JUI_TEXT_WRAP | JUI_TEXT_WRAP_INDENT);
    head.bytes = firstEnd;
    head.spans = firstSpans.data();
    head.span_count = firstSpans.size();
    JuiTextLayout *native = nullptr;
    auto status = jui_text_layout_create(format, &head, &native);
    if (status != JGE_OK) return status;
    std::unique_ptr<JuiTextLayout> first(native);
    auto tail = desc;
    tail.flags &= ~JUI_TEXT_WRAP_INDENT;
    tail.utf8 += firstEnd;
    tail.bytes -= firstEnd;
    tail.width -= indent;
    tail.spans = restSpans.data();
    tail.span_count = restSpans.size();
    tail.byte_limit -= first->info.retained_bytes;
    status = jui_text_layout_create(format, &tail, &native);
    if (status != JGE_OK) return status;
    first->continuation.reset(native);
    first->continuationX = indent;
    first->info.width = std::max(first->info.width, indent + native->info.width);
    first->info.height += native->info.height;
    first->info.lines += native->info.lines;
    first->info.retained_bytes += native->info.retained_bytes;
    layout = std::move(first);
    return JGE_OK;
}
}

JgeStatus jui_text_layout_create(const JuiTextFormat *format, const JuiTextLayoutDesc *desc, JuiTextLayout **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!format || !desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION ||
        desc->bytes > INT_MAX || (desc->span_count && !desc->spans) || !std::isfinite(desc->width) ||
        desc->width < 0 || !positive(desc->tab) || !positive(desc->line_height) ||
        !std::isfinite(desc->baseline) || desc->baseline < 0 || desc->baseline > desc->line_height)
        return JGE_INVALID_ARGUMENT;
    if (desc->byte_limit < sizeof(JuiTextLayout) || desc->bytes > desc->byte_limit - sizeof(JuiTextLayout))
        return JGE_LIMIT;
    auto *dw = factory();
    if (!dw) return JGE_PLATFORM_ERROR;
    try {
        std::wstring text;
        if (!wide(desc->utf8, desc->bytes, text)) return JGE_INVALID_ARGUMENT;
        if (text.size() + 1 > (desc->byte_limit - sizeof(JuiTextLayout)) / sizeof(uint32_t)) return JGE_LIMIT;
        auto layout = std::make_unique<JuiTextLayout>();
        layout->byte.resize(text.size() + 1);
        size_t unit = 0;
        for (uint32_t byte = 0; byte < desc->bytes;) {
            const auto lead = uint8_t(desc->utf8[byte]);
            layout->byte[unit++] = byte;
            if (lead >= 0xf0) layout->byte[unit++] = byte;
            byte += lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        }
        layout->byte[unit] = uint32_t(desc->bytes);
        layout->info.retained_bytes = sizeof(JuiTextLayout) + layout->byte.capacity() * sizeof(uint32_t);
        // Even a one-pixel column can produce at most one row per UTF-16
        // unit with this format. Keep the shaping box within that bound.
        const auto height = std::min<double>(double(desc->line_height) * (text.size() + 1), FLT_MAX);
        auto result = dw->CreateTextLayout(text.c_str(), uint32_t(text.size()), format->native.Get(),
            desc->width, float(height), &layout->native);
        if (SUCCEEDED(result)) result = layout->native->SetWordWrapping((desc->flags & JUI_TEXT_WRAP)
            ? DWRITE_WORD_WRAPPING_EMERGENCY_BREAK : DWRITE_WORD_WRAPPING_NO_WRAP);
        if (SUCCEEDED(result)) result = layout->native->SetIncrementalTabStop(desc->tab);
        if (SUCCEEDED(result)) result = layout->native->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, desc->line_height, desc->baseline);
        if (SUCCEEDED(result) && rightToLeft(text)) {
            result = layout->native->SetReadingDirection(DWRITE_READING_DIRECTION_RIGHT_TO_LEFT);
            if (SUCCEEDED(result)) result = layout->native->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        if (FAILED(result)) return status(result);
        const auto styled = style(*layout, *format, *desc);
        if (styled != JGE_OK) return styled;
        DWRITE_TEXT_METRICS metrics{};
        result = layout->native->GetMetrics(&metrics);
        // Width 0 asks for natural (unwrapped) width. DirectWrite still aligns
        // within the zero box, so a trailing-aligned right-to-left run would sit
        // at negative x. Shrink the box to the measured line so alignment is a
        // no-op and the run starts at the origin like any other unwrapped text.
        if (SUCCEEDED(result) && desc->width == 0 && metrics.widthIncludingTrailingWhitespace > 0 &&
            SUCCEEDED(result = layout->native->SetMaxWidth(metrics.widthIncludingTrailingWhitespace)))
            result = layout->native->GetMetrics(&metrics);
        if (FAILED(result)) return status(result);
        layout->info.width = metrics.widthIncludingTrailingWhitespace;
        layout->info.height = metrics.height;
        layout->info.lines = metrics.lineCount;
        const auto remaining = desc->byte_limit - layout->info.retained_bytes;
        if (metrics.lineCount > remaining / (sizeof(JuiTextLine) + sizeof(DWRITE_LINE_METRICS))) return JGE_LIMIT;
        DWRITE_LINE_METRICS single{};
        std::vector<DWRITE_LINE_METRICS> wrapped;
        if (metrics.lineCount > 1) wrapped.resize(metrics.lineCount);
        const auto rows = wrapped.empty() ? &single : wrapped.data();
        UINT32 count = 0;
        result = layout->native->GetLineMetrics(rows, metrics.lineCount, &count);
        if (FAILED(result)) return status(result);
        layout->lines.reserve(count);
        uint32_t start = 0;
        float y = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const auto end = start + rows[i].length;
            layout->lines.push_back({layout->byte[start], layout->byte[end], y, rows[i].height});
            y += rows[i].height;
            start = end;
        }
        layout->info.retained_bytes += layout->lines.capacity() * sizeof(JuiTextLine);
        layout->region_limit = desc->byte_limit - layout->info.retained_bytes;
        const auto hanging = wrapIndented(format, *desc, text, layout);
        if (hanging != JGE_OK && hanging != JGE_LIMIT && hanging != JGE_OUT_OF_MEMORY) return hanging;
        *out = layout.release();
        return JGE_OK;
    } catch (const std::bad_alloc &) { return JGE_OUT_OF_MEMORY; }
      catch (...) { return JGE_PLATFORM_ERROR; }
}

void jui_text_layout_destroy(JuiTextLayout *layout) { delete layout; }
