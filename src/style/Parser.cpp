#include "Stylesheet.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <memory>

// JSS compiler: bounded source text to immutable typed rules and a resolved
// token table. Property names follow CSS where CSS has one (background,
// color, padding, border, opacity, font-size); JUI-specific ideas use plain
// words (radius, shadow, backdrop, layout, fill). See docs/jui/stylesheets.md.
namespace jui {
namespace {
bool space(char c) noexcept { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f'; }
bool start(char c) noexcept { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-'; }
bool part(char c) noexcept { return start(c) || (c >= '0' && c <= '9'); }
std::string_view trim(std::string_view s) noexcept {
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}
struct Failure { size_t at; const char *message; };
struct RawValue { std::string text; size_t at = 0; };
struct RawRule { Selector selector; std::array<RawValue, stylePropertyCount> values; };
struct Token { std::string name; RawValue value; };
constexpr std::array<const char *, stylePropertyCount> properties{
    "background", "color", "width", "gap", "layout", "padding", "fill", "align", "columns", "span",
    "radius", "border", "shadow", "opacity", "backdrop", "font-size", "font-weight", "font", "align-items",
    "transition", "height"
};
// Root tokens per sheet: a safety budget. Juicer's one application theme
// names a role per painted surface (264 in December 2026), so allow room.
constexpr size_t maxTokens = 512;

// Split a value on top-level spaces or commas, keeping function arguments together.
std::vector<std::string_view> words(std::string_view value, char separator) {
    std::vector<std::string_view> out;
    unsigned depth = 0;
    size_t begin = 0;
    for (size_t i = 0; i <= value.size(); ++i) {
        const char c = i < value.size() ? value[i] : separator;
        if (c == '(') ++depth;
        else if (c == ')' && depth) --depth;
        const bool split = !depth && (separator == ' ' ? space(c) : c == separator);
        if (split || i == value.size()) {
            const auto item = trim(value.substr(begin, i - begin));
            if (!item.empty()) out.push_back(item);
            begin = i + 1;
        }
    }
    return out;
}
// The arguments of name(...), or an empty optional-like flag when absent.
bool function(std::string_view value, std::string_view name, std::string_view &arguments) noexcept {
    if (value.size() < name.size() + 2 || value.substr(0, name.size()) != name || value[name.size()] != '(' ||
        value.back() != ')') return false;
    arguments = trim(value.substr(name.size() + 1, value.size() - name.size() - 2));
    return true;
}

// Logical lengths: "12dp", or a bare 0. Signed lengths are for offsets.
float length(std::string_view value, size_t position, bool automatic, bool sign = false, float limit = 8192) {
    if (automatic && value == "auto") return 0;
    const bool dp = value.size() > 2 && value.substr(value.size() - 2) == "dp";
    if (dp) value.remove_suffix(2);
    float size = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), size);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || !std::isfinite(size) ||
        (!sign && size < 0) || std::abs(size) > limit || (!dp && size != 0) || (automatic && size == 0))
        throw Failure{position, "Expected a length in dp (for example 8dp), or 0"};
    return size;
}
float number(std::string_view value, size_t position, float low, float high) {
    float result = 0;
    const bool percent = !value.empty() && value.back() == '%';
    if (percent) value.remove_suffix(1);
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (percent) result /= 100;
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || !std::isfinite(result) ||
        result < low || result > high)
        throw Failure{position, "Number out of range"};
    return result;
}
Color color(std::string_view value, size_t position) {
    if (value == "transparent") return 0;
    Color out = 0;
    if (value.size() > 9 || !parseColor(std::string(value).c_str(), out))
        throw Failure{position, "Expected a color: #RGB, #RGBA, #RRGGBB, #RRGGBBAA or transparent"};
    return out;
}
bool isColor(std::string_view value) noexcept { return value == "transparent" || (!value.empty() && value[0] == '#'); }

uint8_t gridCount(std::string_view value, size_t position) {
    uint32_t count = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), count);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || !count || count > maxColumns)
        throw Failure{position, "Expected a whole number from 1 to 64"};
    return uint8_t(count);
}

