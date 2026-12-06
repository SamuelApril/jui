#include <jui.h>
#include <charconv>

namespace jui {
namespace {

constexpr std::string_view subDelimiters = "!$&'()*+,;=";
constexpr std::string_view pathDelimiters = "!$&'()*+,;=:@/";
constexpr std::string_view queryDelimiters = "!$&'()*+,;=:@/?";
constexpr char hexDigits[] = "0123456789ABCDEF";

bool alpha(char value) noexcept { return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z'); }
bool digit(char value) noexcept { return value >= '0' && value <= '9'; }
bool unreserved(char value) noexcept {
    return alpha(value) || digit(value) || value == '-' || value == '.' || value == '_' || value == '~';
}
bool validScheme(std::string_view value) noexcept {
    return !value.empty() && alpha(value.front()) &&
        std::all_of(value.begin() + 1, value.end(), [](char c) {
            return alpha(c) || digit(c) || c == '+' || c == '-' || c == '.';
        });
}

char lowerAscii(char value) noexcept { return value >= 'A' && value <= 'Z' ? char(value + ('a' - 'A')) : value; }

int hex(char value) noexcept {
    if (digit(value)) return value - '0';
    value = lowerAscii(value);
    return value >= 'a' && value <= 'f' ? value - 'a' + 10 : -1;
}

std::optional<unsigned char> escapedByte(std::string_view value) noexcept {
    if (value.size() < 3) return {};
    const int high = hex(value[1]), low = hex(value[2]);
    if (high < 0 || low < 0) return {};
    return static_cast<unsigned char>(high * 16 + low);
}

void appendEscape(std::string &target, unsigned char value) {
    target += '%';
    target += hexDigits[value >> 4];
    target += hexDigits[value & 15];
}

std::string encodeBytes(std::string_view text, std::string_view delimiters) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        if (unreserved(c) || delimiters.find(c) != delimiters.npos) out += c;
        else appendEscape(out, static_cast<unsigned char>(c));
    }
    return out;
}

std::optional<std::string> normalize(std::string_view text, std::string_view delimiters) {
    std::string out;
    out.reserve(text.size());
    for (size_t pos = 0; pos < text.size(); ++pos) {
        const char c = text[pos];
        if (c == '%') {
            const auto escaped = escapedByte(text.substr(pos));
            if (!escaped) return {};
            if (unreserved(char(*escaped))) out += char(*escaped);
            else appendEscape(out, *escaped);
            pos += 2;
        } else if (unreserved(c) || delimiters.find(c) != delimiters.npos) {
            out += c;
        } else {
            appendEscape(out, static_cast<unsigned char>(c));
        }
    }
    return out;
}

std::string lower(std::string_view value) {
    std::string out(value);
    std::transform(out.begin(), out.end(), out.begin(), lowerAscii);
    return out;
}

bool validV4(std::string_view value) {
    const auto parts = text::split(value, '.');
    if (parts.size() != 4) return false;
    for (const auto part : parts) {
        unsigned number = 0;
        if (part.empty() || part.size() > 3 || (part.size() > 1 && part.front() == '0')) return false;
        const auto parsed = std::from_chars(part.data(), part.data() + part.size(), number);
        if (parsed.ec != std::errc{} || parsed.ptr != part.data() + part.size() || number > 255) return false;
    }
    return true;
}

int v6Groups(std::string_view value, bool last) {
    if (value.empty()) return 0;
    const auto parts = text::split(value, ':');
    int groups = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto part = parts[i];
        if (last && i + 1 == parts.size() && part.find('.') != part.npos && validV4(part)) {
            groups += 2;
        } else {
            if (part.empty() || part.size() > 4 ||
                !std::all_of(part.begin(), part.end(), [](char c) { return hex(c) >= 0; })) return -1;
            ++groups;
        }
    }
    return groups;
}

bool validV6(std::string_view value) {
    const auto shorthand = value.find("::");
    if (shorthand == value.npos) return v6Groups(value, true) == 8;
    const auto left = v6Groups(value.substr(0, shorthand), false);
    const auto right = v6Groups(value.substr(shorthand + 2), true);
    return left >= 0 && right >= 0 && left + right < 8;
}

