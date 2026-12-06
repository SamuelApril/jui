#include "Utf8.h"
#include <charconv>
#include <cstring>
#include <limits>
#include <string_view>

namespace {
using namespace jui::json;
struct Cursor {
    const char *at, *end;
    uint32_t maxDepth, flags;
    JuiJsonStatus status = JUI_JSON_OK;
    bool fail(JuiJsonStatus error = JUI_JSON_SYNTAX) {
        status = error;
        return false;
    }
    bool take(char value) {
        if (at == end || *at != value) return false;
        ++at;
        return true;
    }
    bool starts(std::string_view value) const {
        return size_t(end - at) >= value.size() && std::memcmp(at, value.data(), value.size()) == 0;
    }
    bool space() {
        while (at != end) {
            switch (*at) {
            case ' ': case '\t': case '\n': case '\r': ++at; continue;
            default: break;
            }
            if (!(flags & JUI_JSON_ALLOW_COMMENTS) || *at != '/' || end - at < 2) return true;
            const bool line = at[1] == '/';
            if (!line && at[1] != '*') return true;
            at += 2;
            while (at != end) {
                if (line && (*at == '\r' || *at == '\n')) break;
                if (!line && starts("*/")) break;
                const auto width = utf8Width(at, end);
                if (!width || !*at) return fail(JUI_JSON_ENCODING);
                at += width;
            }
            if (!line) {
                if (at == end) return fail();
                at += 2;
            }
        }
        return true;
    }
};
bool digit(char ch) { return ch >= '0' && ch <= '9'; }
void digits(Cursor &c) { while (c.at != c.end && digit(*c.at)) ++c.at; }

bool hex4(Cursor &c, uint32_t &value) {
    value = 0;
    for (int i = 0; i < 4; ++i) {
        if (c.at == c.end) return c.fail();
        const char ch = *c.at;
        uint32_t n;
        if (digit(ch)) n = uint32_t(ch - '0');
        else if (ch >= 'a' && ch <= 'f') n = 10u + uint32_t(ch - 'a');
        else if (ch >= 'A' && ch <= 'F') n = 10u + uint32_t(ch - 'A');
        else return c.fail();
        value = value * 16 + n;
        ++c.at;
    }
    return true;
}

struct Discard { void operator()(const char *, size_t) const {} };
template <class Sink> bool string(Cursor &c, Sink output) {
    if (!c.take('"')) return c.fail();
    const auto *chunk = c.at;
    while (c.at != c.end) {
        const auto next = static_cast<uint8_t>(*c.at);
        if (next == '"') {
            output(chunk, size_t(c.at - chunk));
            ++c.at;
            return true;
        }
        if (next < 0x20) return c.fail();
        if (next != '\\') {
            if (next < 0x80) { ++c.at; continue; }
            const auto width = utf8Width(c.at, c.end);
            if (!width) return c.fail(JUI_JSON_ENCODING);
            c.at += width;
            continue;
        }
        output(chunk, size_t(c.at - chunk));
        ++c.at;
        if (c.at == c.end) return c.fail();
        char decoded[4];
        size_t width = 1;
        const char escaped = *c.at++;
        switch (escaped) {
        case '"': case '/': case '\\': decoded[0] = escaped; break;
        case 'b': decoded[0] = '\b'; break;
        case 'f': decoded[0] = '\f'; break;
        case 'n': decoded[0] = '\n'; break;
        case 'r': decoded[0] = '\r'; break;
        case 't': decoded[0] = '\t'; break;
        case 'u': {
            uint32_t codepoint;
            if (!hex4(c, codepoint)) return false;
            if (codepoint >= 0xd800 && codepoint <= 0xdbff) {
                if (!c.starts("\\u")) return c.fail(JUI_JSON_ENCODING);
                c.at += 2;
                uint32_t low;
                if (!hex4(c, low)) return false;
                if (low < 0xdc00 || low > 0xdfff) return c.fail(JUI_JSON_ENCODING);
                codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (low - 0xdc00);
            } else if (codepoint >= 0xdc00 && codepoint <= 0xdfff) {
                return c.fail(JUI_JSON_ENCODING);
            }
            width = encodeUtf8(codepoint, decoded);
            break;
        }
        default: --c.at; return c.fail();
        }
        output(decoded, width);
        chunk = c.at;
    }
    return c.fail();
}

bool number(Cursor &c) {
    c.take('-');
    if (!c.take('0')) {
        if (c.at == c.end || !digit(*c.at)) return c.fail();
        digits(c);
    }
    if (c.take('.')) {
        const auto first = c.at;
        digits(c);
        if (c.at == first) return c.fail();
    }
    if (c.take('e') || c.take('E')) {
        if (!c.take('+')) c.take('-');
        const auto first = c.at;
        digits(c);
        if (c.at == first) return c.fail();
    }
    return true;
}
bool literal(Cursor &c, std::string_view spelling) {
    for (const char ch : spelling)
        if (!c.take(ch)) return c.fail();
    return true;
}

JuiJsonKind value(Cursor &, uint32_t depth);

bool container(Cursor &c, uint32_t depth, char close, bool object) {
    if (depth == c.maxDepth) return c.fail(JUI_JSON_LIMIT);
    ++c.at; // Opening bracket.
    if (!c.space()) return false;
    if (c.take(close)) return true;
    for (;;) {
        if (object) {
            if (!string(c, Discard{}) || !c.space()) return false;
            if (!c.take(':')) return c.fail();
            if (!c.space()) return false;
        }
        if (!value(c, depth + 1) || !c.space()) return false;
        if (c.take(close)) return true;
        if (!c.take(',')) return c.fail();
        if (!c.space()) return false;
        if ((c.flags & JUI_JSON_ALLOW_TRAILING_COMMAS) && c.take(close)) return true;
    }
}

JuiJsonKind value(Cursor &c, uint32_t depth) {
    if (c.at != c.end) {
        switch (*c.at) {
        case '{': return container(c, depth, '}', true) ? JUI_JSON_OBJECT : JUI_JSON_MISSING;
        case '[': return container(c, depth, ']', false) ? JUI_JSON_ARRAY : JUI_JSON_MISSING;
        case '"': return string(c, Discard{}) ? JUI_JSON_STRING : JUI_JSON_MISSING;
        case 't': return literal(c, "true") ? JUI_JSON_BOOLEAN : JUI_JSON_MISSING;
        case 'f': return literal(c, "false") ? JUI_JSON_BOOLEAN : JUI_JSON_MISSING;
        case 'n': return literal(c, "null") ? JUI_JSON_NULL : JUI_JSON_MISSING;
        default:
            if (*c.at == '-' || digit(*c.at)) return number(c) ? JUI_JSON_NUMBER : JUI_JSON_MISSING;
        }
    }
    c.fail();
    return JUI_JSON_MISSING;
}

Cursor fromValue(JuiJsonValue v) {
    return {v.utf8, v.utf8 + v.bytes, JUI_JSON_MAX_DEPTH, v.flags};
}
bool keyMatches(JuiJsonValue token, std::string_view name) {
    auto c = fromValue(token);
    size_t compared = 0;
    bool matches = true;
    const auto compare = [&](const char *bytes, size_t length) {
        if (!matches || !length) return;
        matches = length <= name.size() - compared &&
            std::memcmp(bytes, name.data() + compared, length) == 0;
        if (matches) compared += length;
    };
    return string(c, compare) && matches && compared == name.size();
}
template <class T> bool readNumber(JuiJsonValue v, T *out) {
    if (!out || v.kind != JUI_JSON_NUMBER || !v.utf8 || !v.bytes) return false;
    T parsed{};
    const auto *end = v.utf8 + v.bytes;
    const auto result = std::from_chars(v.utf8, end, parsed);
    if (result.ec != std::errc{} || result.ptr != end) return false;
    *out = parsed;
    return true;
}
}

