// UTF-8 text operations replacing QString's trimming, splitting, prefix
// tests, replacement, case folding and length clipping. Folding converts to
// UTF-16 and uses LCMapStringEx with the invariant locale. Display numbers
// use the user's locale through GetNumberFormatEx.
#include <jui.h>
#include <windows.h>
#include <charconv>
#include <iterator>
#include <limits>

namespace jui::text {
namespace {
bool space(char c) noexcept { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }
}
bool startsWith(std::string_view text, std::string_view prefix) noexcept {
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}
bool endsWith(std::string_view text, std::string_view suffix) noexcept {
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}
bool isIdentifier(std::string_view text) noexcept {
    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    if (text.empty() || !letter(text.front())) return false;
    for (const auto c : text.substr(1))
        if (!letter(c) && !(c >= '0' && c <= '9')) return false;
    return true;
}
bool isUtf8(std::string_view text) noexcept {
    if (text.empty()) return true;
    if (text.size() > size_t(std::numeric_limits<int>::max())) return false;
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()), nullptr, 0) > 0;
}
std::string fromWide(std::wstring_view text) {
    if (text.empty() || text.size() > size_t(std::numeric_limits<int>::max())) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(size_t(size), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), size, nullptr, nullptr) != size)
        return {};
    return out;
}
std::string fromLocalBytes(std::string_view text) {
    if (text.empty() || text.size() > size_t(std::numeric_limits<int>::max())) return {};
    const int size = MultiByteToWideChar(CP_ACP, 0, text.data(), int(text.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring wide(size_t(size), L'\0');
    if (MultiByteToWideChar(CP_ACP, 0, text.data(), int(text.size()), wide.data(), size) != size)
        return {};
    return fromWide(wide);
}
std::string_view trimmed(std::string_view text) noexcept {
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    return text;
}
std::string simplified(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    bool gap = false;
    for (const char c : trimmed(text)) {
        if (space(c)) { gap = true; continue; }
        if (gap) out += ' ';
        gap = false;
        out += c;
    }
    return out;
}
std::vector<std::string_view> split(std::string_view text, char separator, bool skipEmpty) {
    std::vector<std::string_view> out;
    for (size_t at = 0;;) {
        const auto end = text.find(separator, at);
        const auto part = text.substr(at, end == text.npos ? text.npos : end - at);
        if (!skipEmpty || !part.empty()) out.push_back(part);
        if (end == text.npos) return out;
        at = end + 1;
    }
}
std::string joined(const std::vector<std::string> &parts, std::string_view separator) {
    if (parts.empty()) return {};
    auto out = parts.front();
    for (size_t i = 1; i < parts.size(); ++i) {
        out += separator;
        out += parts[i];
    }
    return out;
}
std::string replaced(std::string_view text, std::string_view from, std::string_view to) {
    if (from.empty()) return std::string(text);
    std::string out;
    for (size_t at = 0;;) {
        const auto found = text.find(from, at);
        out.append(text.substr(at, found == text.npos ? text.npos : found - at));
        if (found == text.npos) return out;
        out.append(to);
        at = found + from.size();
    }
}
std::string fold(std::string_view text) {
    bool ascii = true;
    for (const char c : text) ascii &= (unsigned char)c < 0x80;
    std::string out(text);
    if (ascii) {
        for (auto &c : out) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        return out;
    }
    auto wide = filesystem::widePath(text);
    const int size = int(wide.size());
    const int length = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, wide.data(), size, nullptr, 0, nullptr, nullptr, 0);
    if (length <= 0) return out;
    std::wstring folded(size_t(length), L'\0');
    if (!LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, wide.data(), size, folded.data(), length, nullptr, nullptr, 0))
        return out;
    return fromWide(folded);
}
bool containsFolded(std::string_view text, std::string_view needle) {
    return needle.empty() || fold(text).find(fold(needle)) != std::string::npos;
}
std::string clipped(std::string_view text, size_t maxBytes, std::string_view ellipsis) {
    if (text.size() <= maxBytes) return std::string(text);
    size_t end = maxBytes;
    while (end && ((unsigned char)text[end] & 0xc0) == 0x80) --end;
    std::string out(text.substr(0, end));
    out.append(ellipsis);
    return out;
}