void background(StyleValues &out, std::string_view value, size_t position) {
    std::string_view arguments;
    if (!function(value, "linear-gradient", arguments)) {
        out.background = color(value, position);
        out.hasGradient = false;
        return;
    }
    // linear-gradient([<angle>deg,] <from>, <to>): two stops, CSS direction.
    auto parts = words(arguments, ',');
    float angle = 180;
    if (parts.size() == 3) {
        auto first = parts[0];
        if (first.size() < 4 || first.substr(first.size() - 3) != "deg") throw Failure{position, "Gradient angle needs deg"};
        angle = number(first.substr(0, first.size() - 3), position, -3600, 3600);
        parts.erase(parts.begin());
    }
    if (parts.size() != 2) throw Failure{position, "linear-gradient takes an optional angle and two colors"};
    out.background = color(parts[0], position);
    out.gradient = color(parts[1], position);
    out.angle = angle;
    out.hasGradient = true;
}

// A CSS time: "150ms" or ".15s", at most ten seconds.
uint16_t milliseconds(std::string_view value, size_t position) {
    float scale = 0;
    if (value.size() > 2 && value.substr(value.size() - 2) == "ms") { scale = 1; value.remove_suffix(2); }
    else if (value.size() > 1 && value.back() == 's') { scale = 1000; value.remove_suffix(1); }
    if (!scale) throw Failure{position, "Expected a time in ms or s (for example 160ms)"};
    return uint16_t(std::lround(number(value, position, 0, 10000 / scale) * scale));
}
// transition: [all] <time> [<easing>] | none. Every paint property of the
// item animates: colors, gradient stops, border, radius, shadow, opacity.
void transition(StyleValues &out, std::string_view value, size_t position) {
    out.transition = 0;
    out.easing = Easing::ease;
    if (value == "none") return;
    auto parts = words(value, ' ');
    if (!parts.empty() && parts[0] == "all") parts.erase(parts.begin());
    if (parts.empty() || parts.size() > 2) throw Failure{position, "transition takes a time and an optional easing, or none"};
    out.transition = milliseconds(parts[0], position);
    if (parts.size() == 1) return;
    struct Named { const char *name; Easing easing; };
    constexpr Named names[]{{"ease", Easing::ease}, {"linear", Easing::linear}, {"ease-in", Easing::easeIn},
        {"ease-out", Easing::easeOut}, {"ease-in-out", Easing::easeInOut}, {"spring", Easing::spring}};
    for (const auto &named : names)
        if (parts[1] == named.name) { out.easing = named.easing; return; }
    throw Failure{position, "Expected ease, linear, ease-in, ease-out, ease-in-out or spring"};
}

