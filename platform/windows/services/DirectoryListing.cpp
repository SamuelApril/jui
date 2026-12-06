#include <jui.h>
#include <windows.h>
#include <algorithm>
#include <filesystem>
#include <limits>

namespace jui::filesystem {
namespace {
namespace fs = std::filesystem;
bool cancelled(const std::atomic_bool *token) {
    return token && token->load(std::memory_order_relaxed);
}
std::wstring searchPattern(const fs::path &directory) {
    auto path = (directory / L"*").make_preferred().native();
    if (path.compare(0, 4, L"\\\\?\\") == 0) return path;
    if (path.compare(0, 2, L"\\\\") == 0) return L"\\\\?\\UNC\\" + path.substr(2);
    return L"\\\\?\\" + path;
}
std::uint64_t u64(DWORD high, DWORD low) { return (std::uint64_t(high) << 32) | low; }
std::int64_t modified(FILETIME time) {
    constexpr std::uint64_t epoch = 116444736000000000ull;
    const auto ticks = u64(time.dwHighDateTime,time.dwLowDateTime);
    if (ticks < epoch || ticks - epoch > std::uint64_t(INT64_MAX) / 100) return 0;
    return std::int64_t(ticks - epoch) * 100;
}
struct Search {
    HANDLE handle;
    ~Search() { if (handle != INVALID_HANDLE_VALUE) FindClose(handle); }
};
}
std::string pathIdentity(std::string_view path) {
    if (path.empty()) return {};
    auto normalized = fs::u8path(path).lexically_normal().wstring();
    for (auto &c : normalized) if (c == L'\\') c = L'/';
    while (normalized.size() > 1 && normalized.back() == L'/' &&
           normalized[normalized.size() - 2] != L':') normalized.pop_back();
    const auto size = int(normalized.size());
    const auto output = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
        normalized.data(), size, nullptr, 0, nullptr, nullptr, 0);
    if (output > 0) {
        std::wstring folded(std::size_t(output), L'\0');
        if (LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, normalized.data(), size,
                          folded.data(), output, nullptr, nullptr, 0)) normalized = std::move(folded);
    }
    return fs::path(normalized).generic_u8string();
}
std::string parentPath(std::string_view path) {
    if (path.empty()) return {};
    auto value = fs::u8path(path).lexically_normal();
    if (value == value.root_path()) return {};
    return value.parent_path().generic_u8string();
}
DirectoryPage listDirectory(std::string_view root, uint64_t skip, size_t limit, const std::atomic_bool *token, std::string_view findName) {
    DirectoryPage page;
    page.offset = skip;
    if (cancelled(token)) return page;
    if (root.find('\0') != root.npos || findName.find('\0') != findName.npos) {
        page.error = "Invalid directory path.";
        return page;
    }
    if (root.empty()) {
        const DWORD drives = GetLogicalDrives();
        if (!drives) page.error = "Cannot list drives.";
        const auto wanted = limit ? pathIdentity(findName) : std::string{};
        if (!wanted.empty()) {
            uint64_t index = 0;
            for (unsigned drive = 0; drive < 26; ++drive) if (drives & (DWORD(1) << drive)) {
                const auto path = std::string{char('A' + drive), ':', '/'};
                if (pathIdentity(path) == wanted) {
                    page.offset = skip = index - index % limit;
                    page.found = true;
                    break;
                }
                ++index;
            }
        }
        for (unsigned drive = 0; drive < 26; ++drive) if (drives & (DWORD(1) << drive)) {
            if (page.total++ < skip || page.items.size() >= limit) continue;
            auto path = std::string{char('A' + drive), ':', '/'};
            page.items.push_back({path,path,true});
        }
        return page;
    }
    std::error_code invalid;
    const auto directory = fs::absolute(fs::u8path(root),invalid).lexically_normal();
    if (invalid) {
        page.error = "Invalid directory path.";
        return page;
    }
    if (!limit) findName = {};
    const auto pattern = searchPattern(directory);
    WIN32_FIND_DATAW data{};
    const Search find{FindFirstFileExW(pattern.c_str(),FindExInfoBasic,&data,FindExSearchNameMatch,nullptr,0)};
    if (find.handle == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) page.error = "Cannot enumerate this directory.";
        return page;
    }
    // Count one directory page at a time. Do not hold a full sorted copy
    // of unrequested entries or ask the search index for filesystem coverage.
    struct Row { std::wstring name; DWORD attributes; std::uint64_t bytes; std::int64_t modified; };
    std::vector<Row> rows;
    const auto wanted = fs::u8path(findName).wstring();
    if (!wanted.empty()) page.offset = 0;
    do {
        if (cancelled(token)) return {};
        const std::wstring_view name(data.cFileName);
        if (name == L"." || name == L"..") continue;
        const auto index = page.total++;
        if (!wanted.empty() && !page.found && rows.size() == limit) {
            rows.clear();
            page.offset = index;
        }
        if (index < page.offset || rows.size() >= limit) continue;
        if (!wanted.empty() && CompareStringOrdinal(data.cFileName,-1,wanted.c_str(),-1,TRUE) == CSTR_EQUAL)
            page.found = true;
        rows.push_back({std::wstring(name),data.dwFileAttributes,
            u64(data.nFileSizeHigh,data.nFileSizeLow),modified(data.ftLastWriteTime)});
    } while (FindNextFileW(find.handle,&data));
    if (GetLastError() != ERROR_NO_MORE_FILES) {
        page.error = "The directory listing was interrupted.";
        return page;
    }
    std::stable_sort(rows.begin(),rows.end(),[](const Row &a,const Row &b) {
        const bool ad = (a.attributes & FILE_ATTRIBUTE_DIRECTORY) != 0, bd = (b.attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (ad != bd) return ad;
        return CompareStringOrdinal(a.name.c_str(),-1,b.name.c_str(),-1,TRUE) == CSTR_LESS_THAN;
    });
    page.items.reserve(rows.size());
    for (const auto &row : rows) {
        const bool folder = (row.attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const fs::path name(row.name);
        page.items.push_back({(directory/name).generic_u8string(),name.u8string(),folder,
            folder || row.bytes > std::uint64_t(INT64_MAX) ? -1 : std::int64_t(row.bytes),row.modified});
    }
    return page;
}
}
