#include "host/Window.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
// Balance only our own successful COM initialization, including S_FALSE.
struct Apartment { HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); } };
bool wide(const char *value, std::wstring &out) {
    if (!value) { out.clear(); return true; }
    const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, nullptr, 0);
    if (count <= 0 || count > 32768) return false;
    out.resize(size_t(count));
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, out.data(), count)) return false;
    out.pop_back();
    return true;
}

void initialLocation(IFileDialog &dialog, std::wstring path, bool folder) {
    if (path.empty()) return;
    std::replace(path.begin(), path.end(), L'/', L'\\');
    const auto attributes = GetFileAttributesW(path.c_str());
    if (!folder && (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))) {
        const auto separator = path.find_last_of(L'\\');
        const auto name = separator == std::wstring::npos ? 0 : separator + 1;
        dialog.SetFileName(path.c_str() + name);
        path.resize(name);
    }
    ComPtr<IShellItem> start;
    if (!path.empty() && SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&start))))
        dialog.SetFolder(start.Get());
}
}

int jui_win32_pick_folder(JuiWindow *owner, const char *title, const char *initial, char *output, size_t capacity) {
    if (owner && (owner->owner != GetCurrentThreadId() || !owner->handle)) return JUI_INVALID_VIEW;
    const JuiFileDialogDesc desc{sizeof(desc), JUI_ABI_VERSION, JUI_FILE_FOLDER,
        owner ? owner->handle : nullptr, title, initial, nullptr, 0, nullptr};
    return jui_file_dialog(&desc, output, capacity);
}

int jui_win32_open_external(void *owner, const char *target) {
    const auto requested = owner ? static_cast<HWND>(owner) : jui::eventWindow();
    const auto root = requested ? GetAncestor(requested, GA_ROOT) : nullptr;
    if (requested && (!root || GetWindowThreadProcessId(root, nullptr) != GetCurrentThreadId()))
        return JUI_INVALID_VIEW;
    try {
        std::wstring value;
        if (!wide(target, value) || value.empty()) return JUI_INVALID_VIEW;
        Apartment apartment;
        if (FAILED(apartment.result)) return JUI_PLATFORM_ERROR;
        // Use the shell's association and no command line. The app's UI loop
        // stays available for completion by a registered handler.
        SHELLEXECUTEINFOW command{};
        command.cbSize = sizeof(command);
        command.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_ASYNCOK;
        command.hwnd = root;
        command.lpVerb = L"open";
        command.lpFile = value.c_str();
        command.nShow = SW_SHOWNORMAL;
        return ShellExecuteExW(&command) ? JUI_OK : JUI_PLATFORM_ERROR;
    } catch (...) {
        return JUI_PLATFORM_ERROR;
    }
}

int jui_file_dialog(const JuiFileDialogDesc *desc, char *output, size_t capacity) {
    if (!desc || desc->size < sizeof(*desc) || desc->abi_version != JUI_ABI_VERSION ||
        !output || !capacity || desc->mode > JUI_FILE_FOLDER || desc->filter_count > 64 ||
        (desc->filter_count && (!desc->filters || desc->mode == JUI_FILE_FOLDER)) ||
        (desc->default_extension && desc->mode != JUI_FILE_SAVE)) return JUI_INVALID_VIEW;
    const auto requested = desc->owner ? static_cast<HWND>(desc->owner) : jui::eventWindow();
    const auto owner = requested ? GetAncestor(requested, GA_ROOT) : nullptr;
    if (requested && (!owner || GetWindowThreadProcessId(owner, nullptr) != GetCurrentThreadId() ||
        GetWindowThreadProcessId(requested, nullptr) != GetCurrentThreadId())) return JUI_INVALID_VIEW;
    try {
        std::wstring caption, initial, extension;
        if (!wide(desc->title, caption) || !wide(desc->initial, initial) ||
            !wide(desc->default_extension, extension)) return JUI_INVALID_VIEW;

        // Build stable UTF-16 storage before passing pointers to COM.
        struct Filter { std::wstring name, patterns; };
        std::vector<Filter> filters(desc->filter_count);
        std::vector<COMDLG_FILTERSPEC> specs;
        specs.reserve(filters.size());
        for (uint32_t i = 0; i < desc->filter_count; ++i) {
            auto &filter = filters[i];
            if (!wide(desc->filters[i].name, filter.name) || !wide(desc->filters[i].patterns, filter.patterns) ||
                filter.name.empty() || filter.patterns.empty()) return JUI_INVALID_VIEW;
            specs.push_back({filter.name.c_str(), filter.patterns.c_str()});
        }
        Apartment apartment;
        if (FAILED(apartment.result)) return JUI_PLATFORM_ERROR;

        const bool save = desc->mode == JUI_FILE_SAVE;
        const bool folder = desc->mode == JUI_FILE_FOLDER;
        ComPtr<IFileDialog> dialog;
        if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog,
            nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
            return JUI_PLATFORM_ERROR;
        FILEOPENDIALOGOPTIONS flags{};
        if (FAILED(dialog->GetOptions(&flags)) || FAILED(dialog->SetOptions(flags |
            FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR |
            (folder ? FOS_PICKFOLDERS : save ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST)))) return JUI_PLATFORM_ERROR;
        if (!caption.empty() && FAILED(dialog->SetTitle(caption.c_str()))) return JUI_PLATFORM_ERROR;
        if (!specs.empty() && FAILED(dialog->SetFileTypes(UINT(specs.size()), specs.data()))) return JUI_PLATFORM_ERROR;
        if (!extension.empty() && FAILED(dialog->SetDefaultExtension(extension.c_str()))) return JUI_PLATFORM_ERROR;
        initialLocation(*dialog.Get(), std::move(initial), folder);
        const auto result = dialog->Show(owner);
        if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return JUI_CANCELLED;
        if (FAILED(result)) return JUI_PLATFORM_ERROR;
        ComPtr<IShellItem> item;
        if (FAILED(dialog->GetResult(&item))) return JUI_PLATFORM_ERROR;
        PWSTR rawPath = nullptr;
        if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &rawPath))) return JUI_PLATFORM_ERROR;
        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(rawPath, CoTaskMemFree);
        const auto count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.get(), -1, nullptr, 0, nullptr, nullptr);
        if (count <= 0 || size_t(count) > capacity) return JUI_INVALID_VIEW;
        // Convert into a candidate before publishing: failure leaves caller data intact.
        std::string candidate(size_t(count), '\0');
        if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.get(), -1,
            candidate.data(), count, nullptr, nullptr)) return JUI_PLATFORM_ERROR;
        memcpy(output, candidate.data(), candidate.size());
        return JUI_OK;
    } catch (...) { return JUI_PLATFORM_ERROR; }
}

namespace jui {
std::optional<std::string> chooseFile(void *owner, JuiFileDialogMode mode, std::string_view title,
                                      std::string_view initial, std::initializer_list<JuiFileFilter> filters,
                                      const char *defaultExtension) {
    const std::string caption(title), start = filesystem::nativePath(initial);
    const JuiFileDialogDesc desc{sizeof(desc), JUI_ABI_VERSION, mode, owner, caption.c_str(),
        start.empty() ? nullptr : start.c_str(), filters.begin(), uint32_t(filters.size()), defaultExtension};
    // A Windows path holds up to 32,767 UTF-16 units; the buffer lives only
    // for the modal operation.
    std::string result(32768 * 3, '\0');
    if (jui_file_dialog(&desc, result.data(), result.size()) != JUI_OK) return std::nullopt;
    result.resize(std::strlen(result.c_str()));
    std::replace(result.begin(), result.end(), '\\', '/');
    return result;
}
}