void setValue(StyleValues &out, uint32_t property, std::string_view value, size_t position) {
    switch (property) {
    case backgroundProperty: background(out, value, position); break;
    case textProperty: out.text = color(value, position); break;
    case widthProperty: out.width = length(value, position, true); break;
    case heightProperty: out.controlHeight = length(value, position, true); break;
    case gapProperty: out.gap = length(value, position, false); break;
    case paddingProperty: {
        // One value for all sides, or vertical then horizontal as in CSS.
        const auto parts = words(value, ' ');
        if (parts.empty() || parts.size() > 2) throw Failure{position, "padding takes one or two lengths"};
        out.padY = length(parts[0], position, false);
        out.padX = parts.size() == 2 ? length(parts[1], position, false) : out.padY;
        break;
    }
    case layoutProperty:
        if (value == "column") out.flow = Flow::column;
        else if (value == "row") out.flow = Flow::row;
        else if (value == "grid") out.flow = Flow::grid;
        else if (value == "stack") out.flow = Flow::stack;
        else throw Failure{position, "Expected column, row, grid or stack"};
        break;
    case fillProperty:
        if (value != "true" && value != "false") throw Failure{position, "Expected true or false"};
        out.fill = value == "true";
        break;
    case alignProperty:
        if (value != "start" && value != "end") throw Failure{position, "Expected start or end"};
        out.alignEnd = value == "end";
        break;
    case itemsProperty:
        if (value == "start") out.items = Items::start;
        else if (value == "center") out.items = Items::center;
        else if (value == "end") out.items = Items::end;
        else throw Failure{position, "Expected start, center or end"};
        break;
    case columnsProperty: out.columns = gridCount(value, position); break;
    case spanProperty: out.span = gridCount(value, position); break;
    case radiusProperty: out.radius = length(value, position, false, false, 1024); break;
    case borderProperty: {
        if (value == "none") { out.borderWidth = 0; out.border = 0; break; }
        const auto parts = words(value, ' ');
        if (parts.size() != 2) throw Failure{position, "border takes a width and a color, or none"};
        const bool colorFirst = isColor(parts[0]);
        out.borderWidth = length(parts[colorFirst ? 1 : 0], position, false, false, 64);
        out.border = color(parts[colorFirst ? 0 : 1], position);
        break;
    }
    case shadowProperty: {
        // x y blur [spread] color, as CSS box-shadow with one layer.
        if (value == "none") { out.shadow = 0; out.shadowX = out.shadowY = out.shadowBlur = out.shadowSpread = 0; break; }
        const auto parts = words(value, ' ');
        if (parts.size() < 4 || parts.size() > 5 || !isColor(parts.back()))
            throw Failure{position, "shadow takes x y blur [spread] color, or none"};
        out.shadowX = length(parts[0], position, false, true, 512);
        out.shadowY = length(parts[1], position, false, true, 512);
        out.shadowBlur = length(parts[2], position, false, false, 256);
        out.shadowSpread = parts.size() == 5 ? length(parts[3], position, false, true, 256) : 0;
        out.shadow = color(parts.back(), position);
        break;
    }
    case opacityProperty: out.opacity = number(value, position, 0, 1); break;
    case backdropProperty: {
        std::string_view arguments;
        if (value == "none") { out.backdrop = Backdrop::none; out.backdropRadius = 0; }
        // Bare glass is clear liquid glass: a sharp, refracted backdrop. glass(<dp>)
        // frosts it first with a blur of that radius.
        else if (value == "glass") { out.backdrop = Backdrop::glass; out.backdropRadius = 0; }
        else if (function(value, "glass", arguments)) {
            out.backdrop = Backdrop::glass;
            out.backdropRadius = length(arguments, position, false, false, 128);
        } else if (function(value, "blur", arguments)) {
            out.backdrop = Backdrop::blur;
            out.backdropRadius = length(arguments, position, false, false, 128);
        } else throw Failure{position, "backdrop takes none, blur(<dp>), glass or glass(<dp>)"};
        break;
    }
    case fontSizeProperty: out.fontSize = length(value, position, false, false, 96); break;
    case fontWeightProperty: {
        struct Named { const char *name; uint16_t weight; };
        constexpr Named names[]{{"normal", 400}, {"medium", 500}, {"semibold", 600}, {"bold", 700}};
        uint16_t weight = 0;
        for (const auto &named : names) if (value == named.name) weight = named.weight;
        if (!weight) weight = uint16_t(number(value, position, 100, 900));
        out.fontWeight = weight;
        break;
    }
    case fontProperty:
        if (value == "ui") out.fontFamily = Family::ui;
        else if (value == "mono") out.fontFamily = Family::mono;
        else throw Failure{position, "Expected ui or mono"};
        break;
    case transitionProperty: transition(out, value, position); break;
    }
    if (property == fontSizeProperty && out.fontSize < 6) throw Failure{position, "font-size is at least 6dp"};
    out.mask |= property;
}

