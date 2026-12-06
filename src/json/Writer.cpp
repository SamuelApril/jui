#include "Utf8.h"
#include <charconv>
#include <cmath>
#include <limits>
#include <string_view>

namespace {
using namespace jui::json;
enum Frame : uint8_t { object = 1, written = 2, needsValue = 4 };

bool ready(const JuiJsonWriter *w) {
    return w && w->status == JUI_JSON_OK && !w->finished && w->sink;
}
bool fail(JuiJsonWriter *w, JuiJsonStatus status) {
    w->status = status;
    return false;
}
bool write(JuiJsonWriter *w, std::string_view bytes) {
    if (bytes.empty()) return true;
    if (bytes.size() > w->max_bytes - w->bytes) return fail(w, JUI_JSON_LIMIT);
    if (!w->sink(w->context, bytes.data(), bytes.size())) return fail(w, JUI_JSON_SINK_ERROR);
    w->bytes += bytes.size();
    return true;
}

bool prefixValue(JuiJsonWriter *w) {
    if (!ready(w)) return false;
    if (!w->depth) {
        if (w->root_written) return fail(w, JUI_JSON_STATE);
        w->root_written = true;
        return true;
    }

    auto &frame = w->stack[w->depth - 1];
    if (frame & object) {
        if (!(frame & needsValue)) return fail(w, JUI_JSON_STATE);
        frame = object | written;
    } else {
        if ((frame & written) && !write(w, ",")) return false;
        frame = written;
    }
    return true;
}

bool quoted(JuiJsonWriter *w, const char *text, size_t length) {
    if (!text && length) return fail(w, JUI_JSON_INVALID_ARGUMENT);
    // At least the payload length must fit even if no escaping is required.
    if (length > w->max_bytes - w->bytes || length > size_t((std::numeric_limits<ptrdiff_t>::max)()))
        return fail(w, JUI_JSON_LIMIT);
    if (!length) return write(w, "\"\"");
    if (!write(w, "\"")) return false;

    constexpr char hex[] = "0123456789abcdef";
    const auto *end = text + length;
    const auto *chunk = text;
    for (auto *p = text; p != end;) {
        const auto byte = static_cast<uint8_t>(*p);
        if (byte >= 0x80) {
            const auto width = utf8Width(p, end);
            if (!width) return fail(w, JUI_JSON_ENCODING);
            p += width;
        } else if (byte < 0x20 || byte == '"' || byte == '\\') {
            if (!write(w, {chunk, size_t(p - chunk)})) return false;
            if (byte < 0x20) {
                const char escaped[] = {'\\', 'u', '0', '0', hex[byte >> 4], hex[byte & 0x0f]};
                if (!write(w, {escaped, sizeof(escaped)})) return false;
            } else {
                const char escaped[] = {'\\', char(byte)};
                if (!write(w, {escaped, sizeof(escaped)})) return false;
            }
            chunk = ++p;
        } else {
            ++p;
        }
    }
    return write(w, {chunk, size_t(end - chunk)}) && write(w, "\"");
}

template <class T> bool number(JuiJsonWriter *w, T value) {
    if (!ready(w)) return false;
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec != std::errc{}) return fail(w, JUI_JSON_LIMIT);
    return prefixValue(w) && write(w, {buffer, size_t(result.ptr - buffer)});
}
}

JuiJsonStatus jui_json_writer_init(JuiJsonWriter *w, JuiJsonSink sink, void *context, JuiJsonLimits limits) {
    if (!w) return JUI_JSON_INVALID_ARGUMENT;
    *w = {};
    if (!sink || limits.max_depth > JUI_JSON_MAX_DEPTH || limits.flags) {
        w->status = JUI_JSON_INVALID_ARGUMENT;
        return w->status;
    }
    w->sink = sink;
    w->context = context;
    w->max_bytes = limits.max_bytes ? limits.max_bytes : defaultBytes;
    w->max_depth = limits.max_depth ? limits.max_depth : JUI_JSON_MAX_DEPTH;
    return JUI_JSON_OK;
}
bool jui_json_begin(JuiJsonWriter *w, JuiJsonKind kind) {
    if (!ready(w)) return false;
    if (kind != JUI_JSON_ARRAY && kind != JUI_JSON_OBJECT) return fail(w, JUI_JSON_INVALID_ARGUMENT);
    if (w->depth == w->max_depth) return fail(w, JUI_JSON_LIMIT);
    if (!prefixValue(w) || !write(w, kind == JUI_JSON_OBJECT ? "{" : "[")) return false;
    w->stack[w->depth++] = kind == JUI_JSON_OBJECT ? uint8_t(object) : uint8_t(0);
    return true;
}
bool jui_json_end(JuiJsonWriter *w) {
    if (!ready(w)) return false;
    if (!w->depth || (w->stack[w->depth - 1] & needsValue)) return fail(w, JUI_JSON_STATE);
    if (!write(w, (w->stack[w->depth - 1] & object) ? "}" : "]")) return false;
    --w->depth;
    return true;
}
bool jui_json_key(JuiJsonWriter *w, const char *utf8, size_t bytes) {
    if (!ready(w)) return false;
    if (!w->depth) return fail(w, JUI_JSON_STATE);
    auto &frame = w->stack[w->depth - 1];
    if (!(frame & object) || (frame & needsValue)) return fail(w, JUI_JSON_STATE);
    if ((frame & written) && !write(w, ",")) return false;
    if (!quoted(w, utf8, bytes) || !write(w, ":")) return false;
    frame |= needsValue;
    return true;
}
bool jui_json_write_string(JuiJsonWriter *w, const char *utf8, size_t bytes) {
    return prefixValue(w) && quoted(w, utf8, bytes);
}
bool jui_json_write_bool(JuiJsonWriter *w, bool flag) {
    return prefixValue(w) && write(w, flag ? "true" : "false");
}
bool jui_json_write_i64(JuiJsonWriter *w, int64_t value) { return number(w, value); }
bool jui_json_write_u64(JuiJsonWriter *w, uint64_t value) { return number(w, value); }
bool jui_json_write_f64(JuiJsonWriter *w, double value) {
    if (!ready(w)) return false;
    if (!std::isfinite(value)) return fail(w, JUI_JSON_INVALID_ARGUMENT);
    return number(w, value);
}
bool jui_json_write_null(JuiJsonWriter *w) { return prefixValue(w) && write(w, "null"); }

JuiJsonStatus jui_json_finish(JuiJsonWriter *w) {
    if (!w || (!w->sink && w->status == JUI_JSON_OK)) return JUI_JSON_INVALID_ARGUMENT;
    if (w->status != JUI_JSON_OK || w->finished) return w->status;
    if (w->depth || !w->root_written) {
        fail(w, JUI_JSON_STATE);
        return w->status;
    }
    w->finished = true;
    return JUI_JSON_OK;
}