bool validHost(std::string_view host) {
    return std::all_of(host.begin(), host.end(), [](char c) {
        return unreserved(c) || subDelimiters.find(c) != subDelimiters.npos;
    });
}

std::string removeDots(std::string_view input) {
    std::string output;
    output.reserve(input.size());
    while (!input.empty()) {
        if (text::startsWith(input, "../") || text::startsWith(input, "./")) {
            input.remove_prefix(input[1] == '.' ? 3 : 2);
        } else if (text::startsWith(input, "/./") || input == "/.") {
            if (input.size() == 2) input = "/";
            else input.remove_prefix(2);
        } else if (text::startsWith(input, "/../") || input == "/..") {
            if (input.size() == 3) input = "/";
            else input.remove_prefix(3);
            const auto slash = output.rfind('/');
            output.resize(slash == output.npos ? 0 : slash);
        } else if (input == "." || input == "..") {
            break;
        } else {
            const auto end = input.find('/', input.front() == '/' ? 1 : 0);
            const auto length = end == input.npos ? input.size() : end;
            output.append(input.substr(0, length));
            input.remove_prefix(length);
        }
    }
    return output;
}

} // namespace

std::optional<Url> Url::parse(std::string_view input) {
    if (std::any_of(input.begin(), input.end(), [](unsigned char c) { return c < 0x20 || c == 0x7f; }))
        return {};
    Url result;
    if (const auto at = input.find('#'); at != input.npos) {
        result.fragment_ = normalize(input.substr(at + 1), queryDelimiters);
        if (!result.fragment_) return {};
        input = input.substr(0, at);
    }
    if (const auto at = input.find('?'); at != input.npos) {
        result.query_ = normalize(input.substr(at + 1), queryDelimiters);
        if (!result.query_) return {};
        input = input.substr(0, at);
    }
    const auto separator = input.find_first_of(":/");
    if (separator != input.npos && input[separator] == ':') {
        const auto scheme = input.substr(0, separator);
        if (!validScheme(scheme)) return {};
        result.scheme_ = lower(scheme);
        input.remove_prefix(separator + 1);
    }
    if (text::startsWith(input, "//")) {
        result.authority_ = true;
        input.remove_prefix(2);
        const auto slash = input.find('/');
        auto authority = input.substr(0, slash);
        input.remove_prefix(authority.size());
        std::string_view port;
        bool hasPort = false;
        if (!authority.empty() && authority.front() == '[') {
            const auto bracket = authority.find(']');
            if (bracket == authority.npos || !validV6(authority.substr(1, bracket - 1))) return {};
            result.host_ = lower(authority.substr(1, bracket - 1));
            authority.remove_prefix(bracket + 1);
            if (!authority.empty()) {
                if (authority.front() != ':') return {};
                hasPort = true;
                port = authority.substr(1);
            }
        } else {
            const auto colon = authority.find(':');
            const auto host = authority.substr(0, colon);
            if (!validHost(host)) return {};
            result.host_ = lower(host);
            if (colon != authority.npos) {
                hasPort = true;
                port = authority.substr(colon + 1);
            }
        }
        if (hasPort) {
            if (port.empty() || result.host_.empty()) return {};
            uint16_t number = 0;
            const auto end = port.data() + port.size();
            const auto parsed = std::from_chars(port.data(), end, number);
            if (parsed.ec != std::errc{} || parsed.ptr != end) return {};
            result.port_ = number;
        }
    }
    const auto path = normalize(input, pathDelimiters);
    if (!path) return {};
    result.path_ = *path;
    return result;
}