// Parsing has no external IO, recursion through grammar, or per-frame work.
class Parser {
    std::string_view source;
    size_t at = 0, declarations = 0;
    std::vector<Token> tokens;
    std::vector<RawRule> raw;
    std::vector<std::pair<std::string, RawValue>> windowValues;
    [[noreturn]] void fail(const char *message) const { throw Failure{at, message}; }
    char peek() const noexcept { return at < source.size() ? source[at] : '\0'; }
    bool consume(char c) noexcept { if (peek() != c) return false; ++at; return true; }
    void skip() {
        for (;;) {
            while (space(peek())) ++at;
            if (source.substr(at, 2) != "/*") return;
            const auto end = source.find("*/", at + 2);
            if (end == std::string_view::npos) fail("Unterminated comment");
            at = end + 2;
        }
    }
    void expect(char c, const char *message) { skip(); if (!consume(c)) fail(message); }
    std::string identifier() {
        const auto begin = at;
        if (!start(peek())) fail("Expected an ASCII identifier");
        while (part(peek())) ++at;
        if (at - begin > 63) fail("Identifier exceeds 63 bytes");
        return std::string(source.substr(begin, at - begin));
    }
    Selector selector() {
        Selector result;
        bool any = consume('*');
        if (!any && start(peek())) {
            // "code" names the monospace text line declared with jui_code.
            static constexpr const char *kinds[] = {"column", "section", "row", "grid", "scroll",
                "title", "text", "value", "button", "checkbox", "input", "choice", "list", "code", "container", "table", "tabs", "tree", "divider", "slot"};
            static_assert(std::size(kinds) == size_t(Kind::slot) + 1);
            const auto name = identifier();
            for (int i = 0; i < int(std::size(kinds)); ++i)
                if (name == kinds[i]) result.kind = i;
            // A text area is a multi-line input with its own element name.
            if (name == "text_area") result.kind = textAreaElement;
            if (result.kind < 0) fail("Unknown JUI element type");
            result.specificity = 1;
            any = true;
        }
        for (;;) {
            if (consume('.')) {
                if (result.classCount == result.classes.size()) fail("At most four classes per selector");
                result.classes[result.classCount++] = identifier();
                result.specificity += 16;
            } else if (consume('#')) {
                if (!result.id.empty()) fail("At most one ID per selector");
                result.id = identifier();
                result.specificity += 256;
            } else if (consume(':')) {
                static constexpr const char *states[] = {"hover", "pressed", "focus", "disabled",
                    "enabled", "checked", "unchecked", "selected", "focus-visible"};
                const auto name = identifier();
                uint16_t flag = 0;
                for (unsigned i = 0; i < std::size(states); ++i)
                    if (name == states[i]) flag = uint16_t(1u << i);
                if (!flag || (result.states & flag)) fail("Unsupported or duplicate pseudo-state");
                result.states |= flag;
                result.specificity += 16;
            } else break;
            any = true;
        }
        if (!any) fail("Expected a type, class, ID or universal selector");
        std::sort(result.classes.begin(), result.classes.begin() + result.classCount);
        return result;
    }
    RawValue value() {
        skip();
        RawValue result{{}, at};
        unsigned depth = 0;
        while (peek() && peek() != ';') {
            if (peek() == '{' || peek() == '}') fail("Expected ';' after declaration");
            if (source.substr(at, 2) == "/*") {
                skip();
                result.text += ' ';
                continue;
            }
            const auto c = source[at++];
            if (c == '(' && ++depth > 16) fail("Value nesting exceeds 16");
            if (c == ')') {
                if (!depth) fail("Unbalanced value parentheses");
                --depth;
            }
            result.text += c;
            if (result.text.size() > 160) fail("Value exceeds 160 bytes");
        }
        if (depth) fail("Unbalanced value parentheses");
        expect(';', "Expected ';' after declaration");
        result.text = trim(result.text);
        if (result.text.empty()) fail("Expected a property value");
        return result;
    }
    // Substitute every var(--name[, fallback]) in a value, at any position,
    // so tokens compose inside gradients, borders and shadows.
    std::string resolve(std::string_view text, size_t position, std::vector<bool> &active, unsigned depth = 0) const {
        if (depth == 16) throw Failure{position, "Token references nest more than 16 levels"};
        std::string out;
        for (;;) {
            const auto found = text.find("var(");
            if (found == std::string_view::npos) { out.append(text); break; }
            out.append(text.substr(0, found));
            size_t close = found + 4;
            for (unsigned level = 1; close < text.size(); ++close) {
                if (text[close] == '(') ++level;
                else if (text[close] == ')' && !--level) break;
            }
            if (close >= text.size()) throw Failure{position, "Unbalanced var()"};
            const auto inner = trim(text.substr(found + 4, close - found - 4));
            const auto comma = inner.find(',');
            const auto name = trim(inner.substr(0, comma));
            if (name.size() <= 2 || name.substr(0, 2) != "--" || !validStyleNames(name, false))
                throw Failure{position, "var() requires a --token name"};
            const auto token = std::find_if(tokens.begin(), tokens.end(), [&](const Token &t) { return t.name == name; });
            if (token != tokens.end()) {
                const auto index = size_t(token - tokens.begin());
                if (active[index]) throw Failure{position, "Cyclic token reference"};
                active[index] = true;
                out += resolve(token->value.text, token->value.at, active, depth + 1);
                active[index] = false;
            } else if (comma != std::string_view::npos) {
                out += resolve(trim(inner.substr(comma + 1)), position, active, depth + 1);
            } else throw Failure{position, "Unknown token without fallback"};
            text.remove_prefix(close + 1);
        }
        if (out.size() > 512) throw Failure{position, "Resolved value exceeds 512 bytes"};
        return std::string(trim(out));
    }
    std::string resolve(std::string_view text, size_t position) const {
        std::vector<bool> active(tokens.size());
        return resolve(text, position, active);
    }
public:
    explicit Parser(std::string_view input) : source(input) {}
    void parse(JuiStylesheet &sheet) {
        if (source.substr(0, 3) == "\xef\xbb\xbf") at = 3;
        skip();
        while (at < source.size()) {
            bool root = source.substr(at, 5) == ":root";
            // "window" names the top-level window itself: its background
            // and its system material (backdrop: mica | acrylic | tabbed).
            const bool window = source.substr(at, 6) == "window" && !part(at + 6 < source.size() ? source[at + 6] : ' ');
            std::vector<Selector> selectors;
            if (root) at += 5;
            else if (window) at += 6;
            else {
                do {
                    skip();
                    if (selectors.size() == 8) fail("At most eight selectors per list");
                    selectors.push_back(selector());
                    skip();
                } while (consume(','));
            }
            expect('{', "Expected '{'; combinators and at-rules are not supported");
            RawRule rule;
            skip();
            while (!consume('}')) {
                if (++declarations > 2048) fail("Stylesheet exceeds 2048 declarations");
                const auto name = identifier();
                expect(':', "Expected ':' after property name");
                auto parsed = value();
                if (window) {
                    if (name != "background" && name != "backdrop") throw Failure{parsed.at, "window accepts background and backdrop"};
                    windowValues.push_back({name, std::move(parsed)});
                } else if (root) {
                    if (name.size() <= 2 || name.substr(0, 2) != "--") fail(":root accepts --name token declarations only");
                    auto found = std::find_if(tokens.begin(), tokens.end(), [&](const Token &t) { return t.name == name; });
                    if (found == tokens.end()) {
                        if (tokens.size() == maxTokens) fail("At most 512 root tokens");
                        tokens.push_back({name, std::move(parsed)});
                    } else found->value = std::move(parsed);
                } else {
                    const auto property = std::find_if(properties.begin(), properties.end(),
                        [&](const char *known) { return name == known; });
                    if (property == properties.end()) throw Failure{parsed.at, "Unsupported JSS property"};
                    rule.values[size_t(property - properties.begin())] = std::move(parsed);
                }
                skip();
            }
            for (auto &selected : selectors) {
                if (raw.size() == maxStyleRules) fail("Stylesheet exceeds 512 selectors");
                rule.selector = std::move(selected);
                raw.push_back(rule);
            }
            skip();
        }
        // Resolve after parsing so tokens can refer forward. Even unused cycles
        // are diagnosed, preventing a later rule edit from revealing a bad token.
        sheet.tokens.reserve(tokens.size());
        for (const auto &token : tokens)
            sheet.tokens.push_back({token.name.substr(2), resolve(token.value.text, token.value.at)});
        std::sort(sheet.tokens.begin(), sheet.tokens.end());
        themePalette(sheet);
        for (const auto &[name, entry] : windowValues) {
            const auto text = resolve(entry.text, entry.at);
            if (name == "background") {
                sheet.windowBackground = color(text, entry.at);
                sheet.hasWindowBackground = true;
            } else if (std::string_view arguments; text == "liquid" || function(text, "liquid", arguments)) {
                // liquid or liquid(<radius>): a floating glass slab.
                sheet.windowBackdrop = WindowBackdrop::liquid;
                sheet.windowRadius = text == "liquid" ? 26.f : length(arguments, entry.at, false, false, 256);
            } else {
                struct Named { const char *name; WindowBackdrop material; };
                constexpr Named names[]{{"none", WindowBackdrop::none}, {"mica", WindowBackdrop::mica},
                    {"acrylic", WindowBackdrop::acrylic}, {"tabbed", WindowBackdrop::tabbed}};
                const auto found = std::find_if(std::begin(names), std::end(names), [&](const Named &n) { return text == n.name; });
                if (found == std::end(names)) throw Failure{entry.at, "window backdrop takes none, mica, acrylic, tabbed, liquid or liquid(<dp>)"};
                sheet.windowBackdrop = found->material;
            }
        }
        sheet.rules.reserve(raw.size());
        for (auto &item : raw) {
            StyleRule rule{std::move(item.selector), {}};
            for (size_t i = 0; i < stylePropertyCount; ++i) {
                if (item.values[i].text.empty()) continue;
                const auto &rawValue = item.values[i];
                const auto property = uint32_t(1u << i);
                if ((property & layoutProperties) && (rule.selector.states & dynamicStates))
                    throw Failure{rawValue.at, "Interaction selectors accept paint properties only"};
                setValue(rule.values, property, resolve(rawValue.text, rawValue.at), rawValue.at);
            }
            sheet.dynamic |= (rule.selector.states & dynamicStates) != 0;
            sheet.rules.push_back(std::move(rule));
        }
    }
};
}

