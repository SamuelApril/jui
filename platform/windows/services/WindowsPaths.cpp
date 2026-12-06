#include <jui.h>
#include <windows.h>
#include <shlobj.h>
#include <filesystem>

namespace jui::filesystem {
namespace {
std::wstring environment(const wchar_t *name) {
    // Windows reports the size including the terminator if the buffer is too
    // small. Retry once if another thread changes the environment meanwhile.
    auto capacity = GetEnvironmentVariableW(name, nullptr, 0);
    for (int attempt = 0; capacity && capacity <= 32767 && attempt < 2; ++attempt) {
        std::wstring value(capacity, L'\0');
        const auto count = GetEnvironmentVariableW(name, value.data(), capacity);
        if (!count) return {};
        if (count < capacity) { value.resize(count); return value; }
        capacity = count;
    }
    return {};
}

template<class Read>
bool visitList(std::wstring_view value, const Read &read) {
    for (;;) {
        const auto end = value.find(L';');
        auto item = value.substr(0, end);
        if (item.size() >= 2 && item.front() == L'"' && item.back() == L'"') {
            item.remove_prefix(1);
            item.remove_suffix(1);
        }
        if (!item.empty() && read(item)) return true;
        if (end == value.npos) return false;
        value.remove_prefix(end + 1);
    }
}

bool containsExtension(std::wstring_view extensions, std::wstring_view suffix) {
    return !suffix.empty() && visitList(extensions, [&](std::wstring_view ext) {
        return CompareStringOrdinal(ext.data(), int(ext.size()), suffix.data(), int(suffix.size()), TRUE) ==
               CSTR_EQUAL;
    });
}

std::wstring checkedFile(const std::filesystem::path &candidate) {
    std::error_code error;
    const auto path = std::filesystem::absolute(candidate, error).lexically_normal();
    return !error && std::filesystem::is_regular_file(path, error) ? path.generic_wstring() : std::wstring{};
}
}

std::wstring userFolder(UserFolder folder) {
    const auto &id = folder == UserFolder::documents ? FOLDERID_Documents : FOLDERID_LocalAppData;
    PWSTR value = nullptr;
    const auto status = SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &value);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(value, CoTaskMemFree);
    return SUCCEEDED(status) && value ? std::filesystem::path(value).generic_wstring() : std::wstring{};
}

std::string applicationDirectory() {
    for (DWORD capacity = 256; capacity <= 32768; capacity *= 2) {
        std::wstring path(capacity, L'\0');
        const auto used = GetModuleFileNameW(nullptr, path.data(), capacity);
        if (!used) return {};
        if (used < capacity) {
            path.resize(used);
            return parentPath(utf8Path(path));
        }
    }
    return {};
}

std::wstring findExecutable(std::wstring_view name) {
    if (name.empty() || name.find(L'\0') != name.npos) return {};
    const std::filesystem::path executable(name);
    if (executable.has_root_directory()) return checkedFile(executable);

    auto extensions = environment(L"PATHEXT");
    if (!containsExtension(extensions, L".EXE")) extensions = L".EXE;.COM;.BAT;.CMD";
    const auto suffix = executable.extension().native();
    const bool explicitExtension = containsExtension(extensions, suffix);
    std::wstring result;
    // Search only the supplied PATH entries. Check suffixes inside each
    // directory so an earlier directory always wins over a later one.
    visitList(environment(L"PATH"), [&](std::wstring_view directory) {
        const auto base = std::filesystem::path(directory) / executable;
        if (explicitExtension) {
            result = checkedFile(base);
            return !result.empty();
        }
        return visitList(extensions, [&](std::wstring_view ext) {
            if (ext.front() != L'.') return false;
            auto candidate = base;
            candidate += ext;
            result = checkedFile(candidate);
            return !result.empty();
        });
    });
    return result;
}
}
