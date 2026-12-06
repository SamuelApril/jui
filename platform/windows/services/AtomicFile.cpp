#include <jui.h>
#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <filesystem>

namespace jui::filesystem {
namespace {
std::error_code failure(DWORD error = GetLastError()) noexcept {
    return {static_cast<int>(error), std::system_category()};
}

std::wstring windowsPath(std::filesystem::path path) {
    auto native = path.make_preferred().native();
    if (native.compare(0, 4, L"\\\\?\\") == 0) return native;
    if (native.compare(0, 2, L"\\\\") == 0) return L"\\\\?\\UNC\\" + native.substr(2);
    return L"\\\\?\\" + native;
}

bool resolveFile(std::filesystem::path &path, std::error_code &error) {
    for (unsigned depth = 0; depth < 128; ++depth) {
        const auto native = windowsPath(path);
        const auto attributes = GetFileAttributesW(native.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const auto code = GetLastError();
            if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return true;
            error = failure(code);
            return false;
        }
        if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            const auto status = std::filesystem::symlink_status(native, error);
            if (error) return false;
            if (std::filesystem::is_symlink(status)) {
                // Stage beside the target so the save keeps the directory entry
                // for the link, including links to files that have yet to exist.
                const auto target = std::filesystem::read_symlink(native, error);
                if (error) return false;
                path = (path.parent_path() / target).lexically_normal();
                continue;
            }
        }
        if (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY)) {
            error = failure(ERROR_ACCESS_DENIED);
            return false;
        }
        return true;
    }
    error = failure(ERROR_CANT_RESOLVE_FILENAME);
    return false;
}
}

struct AtomicFile::State {
    std::wstring destination, stage;
    HANDLE handle = INVALID_HANDLE_VALUE;
    std::error_code writeError;
    bool dirty = true, ownsStage = false;

    ~State() {
        close();
        if (ownsStage) DeleteFileW(stage.c_str());
    }
    void close() noexcept {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(std::exchange(handle, INVALID_HANDLE_VALUE));
    }
};

AtomicFile::AtomicFile(std::unique_ptr<State> state) : state_(std::move(state)) {}
AtomicFile::~AtomicFile() = default;

std::unique_ptr<AtomicFile> AtomicFile::open(std::wstring_view name, std::error_code &error, bool createParents) {
    error.clear();
    if (name.empty() || name.find(L'\0') != name.npos) {
        error = failure(ERROR_INVALID_NAME);
        return {};
    }
    auto path = std::filesystem::absolute(std::filesystem::path(name), error).lexically_normal();
    if (error) return {};
    if (!path.has_filename()) { error = failure(ERROR_INVALID_NAME); return {}; }
    if (!resolveFile(path, error)) return {};
    const auto directory = path.parent_path();
    if (createParents) {
        std::filesystem::create_directories(directory, error);
        if (error) return {};
    }
    auto state = std::make_unique<State>();
    state->destination = windowsPath(path);
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        // Create with exclusive allocation so concurrent writers each keep
        // their own sibling file and a collision can never truncate data.
        GUID id{};
        wchar_t suffix[39];
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, suffix, 39)) {
            error = failure(ERROR_GEN_FAILURE);
            return {};
        }
        state->stage = windowsPath(directory / (std::wstring(L".juicer-save-") + suffix + L".tmp"));
        state->handle = CreateFileW(state->stage.c_str(), GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (state->handle != INVALID_HANDLE_VALUE) {
            state->ownsStage = true;
            return std::unique_ptr<AtomicFile>(new AtomicFile(std::move(state)));
        }
        const auto code = GetLastError();
        if (code != ERROR_ALREADY_EXISTS && code != ERROR_FILE_EXISTS) {
            error = failure(code);
            return {};
        }
    }
    error = failure(ERROR_FILE_EXISTS);
    return {};
}

std::error_code AtomicFile::append(std::string_view bytes) noexcept {
    auto &state = *state_;
    if (state.handle == INVALID_HANDLE_VALUE) return failure(ERROR_INVALID_HANDLE);
    while (!state.writeError && !bytes.empty()) {
        const auto request = DWORD(std::min(size_t(MAXDWORD), bytes.size()));
        DWORD written = 0;
        if (!WriteFile(state.handle, bytes.data(), request, &written, nullptr)) state.writeError = failure();
        else if (!written) state.writeError = failure(ERROR_WRITE_FAULT);
        else { state.dirty = true; bytes.remove_prefix(written); }
    }
    return state.writeError;
}

std::error_code AtomicFile::flush() noexcept {
    auto &state = *state_;
    if (state.writeError) return state.writeError;
    if (state.handle == INVALID_HANDLE_VALUE) return failure(ERROR_INVALID_HANDLE);
    if (state.dirty && !FlushFileBuffers(state.handle)) return state.writeError = failure();
    state.dirty = false;
    return {};
}

std::error_code AtomicFile::rewind() noexcept {
    LARGE_INTEGER start{};
    return SetFilePointerEx(state_->handle, start, nullptr, FILE_BEGIN) ? std::error_code{} : failure();
}

std::optional<size_t> AtomicFile::read(char *data, size_t capacity) noexcept {
    DWORD count = 0;
    if (capacity == 0) return 0;
    if (!data || !ReadFile(state_->handle, data, DWORD(std::min(size_t(MAXDWORD), capacity)), &count, nullptr))
        return std::nullopt;
    return size_t(count);
}

std::error_code AtomicFile::commit(Replace mode) noexcept {
    auto &state = *state_;
    if (const auto error = flush()) return error;
    state.close();
    const auto publish = [&] {
        return MoveFileExW(state.stage.c_str(), state.destination.c_str(), MOVEFILE_WRITE_THROUGH) != 0;
    };
    const auto replace = [&] {
        return ReplaceFileW(state.destination.c_str(), state.stage.c_str(), nullptr, 0, nullptr, nullptr) != 0;
    };
    auto success = mode == Replace::create ? publish() : replace();
    if (!success && mode == Replace::overwrite && GetLastError() == ERROR_FILE_NOT_FOUND) {
        success = publish();
        if (!success && (GetLastError() == ERROR_ALREADY_EXISTS || GetLastError() == ERROR_FILE_EXISTS))
            success = replace();
    }
    if (!success) return failure();
    state.ownsStage = false;
    return {};
}

std::error_code writeFileAtomic(std::wstring_view path, std::string_view bytes, bool createParents) {
    std::error_code error;
    auto file = AtomicFile::open(path, error, createParents);
    if (!file) return error;
    if (const auto failure = file->append(bytes)) return failure;
    return file->commit();
}
}