bool validStyleNames(std::string_view names, bool classes) noexcept {
    if (!classes) {
        if (names.empty()) return true;
        return names.size() <= 63 && start(names.front()) &&
            std::all_of(names.begin(), names.end(), [](char c) { return part(c); });
    }
    unsigned count = 0;
    while (!(names = trim(names)).empty()) {
        if (++count > 8 || !start(names.front())) return false;
        size_t length = 0;
        while (length < names.size() && part(names[length])) ++length;
        if (!length || length > 63 || (length < names.size() && !space(names[length]))) return false;
        names.remove_prefix(length);
    }
    return true;
}
// Palette roles are ordinary tokens. A sheet that defines them themes every
// control JUI draws itself, so applications keep no colors in code.
void themePalette(JuiStylesheet &sheet) {
    struct Role { const char *name; Color Palette::*slot; };
    static constexpr Role roles[]{{"window", &Palette::window}, {"surface", &Palette::button},
        {"field", &Palette::value}, {"text", &Palette::text}, {"muted", &Palette::sectionText},
        {"disabled", &Palette::disabledText}, {"border", &Palette::border}, {"focus", &Palette::focus},
        {"accent", &Palette::accent}};
    for (uint16_t i = 0; i < std::size(roles); ++i) {
        const auto value = token(&sheet, roles[i].name);
        Color parsed = 0;
        if (!value || !parseColor(value, parsed)) continue;
        sheet.palette.*roles[i].slot = parsed;
        sheet.paletteMask |= uint16_t(1u << i);
    }
}
void themePalette(const JuiStylesheet *sheet, Palette &palette) noexcept {
    if (!sheet || !sheet->paletteMask) return;
    Color Palette::*const slots[]{&Palette::window, &Palette::button, &Palette::value, &Palette::text,
        &Palette::sectionText, &Palette::disabledText, &Palette::border, &Palette::focus, &Palette::accent};
    for (size_t i = 0; i < std::size(slots); ++i)
        if (sheet->paletteMask & (1u << i)) palette.*slots[i] = sheet->palette.*slots[i];
    palette.window |= 255; // A role for controls; the window rule owns translucency.
}
const char *token(const JuiStylesheet *sheet, std::string_view name) noexcept {
    if (!sheet) return nullptr;
    const auto found = std::lower_bound(sheet->tokens.begin(), sheet->tokens.end(), name,
        [](const auto &entry, std::string_view key) { return std::string_view(entry.first) < key; });
    return found != sheet->tokens.end() && found->first == name ? found->second.c_str() : nullptr;
}
bool operator==(const Selector &a, const Selector &b) noexcept {
    return a.kind == b.kind && a.classes == b.classes && a.id == b.id && a.states == b.states &&
           a.specificity == b.specificity && a.classCount == b.classCount;
}
bool operator==(const StyleValues &a, const StyleValues &b) noexcept {
    return a.mask == b.mask && a.background == b.background && a.text == b.text && sameLayout(a, b) &&
           samePaint(a, b) && a.hasBackground == b.hasBackground && a.hasText == b.hasText &&
           a.stateBackground == b.stateBackground;
}
bool operator==(const StyleRule &a, const StyleRule &b) noexcept { return a.selector == b.selector && a.values == b.values; }
void retain(JuiStylesheet *sheet) noexcept { if (sheet) sheet->references.fetch_add(1, std::memory_order_relaxed); }
uint64_t styleBytes(const JuiStylesheet *sheet) noexcept {
    if (!sheet) return 0;
    uint64_t bytes = sizeof(*sheet) + sheet->rules.capacity() * sizeof(StyleRule) +
        sheet->tokens.capacity() * sizeof(sheet->tokens[0]);
    for (const auto &rule : sheet->rules) {
        bytes += rule.selector.id.capacity() + 1;
        for (const auto &name : rule.selector.classes) bytes += name.capacity() + 1;
    }
    for (const auto &[name, value] : sheet->tokens) bytes += name.capacity() + value.capacity() + 2;
    return bytes;
}
}