JuiJsonStatus jui_json_read(const char *utf8, size_t bytes, JuiJsonLimits limits,
                           JuiJsonValue *out, size_t *error_offset) {
    if (error_offset) *error_offset = 0;
    if (out) *out = {};
    if (!out || (!utf8 && bytes) || limits.max_depth > JUI_JSON_MAX_DEPTH ||
        (limits.flags & ~(uint32_t(JUI_JSON_ALLOW_COMMENTS) | JUI_JSON_ALLOW_TRAILING_COMMAS)))
        return JUI_JSON_INVALID_ARGUMENT;
    if (!limits.max_bytes) limits.max_bytes = defaultBytes;
    if (bytes > limits.max_bytes || bytes > size_t((std::numeric_limits<ptrdiff_t>::max)())) {
        if (error_offset && bytes > limits.max_bytes) *error_offset = limits.max_bytes;
        return JUI_JSON_LIMIT;
    }
    if (!bytes) return JUI_JSON_SYNTAX;
    Cursor c{utf8, utf8 + bytes, limits.max_depth ? limits.max_depth : JUI_JSON_MAX_DEPTH, limits.flags};
    // Some file producers add a UTF-8 BOM. Writer output never adds one.
    if (c.starts("\xef\xbb\xbf")) c.at += 3;
    c.space();
    const auto first = c.at;
    const auto kind = c.status == JUI_JSON_OK ? value(c, 0) : JUI_JSON_MISSING;
    const auto last = c.at;
    if (kind && c.space() && c.at != c.end) c.fail();
    if (c.status == JUI_JSON_OK)
        *out = {first, size_t(last - first), kind, limits.flags};
    else if (error_offset)
        *error_offset = size_t(c.at - utf8);
    return c.status;
}

