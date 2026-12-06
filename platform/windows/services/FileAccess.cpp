// Windows error text, file status, canonical paths, directory creation, removal, rename, copy
// and whole-file reads for UTF-8 paths. Each call maps to one Win32 or
// std::filesystem operation; none replaces an existing destination.
#include <jui.h>
#include <windows.h>
#include <objbase.h>
#include <cwchar>
#include <algorithm>
#include <filesystem>

namespace jui {
std::string systemMessage(uint32_t code) {
    wchar_t *message = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, code, 0, reinterpret_cast<wchar_t *>(&message), 0, nullptr);
    std::wstring text = message ? message : L"";
    LocalFree(message);
    while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ' || text.back() == L'.'))
        text.pop_back();
    if (text.empty()) return "Windows error " + std::to_string(code);
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(size > 0 ? size : 0), '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}
}

namespace jui::filesystem {
namespace fs = std::filesystem;
namespace {
std::error_code lastError() { return {int(GetLastError()), std::system_category()}; }

// Only paths beyond Win32's legacy limit need the extended spelling.
std::wstring metadataPath(std::string_view path) {
    auto wide = widePath(path);
    return wide.size() >= MAX_PATH ? systemPath(path) : std::move(wide);
}

// FILETIME counts 100 ns intervals since 1601. Zero means the time is unavailable.
int64_t unixMilliseconds(const FILETIME &time) noexcept {
    const auto ticks = int64_t(uint64_t(time.dwHighDateTime) << 32 | time.dwLowDateTime);
    return ticks ? ticks / 10000 - 11644473600000LL : 0;
}
}

FileStatus status(std::string_view path) noexcept {
    FileStatus out;
    if (path.empty()) return out;
    try {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(metadataPath(path).c_str(), GetFileExInfoStandard, &data)) return out;
        out.exists = true;
        out.directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        out.file = !out.directory;
        out.link = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        out.bytes = out.directory ? 0 : int64_t(uint64_t(data.nFileSizeHigh) << 32 | data.nFileSizeLow);
        out.modified = unixMilliseconds(data.ftLastWriteTime);
        out.created = unixMilliseconds(data.ftCreationTime);
    } catch (...) {}
    return out;
}
std::string mimeType(std::string_view path) {
    constexpr auto fallback = "application/octet-stream";
    const auto extension = suffix(path);
    if (extension.empty() || extension.find('\0') != extension.npos) return fallback;
    const auto key = L"." + widePath(extension);
    wchar_t value[256]{};
    DWORD bytes = sizeof(value);
    if (RegGetValueW(HKEY_CLASSES_ROOT, key.c_str(), L"Content Type", RRF_RT_REG_SZ,
                     nullptr, value, &bytes) != ERROR_SUCCESS || !value[0]) return fallback;
    return utf8Path(value);
}
bool exists(std::string_view path) noexcept { return status(path).exists; }
bool isFile(std::string_view path) noexcept { return status(path).file; }
bool isDirectory(std::string_view path) noexcept { return status(path).directory; }

static std::string finalPath(HANDLE handle) {
    std::wstring buffer(MAX_PATH, L'\0');
    DWORD size = GetFinalPathNameByHandleW(handle, buffer.data(), DWORD(buffer.size()), FILE_NAME_NORMALIZED);
    if (size >= buffer.size()) {
        buffer.resize(size);
        size = GetFinalPathNameByHandleW(handle, buffer.data(), DWORD(buffer.size()), FILE_NAME_NORMALIZED);
    }
    if (!size || size >= buffer.size()) return {};
    buffer.resize(size);
    // Drop the \\?\ prefix; \\?\UNC\server\share becomes //server/share.
    if (buffer.rfind(L"\\\\?\\UNC\\", 0) == 0) buffer = L"\\\\" + buffer.substr(8);
    else if (buffer.rfind(L"\\\\?\\", 0) == 0) buffer = buffer.substr(4);
    return utf8Path(buffer);
}

