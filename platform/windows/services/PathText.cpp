// Path text for UTF-8 paths with '/' separators. Lexical work uses
// std::filesystem; Windows rules decide roots and case-insensitive matches.
// Nothing here touches the disk except absolutePath, which reads the
// current directory.
#include <jui.h>
#include <windows.h>
#include <filesystem>
#include <vector>

namespace jui::filesystem {
namespace fs = std::filesystem;
namespace {
bool separator(char c) noexcept { return c == '/' || c == '\\'; }

// Length of the root: "C:/" -> 3, "C:" -> 2, "/" -> 1, "//server/share" -> its length.
size_t rootLength(std::string_view path) noexcept {
    if (path.size() >= 2 && separator(path[0]) && separator(path[1])) {
        size_t i = 2;
        for (int part = 0; part < 2 && i <= path.size(); ++part) {
            while (i < path.size() && !separator(path[i])) ++i;
            if (part == 0 && i < path.size()) ++i;
        }
        return i;
    }
    if (path.size() >= 2 && path[1] == ':' &&
        ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')))
        return path.size() >= 3 && separator(path[2]) ? 3 : 2;
    return !path.empty() && separator(path[0]) ? 1 : 0;
}

std::string generic(std::string value) {
    for (auto &c : value) if (c == '\\') c = '/';
    return value;
}

bool equalFolded(std::string_view a, std::string_view b) {
    const auto wa = widePath(a), wb = widePath(b);
    return CompareStringOrdinal(wa.data(), int(wa.size()), wb.data(), int(wb.size()), TRUE) == CSTR_EQUAL;
}

std::vector<std::string_view> parts(std::string_view path) {
    std::vector<std::string_view> out;
    size_t i = 0;
    while (i < path.size()) {
        while (i < path.size() && separator(path[i])) ++i;
        const size_t start = i;
        while (i < path.size() && !separator(path[i])) ++i;
        if (i > start) out.push_back(path.substr(start, i - start));
    }
    return out;
}

size_t nameStart(std::string_view path) noexcept {
    const auto slash = path.find_last_of("/\\");
    const auto colon = path.size() == 2 && path[1] == ':' ? 2 : 0;
    return slash == path.npos ? colon : slash + 1;
}
}

std::wstring widePath(std::string_view path) {
    if (path.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, path.data(), int(path.size()), nullptr, 0);
    std::wstring out(size_t(size > 0 ? size : 0), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, path.data(), int(path.size()), out.data(), size);
    return out;
}

std::string utf8Path(std::wstring_view path) {
    if (path.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, path.data(), int(path.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(size > 0 ? size : 0), '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, path.data(), int(path.size()), out.data(), size, nullptr, nullptr);
    return generic(std::move(out));
}

bool isAbsolutePath(std::string_view path) noexcept {
    const auto root = rootLength(path);
    // "C:" alone is drive-relative; every other root is absolute.
    return root && !(root == 2 && path.size() >= 2 && path[1] == ':');
}

std::string cleanPath(std::string_view path) {
    if (path.empty()) return {};
    const auto root = rootLength(path);
    std::string head = generic(std::string(path.substr(0, root)));
    std::vector<std::string_view> kept;
    for (const auto part : parts(path.substr(root))) {
        if (part == ".") continue;
        if (part == ".." && !kept.empty() && kept.back() != "..") { kept.pop_back(); continue; }
        // ".." above an absolute root stays at the root.
        if (part == ".." && root && isAbsolutePath(path)) continue;
        kept.push_back(part);
    }
    std::string out = head;
    for (size_t i = 0; i < kept.size(); ++i) {
        if (i || (!out.empty() && out.back() != '/')) out += '/';
        out.append(kept[i]);
    }
    if (out.empty()) return ".";
    return out;
}

std::string joinPath(std::string_view base, std::string_view child) {
    if (base.empty() || isAbsolutePath(child)) return generic(std::string(child));
    auto out = cleanPath(base);
    if (child.empty()) return out;
    if (out.back() != '/') out += '/';
    return out + generic(std::string(child));
}

std::string absolutePath(std::string_view path) {
    if (isAbsolutePath(path)) return cleanPath(path);
    const auto wide = widePath(path.empty() ? "." : path);
    const DWORD size = GetFullPathNameW(wide.c_str(), 0, nullptr, nullptr);
    if (!size) return cleanPath(path);
    std::wstring full(size, L'\0');
    const DWORD used = GetFullPathNameW(wide.c_str(), size, full.data(), nullptr);
    full.resize(used);
    return cleanPath(utf8Path(full));
}

bool samePath(std::string_view a, std::string_view b) {
    return equalFolded(absolutePath(a), absolutePath(b));
}

std::string relativePath(std::string_view base, std::string_view path) {
    const auto from = absolutePath(base), to = absolutePath(path);
    const auto fromRoot = rootLength(from), toRoot = rootLength(to);
    if (!equalFolded(std::string_view(from).substr(0, fromRoot), std::string_view(to).substr(0, toRoot))) return to;
    const auto a = parts(std::string_view(from).substr(fromRoot)), b = parts(std::string_view(to).substr(toRoot));
    size_t common = 0;
    while (common < a.size() && common < b.size() && equalFolded(a[common], b[common])) ++common;
    std::string out;
    for (size_t i = common; i < a.size(); ++i) out += out.empty() ? ".." : "/..";
    for (size_t i = common; i < b.size(); ++i) {
        if (!out.empty()) out += '/';
        out.append(b[i]);
    }
    return out.empty() ? "." : out;
}

std::string fileName(std::string_view path) {
    return std::string(path.substr(nameStart(path)));
}
std::string suffix(std::string_view path) {
    const auto name = std::string_view(path).substr(nameStart(path));
    const auto dot = name.rfind('.');
    return dot == name.npos ? std::string{} : std::string(name.substr(dot + 1));
}
std::string completeSuffix(std::string_view path) {
    const auto name = std::string_view(path).substr(nameStart(path));
    const auto dot = name.find('.');
    return dot == name.npos ? std::string{} : std::string(name.substr(dot + 1));
}
std::string baseName(std::string_view path) {
    const auto name = std::string_view(path).substr(nameStart(path));
    return std::string(name.substr(0, name.find('.')));
}
std::string completeBaseName(std::string_view path) {
    const auto name = std::string_view(path).substr(nameStart(path));
    const auto dot = name.rfind('.');
    return std::string(dot == name.npos ? name : name.substr(0, dot));
}
std::string nativePath(std::string_view path) {
    std::string out(path);
    for (auto &c : out) if (c == '/') c = '\\';
    return out;
}

namespace {
char fold(char c) noexcept { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }
// Length of the UTF-8 sequence starting with lead byte c (1 for invalid).
size_t sequence(unsigned char c) noexcept { return c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; }
bool matchFrom(std::string_view p, std::string_view n) noexcept {
    size_t pi = 0, ni = 0, star = std::string_view::npos, resume = 0;
    while (ni < n.size()) {
        if (pi < p.size() && p[pi] == '*') { star = ++pi; resume = ni; continue; }
        if (pi < p.size() && n[ni] != '/') {
            const size_t width = sequence((unsigned char)n[ni]);
            if (p[pi] == '?') { pi += 1; ni += width; continue; }
            if (p[pi] == '[') {
                size_t at = pi + 1;
                const bool negate = at < p.size() && (p[at] == '!' || p[at] == '^');
                if (negate) ++at;
                bool hit = false, closed = false;
                for (bool first = true; at < p.size(); first = false) {
                    if (p[at] == ']' && !first) { closed = true; ++at; break; }
                    char low = fold(p[at]), high = low;
                    if (at + 2 < p.size() && p[at + 1] == '-' && p[at + 2] != ']') { high = fold(p[at + 2]); at += 3; }
                    else ++at;
                    const char c = fold(n[ni]);
                    if (c >= low && c <= high) hit = true;
                }
                if (closed && hit != negate) { pi = at; ni += width; continue; }
                if (closed) goto backtrack;
                // An unclosed '[' is literal.
            }
            if (fold(p[pi]) == fold(n[ni])) { ++pi; ++ni; continue; }
        } else if (pi < p.size() && p[pi] == '/' && n[ni] == '/') { ++pi; ++ni; continue; }
    backtrack:
        // '*' never crosses a separator.
        if (star == std::string_view::npos || n[resume] == '/') return false;
        pi = star;
        ni = ++resume;
    }
    while (pi < p.size() && p[pi] == '*') ++pi;
    return pi == p.size();
}
}
bool matchName(std::string_view pattern, std::string_view name) noexcept { return matchFrom(pattern, name); }

std::string fileUrl(std::string_view path) {
    if (path.empty()) return {};
    const auto value = generic(std::string(path));
    std::string out = value.rfind("//", 0) == 0 ? "file:" : value.front() == '/' ? "file://" : "file:///";
    for (const char c : value) {
        if (c == '%') out += "%25";
        else if (c == '#') out += "%23";
        else if (c == '?') out += "%3F";
        else out += c;
    }
    return out;
}
std::string localFile(std::string_view url) {
    constexpr std::string_view scheme = "file:";
    if (url.size() < scheme.size() || !equalFolded(url.substr(0, scheme.size()), scheme)) return {};
    url.remove_prefix(scheme.size());
    std::string path;
    if (url.substr(0, 2) == "//") {
        url.remove_prefix(2);
        const auto slash = url.find('/');
        const auto host = url.substr(0, slash);
        url = slash == url.npos ? std::string_view() : url.substr(slash);
        if (!host.empty() && !equalFolded(host, "localhost")) path = "//" + std::string(host);
    }
    // "/C:/x" names a drive path.
    if (path.empty() && url.size() >= 3 && url[0] == '/' && url[2] == ':') url.remove_prefix(1);
    const auto hex = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    for (size_t i = 0; i < url.size(); ++i) {
        if (url[i] == '%' && i + 2 < url.size() && hex(url[i + 1]) >= 0 && hex(url[i + 2]) >= 0) {
            path += char(hex(url[i + 1]) * 16 + hex(url[i + 2]));
            i += 2;
        } else path += url[i];
    }
    return path;
}

bool isWithin(std::string_view base, std::string_view path) {
    const auto parent = absolutePath(base), child = absolutePath(path);
    if (parent.empty() || child.size() < parent.size() || !equalFolded(std::string_view(child).substr(0, parent.size()), parent))
        return false;
    return child.size() == parent.size() || parent.back() == '/' || child[parent.size()] == '/';
}
std::wstring systemPath(std::string_view path) {
    const auto native = widePath(nativePath(absolutePath(path)));
    if (native.rfind(L"\\\\?\\", 0) == 0) return native;
    return native.rfind(L"\\\\", 0) == 0 ? L"\\\\?\\UNC\\" + native.substr(2) : L"\\\\?\\" + native;
}
}