namespace {
// Formats invariant number text ("-1234.50") with the user's separators,
// grouping and negative format, keeping exactly `decimals` digits. Falls back
// to the invariant text if the locale cannot be read.
std::string localNumber(const char *invariant, unsigned decimals) {
    wchar_t decimal[8]{}, thousand[8]{}, grouping[16]{};
    NUMBERFMTW format{};
    format.NumDigits = decimals;
    const auto number = [](LCTYPE type, UINT &out) {
        DWORD value = 0;
        if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, type | LOCALE_RETURN_NUMBER,
                            reinterpret_cast<LPWSTR>(&value), sizeof(value) / sizeof(wchar_t)))
            out = value;
    };
    number(LOCALE_ILZERO, format.LeadingZero);
    number(LOCALE_INEGNUMBER, format.NegativeOrder);
    if (!GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SDECIMAL, decimal, 8) ||
        !GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_STHOUSAND, thousand, 8) ||
        !GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SGROUPING, grouping, 16))
        return invariant;
    // LOCALE_SGROUPING "3;0" means repeating groups of 3 (Grouping 3);
    // "3;2;0" is 32; a list without the final 0 does not repeat ("3" -> 30).
    std::wstring_view groups(grouping);
    const bool repeat = groups.size() >= 2 && groups.substr(groups.size() - 2) == L";0";
    if (repeat) groups.remove_suffix(2);
    for (const auto c : groups)
        if (c >= L'0' && c <= L'9') format.Grouping = format.Grouping * 10 + UINT(c - L'0');
    if (!repeat) format.Grouping *= 10;
    format.lpDecimalSep = decimal;
    format.lpThousandSep = thousand;
    const auto value = filesystem::widePath(invariant);
    wchar_t out[96]{};
    if (!GetNumberFormatEx(LOCALE_NAME_USER_DEFAULT, 0, value.c_str(), &format, out, 96))
        return invariant;
    return fromWide(out);
}
}
std::string localInteger(int64_t value) {
    char digits[24]{};
    std::to_chars(digits, digits + sizeof(digits) - 1, value);
    return localNumber(digits, 0);
}
std::string dataSize(int64_t bytes) {
    const uint64_t magnitude = bytes < 0 ? 0 - uint64_t(bytes) : uint64_t(bytes);
    if (magnitude < 1024) return localInteger(bytes) + (magnitude == 1 ? " byte" : " bytes");
    static constexpr const char *units[]{"KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    size_t unit = 0;
    double scaled = double(magnitude) / 1024;
    while (scaled >= 1024 && unit + 1 < std::size(units)) { scaled /= 1024; ++unit; }
    // GetNumberFormatEx expects a dot regardless of the process locale.
    char digits[24]{};
    std::to_chars(digits, digits + sizeof(digits) - 1, bytes < 0 ? -scaled : scaled,
                  std::chars_format::fixed, 2);
    return localNumber(digits, 2) + ' ' + units[unit];
}
}

namespace jui {
std::optional<std::string> environmentVariable(std::string_view name) {
    const auto wide = filesystem::widePath(name);
    SetLastError(ERROR_SUCCESS);
    const DWORD size = GetEnvironmentVariableW(wide.c_str(), nullptr, 0);
    if (!size) {
        if (GetLastError() == ERROR_ENVVAR_NOT_FOUND) return std::nullopt;
        return std::string();
    }
    std::wstring value(size, L'\0');
    value.resize(GetEnvironmentVariableW(wide.c_str(), value.data(), size));
    return text::fromWide(value);
}
}
