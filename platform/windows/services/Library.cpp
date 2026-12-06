#include <jui.h>
#include <windows.h>

namespace jui {

bool Library::open(std::string_view path) {
    close();
    if (path.empty() || path.find('\0') != path.npos) {
        error_ = ERROR_INVALID_PARAMETER;
        return false;
    }
    // Use the supplied file's directory for its dependencies, plus Windows'
    // default safe directories. The current directory is not searched.
    const auto absolute = filesystem::widePath(filesystem::nativePath(filesystem::absolutePath(path)));
    module_ = LoadLibraryExW(absolute.c_str(), nullptr,
                            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    error_ = module_ ? ERROR_SUCCESS : GetLastError();
    return isOpen();
}

void Library::close() noexcept {
    if (auto *module = std::exchange(module_, nullptr)) FreeLibrary(static_cast<HMODULE>(module));
}

Library::Symbol Library::symbol(const char *name) noexcept {
    if (!module_ || !name || !*name) {
        error_ = ERROR_INVALID_PARAMETER;
        return nullptr;
    }
    const auto address = GetProcAddress(static_cast<HMODULE>(module_), name);
    error_ = address ? ERROR_SUCCESS : GetLastError();
    return reinterpret_cast<Symbol>(address);
}

} // namespace jui