std::optional<Url> Url::build(std::string_view scheme, std::string_view host,
                              std::optional<uint16_t> port, std::string_view path) {
    if (!validScheme(scheme) || (host.empty() && port) ||
        (host.find(':') == host.npos ? !validHost(host) : !validV6(host))) return {};
    Url result;
    result.scheme_ = lower(scheme);
    result.host_ = lower(host);
    result.authority_ = true;
    result.port_ = port;
    if (!path.empty() && path.front() != '/') result.path_ += '/';
    result.path_ += encodeBytes(path, pathDelimiters);
    return result;
}

std::optional<Url> Url::resolved(std::string_view reference) const {
    auto given = parse(reference);
    if (!given) return {};
    if (!given->scheme_.empty() || given->authority_) {
        if (given->scheme_.empty()) given->scheme_ = scheme_;
        given->path_ = removeDots(given->path_);
        return given;
    }
    Url result = *this;
    result.fragment_ = std::move(given->fragment_);
    if (given->path_.empty()) {
        if (given->query_) result.query_ = std::move(given->query_);
        return result;
    }
    result.query_ = std::move(given->query_);
    if (given->path_.front() == '/') {
        result.path_ = removeDots(given->path_);
    } else {
        auto merged = authority_ && path_.empty() ? std::string("/") : path_.substr(0, path_.rfind('/') + 1);
        result.path_ = removeDots(merged + given->path_);
    }
    return result;
}

std::string Url::encoded() const {
    std::string out;
    if (!scheme_.empty()) out = scheme_ + ':';
    if (authority_) {
        out += "//";
        if (host_.find(':') == host_.npos) out += host_;
        else out += '[' + host_ + ']';
        if (port_) out += ':' + std::to_string(*port_);
    }
    out += path_;
    if (query_) out += '?' + *query_;
    if (fragment_) out += '#' + *fragment_;
    return out;
}

std::string Url::percentEncode(std::string_view text) { return encodeBytes(text, {}); }

std::optional<Url> Url::fromUserInput(std::string_view input) {
    input = text::trimmed(input);
    if (input.empty()) return {};
    if (auto url = parse(input); url && !url->scheme_.empty() && (url->authority_ || url->scheme_ == "file"))
        return url;
    return parse("http://" + std::string(input));
}

std::optional<std::string> Url::queryItem(std::string_view name) const {
    if (!query_) return {};
    std::string_view rest = *query_;
    while (!rest.empty()) {
        const auto end = rest.find('&');
        const auto item = rest.substr(0, end);
        const auto equals = item.find('=');
        if (percentDecode(item.substr(0, equals)) == std::string(name))
            return percentDecode(equals == item.npos ? std::string_view{} : item.substr(equals + 1));
        if (end == rest.npos) break;
        rest.remove_prefix(end + 1);
    }
    return {};
}

void Url::removeQueryItems(std::string_view name) {
    if (!query_) return;
    std::string kept;
    std::string_view rest = *query_;
    while (true) {
        const auto end = rest.find('&');
        const auto item = rest.substr(0, end);
        if (!item.empty() && percentDecode(item.substr(0, item.find('='))) != std::string(name)) {
            if (!kept.empty()) kept += '&';
            kept += item;
        }
        if (end == rest.npos) break;
        rest.remove_prefix(end + 1);
    }
    if (kept.empty()) query_.reset();
    else query_ = std::move(kept);
}

void Url::addQueryItem(std::string_view name, std::string_view value) {
    auto item = encodeBytes(name, {}) + '=' + encodeBytes(value, {});
    query_ = query_ && !query_->empty() ? *query_ + '&' + item : item;
}

void Url::setPath(std::string_view decoded) { path_ = encodeBytes(decoded, pathDelimiters); }

std::string Url::display() const {
    auto out = encoded();
    if (auto decoded = percentDecode(out); decoded && text::isUtf8(*decoded)) return *decoded;
    return out;
}

std::optional<std::string> Url::percentDecode(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (size_t pos = 0; pos < text.size(); ++pos) {
        if (text[pos] != '%') {
            out += text[pos];
            continue;
        }
        const auto escaped = escapedByte(text.substr(pos));
        if (!escaped) return {};
        out += char(*escaped);
        pos += 2;
    }
    return out;
}

} // namespace jui
