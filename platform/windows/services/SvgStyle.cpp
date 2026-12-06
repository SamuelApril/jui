// Applies an SVG <style> sheet as presentation attributes.
//
// Direct2D's ID2D1SvgDocument drops <style> elements and class selectors,
// so icons exported by design tools (Illustrator writes `.st0 { fill: none;
// stroke: ... }`) render with the default black fill: outlined rectangles
// become solid squares and strokes become blobs. This pass runs only when
// the markup contains "<style", rewrites it once into a scratch string and
// leaves every other SVG on the original zero-copy path.
#include "SvgStyle.h"
#include <cstdint>
#include <vector>

namespace jui::detail {
namespace {
constexpr size_t ruleLimit = 512;

struct Declaration { std::string property, value; };
struct Selector { std::string type, cls; uint32_t specificity; };
struct Rule { Selector selector; std::vector<Declaration> declarations; uint32_t order; };

bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
bool nameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == ':';
}
std::string_view trim(std::string_view text) {
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    return text;
}

// `2px` -> `2`: Direct2D reads unit-less user units for lengths.
std::string attributeValue(std::string_view value) {
    value = trim(value);
    if (value.size() > 2 && value.substr(value.size() - 2) == "px") {
        const auto number = value.substr(0, value.size() - 2);
        bool numeric = !number.empty();
        for (const char c : number) numeric = numeric && ((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+');
        if (numeric) value = number;
    }
    return std::string(value);
}

// Parses one simple selector; returns false for forms this pass does not support.
bool parseSelector(std::string_view text, Selector &out) {
    text = trim(text);
    if (text.empty()) return false;
    for (const char c : text)
        if (space(c) || c == '>' || c == '+' || c == '~' || c == '[' || c == '#') return false;
    if (text.find(':') != std::string_view::npos) return false; // pseudo-classes
    if (text == "*") { out = {{}, {}, 0}; return true; }
    const auto dot = text.find('.');
    out.type = std::string(text.substr(0, dot));
    out.cls = dot == std::string_view::npos ? std::string() : std::string(text.substr(dot + 1));
    if (out.cls.find('.') != std::string::npos) return false; // compound classes
    out.specificity = (out.cls.empty() ? 0u : 10u) + (out.type.empty() ? 0u : 1u);
    return !(out.type.empty() && out.cls.empty());
}

void parseSheet(std::string_view css, std::vector<Rule> &rules) {
    std::string clean;
    clean.reserve(css.size());
    // Drop comments and CDATA wrappers before reading rules.
    for (size_t i = 0; i < css.size();) {
        if (css.compare(i, 2, "/*") == 0) {
            const auto end = css.find("*/", i + 2);
            i = end == std::string_view::npos ? css.size() : end + 2;
        } else if (css.compare(i, 9, "<![CDATA[") == 0) i += 9;
        else if (css.compare(i, 3, "]]>") == 0) i += 3;
        else clean.push_back(css[i++]);
    }
    std::string_view rest(clean);
    while (!rest.empty() && rules.size() < ruleLimit) {
        const auto open = rest.find('{');
        if (open == std::string_view::npos) break;
        const auto close = rest.find('}', open);
        if (close == std::string_view::npos) break;
        const auto selectors = rest.substr(0, open);
        auto body = rest.substr(open + 1, close - open - 1);
        rest.remove_prefix(close + 1);
        std::vector<Declaration> declarations;
        while (!body.empty()) {
            const auto end = body.find(';');
            const auto item = body.substr(0, end);
            body = end == std::string_view::npos ? std::string_view() : body.substr(end + 1);
            const auto colon = item.find(':');
            if (colon == std::string_view::npos) continue;
            const auto property = trim(item.substr(0, colon));
            auto value = trim(item.substr(colon + 1));
            if (const auto important = value.find("!important"); important != std::string_view::npos)
                value = trim(value.substr(0, important));
            if (!property.empty() && !value.empty())
                declarations.push_back({std::string(property), attributeValue(value)});
        }
        if (declarations.empty()) continue;
        std::string_view list = selectors;
        while (!list.empty()) {
            const auto comma = list.find(',');
            Selector selector;
            if (parseSelector(list.substr(0, comma), selector))
                rules.push_back({std::move(selector), declarations, uint32_t(rules.size())});
            list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
        }
    }
}

struct Attribute { std::string_view name, value; };

bool hasClass(std::string_view classes, std::string_view wanted) {
    while (!classes.empty()) {
        while (!classes.empty() && space(classes.front())) classes.remove_prefix(1);
        size_t end = 0;
        while (end < classes.size() && !space(classes[end])) ++end;
        if (classes.substr(0, end) == wanted) return true;
        classes.remove_prefix(end);
    }
    return false;
}

// Rewrites one start tag `<name attributes /?>` with the matching rules.
void rewriteTag(std::string_view tag, const std::vector<Rule> &rules, std::string &out) {
    // tag excludes '<' and '>'.
    size_t i = 0;
    while (i < tag.size() && nameChar(tag[i])) ++i;
    const auto type = tag.substr(0, i);
    std::vector<Attribute> attributes;
    size_t attributesEnd = tag.size();
    while (i < tag.size()) {
        while (i < tag.size() && space(tag[i])) ++i;
        if (i >= tag.size() || tag[i] == '/') { attributesEnd = i; break; }
        const auto nameStart = i;
        while (i < tag.size() && nameChar(tag[i])) ++i;
        const auto name = tag.substr(nameStart, i - nameStart);
        while (i < tag.size() && space(tag[i])) ++i;
        if (name.empty() || i >= tag.size() || tag[i] != '=') { out.append(tag); return; }
        ++i;
        while (i < tag.size() && space(tag[i])) ++i;
        if (i >= tag.size() || (tag[i] != '"' && tag[i] != '\'')) { out.append(tag); return; }
        const char quote = tag[i++];
        const auto end = tag.find(quote, i);
        if (end == std::string_view::npos) { out.append(tag); return; }
        attributes.push_back({name, tag.substr(i, end - i)});
        i = end + 1;
    }
    std::string_view classes;
    for (const auto &attribute : attributes)
        if (attribute.name == "class") classes = attribute.value;

    // Winning declaration per property: higher specificity, then later order.
    struct Winner { const Declaration *declaration; uint32_t specificity, order; };
    std::vector<Winner> winners;
    for (const auto &rule : rules) {
        const auto &selector = rule.selector;
        if (!selector.type.empty() && selector.type != type) continue;
        if (!selector.cls.empty() && !hasClass(classes, selector.cls)) continue;
        for (const auto &declaration : rule.declarations) {
            auto found = winners.begin();
            while (found != winners.end() && found->declaration->property != declaration.property) ++found;
            const Winner next{&declaration, selector.specificity, rule.order};
            if (found == winners.end()) winners.push_back(next);
            else if (selector.specificity >= found->specificity) *found = next;
        }
    }
    if (winners.empty()) { out.append(tag); return; }

    // Stylesheet rules outrank presentation attributes, so they replace an
    // attribute of the same name; other attributes keep their order.
    out.append(type);
    for (const auto &attribute : attributes) {
        bool replaced = false;
        for (const auto &winner : winners) replaced = replaced || winner.declaration->property == attribute.name;
        if (replaced) continue;
        out.push_back(' ');
        out.append(attribute.name);
        out.append("=\"");
        out.append(attribute.value);
        out.push_back('"');
    }
    for (const auto &winner : winners) {
        const auto &value = winner.declaration->value;
        const char quote = value.find('"') == std::string::npos ? '"' : '\'';
        out.push_back(' ');
        out.append(winner.declaration->property);
        out.push_back('=');
        out.push_back(quote);
        out.append(value);
        out.push_back(quote);
    }
    out.append(tag.substr(attributesEnd));
}
} // namespace

std::string inlineSvgStyles(std::string_view svg) {
    if (svg.find("<style") == std::string_view::npos) return {};
    std::vector<Rule> rules;
    std::string body;
    body.reserve(svg.size());
    // First pass: collect sheets and copy everything else.
    for (size_t i = 0; i < svg.size();) {
        const auto start = svg.find("<style", i);
        if (start == std::string_view::npos) { body.append(svg.substr(i)); break; }
        body.append(svg.substr(i, start - i));
        const auto open = svg.find('>', start);
        if (open == std::string_view::npos) { body.append(svg.substr(start)); break; }
        if (svg[open - 1] == '/') { i = open + 1; continue; } // empty <style/>
        const auto close = svg.find("</style", open);
        if (close == std::string_view::npos) { body.append(svg.substr(start)); break; }
        parseSheet(svg.substr(open + 1, close - open - 1), rules);
        const auto end = svg.find('>', close);
        i = end == std::string_view::npos ? svg.size() : end + 1;
    }
    if (rules.empty()) return body;

    // Second pass: rewrite start tags; comments, declarations and text pass through.
    std::string out;
    out.reserve(body.size() + body.size() / 2);
    std::string_view rest(body);
    while (!rest.empty()) {
        const auto lt = rest.find('<');
        if (lt == std::string_view::npos) { out.append(rest); break; }
        out.append(rest.substr(0, lt + 1));
        rest.remove_prefix(lt + 1);
        if (rest.empty() || !nameChar(rest.front())) {
            // `</`, `<!--`, `<?`, `<![CDATA[`: copy up to the matching end.
            const auto *terminator = rest.compare(0, 3, "!--") == 0 ? "-->" : ">";
            const auto end = rest.find(terminator);
            const auto length = end == std::string_view::npos ? rest.size() : end + std::char_traits<char>::length(terminator);
            out.append(rest.substr(0, length));
            rest.remove_prefix(length);
            continue;
        }
        size_t end = 0;
        char quote = 0;
        for (; end < rest.size(); ++end) {
            if (quote) { if (rest[end] == quote) quote = 0; }
            else if (rest[end] == '"' || rest[end] == '\'') quote = rest[end];
            else if (rest[end] == '>') break;
        }
        rewriteTag(rest.substr(0, end), rules, out);
        rest.remove_prefix(end);
    }
    return out;
}
} // namespace jui::detail