bool jui_json_iterate(JuiJsonValue container, JuiJsonIterator *out) {
    if (!out) return false;
    *out = {};
    if (!container.utf8 || container.bytes < 2 ||
        (container.kind != JUI_JSON_ARRAY && container.kind != JUI_JSON_OBJECT)) return false;
    *out = {container, 1};
    return true;
}
bool jui_json_next(JuiJsonIterator *iterator, JuiJsonValue *key, JuiJsonValue *out) {
    if (!out || out == key) return false;
    *out = {};
    if (key) *key = {};
    if (!iterator || !iterator->container.utf8 || iterator->offset >= iterator->container.bytes) return false;
    const auto container = iterator->container;
    auto c = fromValue(container);
    c.at += iterator->offset;
    // Both the next member and the separator were certified by jui_json_read.
    if (!c.space() || c.at == c.end || *c.at == '}' || *c.at == ']') return false;
    JuiJsonValue name{};
    if (container.kind == JUI_JSON_OBJECT) {
        const auto first = c.at;
        if (!string(c, Discard{})) return false;
        name = {first, size_t(c.at - first), JUI_JSON_STRING, c.flags};
        if (!c.space() || !c.take(':') || !c.space()) return false;
    }
    const auto first = c.at;
    const auto kind = value(c, 0);
    if (!kind) return false;
    const auto last = c.at;
    if (!c.space()) return false;
    if (!c.take(',')) c.at = c.end;
    iterator->offset = size_t(c.at - container.utf8);
    if (key) *key = name;
    *out = {first, size_t(last - first), kind, c.flags};
    return true;
}

bool jui_json_find(JuiJsonValue object, const char *key, size_t bytes, JuiJsonValue *out) {
    if (!out) return false;
    *out = {};
    JuiJsonIterator it{};
    if ((!key && bytes) || object.kind != JUI_JSON_OBJECT || !jui_json_iterate(object, &it)) return false;
    const auto name = bytes ? std::string_view(key, bytes) : std::string_view{};
    JuiJsonValue candidate{}, item{};
    while (jui_json_next(&it, &candidate, &item))
        if (keyMatches(candidate, name)) *out = item;
    return out->kind != JUI_JSON_MISSING;
}

bool jui_json_string(JuiJsonValue v, char *out, size_t capacity, size_t *bytes) {
    if (bytes) *bytes = 0;
    if (v.kind != JUI_JSON_STRING || !v.utf8 || v.bytes < 2) return false;
    size_t needed = 0;
    auto c = fromValue(v);
    if (!string(c, [&](const char *, size_t count) { needed += count; }) || c.at != c.end) return false;
    if (bytes) *bytes = needed;
    if (!out) return true;
    if (capacity < needed) return false;
    c = fromValue(v);
    return string(c, [&](const char *chunk, size_t count) {
        if (!count) return;
        std::memcpy(out, chunk, count);
        out += count;
    });
}

bool jui_json_bool(JuiJsonValue v, bool *out) {
    if (!out || v.kind != JUI_JSON_BOOLEAN) return false;
    *out = v.bytes == 4;
    return true;
}
bool jui_json_i64(JuiJsonValue v, int64_t *out) { return readNumber(v, out); }
bool jui_json_u64(JuiJsonValue v, uint64_t *out) { return readNumber(v, out); }
bool jui_json_f64(JuiJsonValue v, double *out) { return readNumber(v, out); }