int jui_stylesheet_parse(const char *source, size_t bytes, JuiStylesheet **out, JuiStyleDiagnostic *diagnostic) {
    if (diagnostic) *diagnostic = {};
    if (!out) return JUI_INVALID_VIEW;
    *out = nullptr;
    try {
        if ((!source && bytes) || bytes > jui::maxStyleBytes) throw jui::Failure{0, "Source is null or exceeds 256 KiB"};
        const std::string_view input(source ? source : "", bytes);
        if (input.find('\0') != std::string_view::npos) throw jui::Failure{input.find('\0'), "Embedded NUL is not supported"};
        auto sheet = std::make_unique<JuiStylesheet>();
        jui::Parser(input).parse(*sheet);
        *out = sheet.release();
        return JUI_OK;
    } catch (const jui::Failure &error) {
        if (diagnostic) {
            diagnostic->line = diagnostic->column = 1;
            for (size_t i = 0; source && i < std::min(error.at, bytes); ++i) {
                if (source[i] == '\n') { ++diagnostic->line; diagnostic->column = 1; }
                else ++diagnostic->column;
            }
            std::snprintf(diagnostic->message, sizeof(diagnostic->message), "%s", error.message);
        }
        return JUI_INVALID_VIEW;
    } catch (...) {
        if (diagnostic) std::snprintf(diagnostic->message, sizeof(diagnostic->message), "Stylesheet allocation failed");
        return JUI_PLATFORM_ERROR;
    }
}
void jui_stylesheet_release(JuiStylesheet *sheet) {
    if (sheet && sheet->references.fetch_sub(1, std::memory_order_acq_rel) == 1) delete sheet;
}