std::string canonicalPath(std::string_view path) {
    if (path.empty()) return {};
    const HANDLE handle = CreateFileW(metadataPath(path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    struct Close { HANDLE handle; ~Close(){ CloseHandle(handle); } } close{handle};
    return finalPath(handle);
}

std::string File::finalPath() const {
    return handle_ ? filesystem::finalPath(static_cast<HANDLE>(handle_)) : std::string{};
}

std::error_code createDirectory(std::string_view path) {
    if (CreateDirectoryW(widePath(path).c_str(), nullptr)) return {};
    return lastError();
}
std::error_code createDirectories(std::string_view path) {
    std::error_code error;
    fs::create_directories(fs::path(widePath(path)), error);
    if (error && isDirectory(path)) error.clear();
    return error;
}
std::error_code removeFile(std::string_view path) {
    if (DeleteFileW(widePath(path).c_str())) return {};
    return lastError();
}
std::error_code removeTree(std::string_view path) {
    std::error_code error;
    // MSVC's remove_all removes symbolic links and junctions without
    // entering them.
    fs::remove_all(fs::path(widePath(path)), error);
    return error;
}
std::error_code renamePath(std::string_view from, std::string_view to) {
    if (MoveFileExW(widePath(from).c_str(), widePath(to).c_str(), 0)) return {};
    return lastError();
}
std::error_code copyFile(std::string_view from, std::string_view to) {
    if (CopyFileW(widePath(from).c_str(), widePath(to).c_str(), TRUE)) return {};
    return lastError();
}

std::optional<uint64_t> availableSpace(std::string_view path) {
    // The caller's quota-aware free bytes on the volume that holds path.
    ULARGE_INTEGER available{};
    if (!GetDiskFreeSpaceExW(metadataPath(path).c_str(), &available, nullptr, nullptr)) return std::nullopt;
    return uint64_t(available.QuadPart);
}

std::optional<std::string> readFile(std::string_view path, size_t limit) {
    const HANDLE handle = CreateFileW(widePath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return std::nullopt;
    std::optional<std::string> out;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(handle, &size) && size.QuadPart >= 0 && uint64_t(size.QuadPart) <= limit) {
        try {
            std::string bytes(size_t(size.QuadPart), '\0');
            size_t done = 0;
            bool failed = false;
            while (done < bytes.size()) {
                DWORD read = 0;
                const DWORD chunk = DWORD(std::min<size_t>(bytes.size() - done, 1u << 20));
                if (!ReadFile(handle, bytes.data() + done, chunk, &read, nullptr)) { failed = true; break; }
                if (!read) break; // The file shrank while reading.
                done += read;
            }
            if (!failed) {
                bytes.resize(done);
                out = std::move(bytes);
            }
        } catch (...) {}
    }
    CloseHandle(handle);
    return out;
}

bool File::open(std::string_view path, Mode mode) {
    close();
    const bool reading = mode == Mode::read;
    const HANDLE handle = CreateFileW(systemPath(path).c_str(), reading ? GENERIC_READ : GENERIC_WRITE,
        reading ? FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE : 0, nullptr,
        reading ? OPEN_EXISTING : CREATE_NEW, FILE_ATTRIBUTE_NORMAL | (reading ? FILE_FLAG_SEQUENTIAL_SCAN : 0), nullptr);
    if (handle == INVALID_HANDLE_VALUE) { error_ = lastError(); return false; }
    handle_ = handle;
    error_.clear();
    return true;
}
void File::close() noexcept {
    if (handle_) CloseHandle(static_cast<HANDLE>(handle_));
    handle_ = nullptr;
}
int64_t File::read(char *out, size_t size) noexcept {
    DWORD got = 0;
    if (!handle_ || !ReadFile(static_cast<HANDLE>(handle_), out, DWORD(std::min<size_t>(size, 1u << 30)), &got, nullptr)) {
        error_ = lastError();
        return -1;
    }
    return got;
}
bool File::readExact(char *out, size_t size) noexcept {
    while (size) {
        const auto got = read(out, size);
        if (got <= 0) return false;
        out += got;
        size -= size_t(got);
    }
    return true;
}
std::optional<std::string> File::readAll(size_t limit) {
    std::string out;
    char buffer[64 * 1024];
    for (int64_t got; (got = read(buffer, sizeof(buffer))) != 0;) {
        if (got < 0 || out.size() + size_t(got) > limit) return std::nullopt;
        out.append(buffer, size_t(got));
    }
    return out;
}
bool File::write(std::string_view bytes) noexcept {
    while (!bytes.empty()) {
        DWORD wrote = 0;
        if (!handle_ || !WriteFile(static_cast<HANDLE>(handle_), bytes.data(), DWORD(std::min<size_t>(bytes.size(), 1u << 30)), &wrote, nullptr) || !wrote) {
            error_ = lastError();
            return false;
        }
        bytes.remove_prefix(wrote);
    }
    return true;
}
bool File::rewind() noexcept {
    LARGE_INTEGER zero{};
    if (handle_ && SetFilePointerEx(static_cast<HANDLE>(handle_), zero, nullptr, FILE_BEGIN)) return true;
    error_ = lastError();
    return false;
}
bool File::flush() noexcept {
    if (handle_ && FlushFileBuffers(static_cast<HANDLE>(handle_))) return true;
    error_ = lastError();
    return false;
}
int64_t File::size() const noexcept {
    LARGE_INTEGER value{};
    return handle_ && GetFileSizeEx(static_cast<HANDLE>(handle_), &value) ? int64_t(value.QuadPart) : -1;
}
TemporaryDirectory::TemporaryDirectory() {
    wchar_t base[MAX_PATH + 1]{};
    const DWORD length = GetTempPathW(MAX_PATH + 1, base);
    if (!length || length > MAX_PATH) return;
    // A random name, retried on the rare collision; never reuse an existing folder.
    for (int attempt = 0; attempt < 8 && path_.empty(); ++attempt) {
        GUID id{};
        if (FAILED(CoCreateGuid(&id))) return;
        wchar_t name[64]{};
        swprintf_s(name, L"jui-%08lx%04x%04x", id.Data1, id.Data2, id.Data3);
        const auto candidate = utf8Path(std::wstring(base, length) + name);
        if (!createDirectory(candidate)) path_ = candidate;
    }
}
TemporaryDirectory::~TemporaryDirectory() {
    if (!path_.empty()) removeTree(path_);
}
}
