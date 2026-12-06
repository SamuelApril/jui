#include "DragData.h"
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <string_view>
#include <unordered_set>
#include <utility>

using namespace JuiOle;
namespace {
struct Medium {
    STGMEDIUM storage{};
    const void *data = nullptr;
    size_t size = 0;
    bool received = false;

    Medium(IDataObject *object, CLIPFORMAT id, size_t limit) {
        if (!object || !id) return;
        auto query = request(id);
        received = SUCCEEDED(object->GetData(&query, &storage));
        if (!received || storage.tymed != TYMED_HGLOBAL || !storage.hGlobal) return;
        size = GlobalSize(storage.hGlobal);
        if (size && size <= limit) data = GlobalLock(storage.hGlobal);
    }
    ~Medium() {
        if (data) GlobalUnlock(storage.hGlobal);
        if (received) ReleaseStgMedium(&storage);
    }
    Medium(const Medium &) = delete;
    Medium &operator=(const Medium &) = delete;
};

std::wstring wide(std::string_view value, UINT codePage = CP_UTF8) {
    if (value.empty() || value.size() > JUI_DRAG_MAX_BYTES) return {};
    const DWORD flags = codePage == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0;
    const auto count = MultiByteToWideChar(codePage, flags, value.data(), int(value.size()), nullptr, 0);
    if (!count) return {};
    std::wstring out(size_t(count), L'\0');
    if (MultiByteToWideChar(codePage, flags, value.data(), int(value.size()), out.data(), count) != count) return {};
    return out;
}

std::string utf8(std::wstring_view value, size_t budget) {
    if (value.empty()) return {};
    const auto count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), int(value.size()), nullptr, 0, nullptr, nullptr);
    if (!count || size_t(count) > budget) return {};
    std::string out(size_t(count), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), int(value.size()), out.data(), count, nullptr, nullptr) != count) return {};
    return out;
}

template<class Char, class Convert>
bool readPaths(const Char *first, const Char *last, size_t budget,
               std::vector<std::string> &paths, Convert convert) {
    // Validate the complete double-NUL-terminated list before exposing rows.
    while (first != last && *first) {
        const auto end = std::find(first, last, Char{});
        if (end == last || paths.size() == JUI_DRAG_MAX_PATHS) return false;
        auto path = convert(first, size_t(end - first), budget);
        if (path.empty() || path.size() >= budget) return false;
        budget -= path.size() + 1;
        std::replace(path.begin(), path.end(), '\\', '/');
        paths.push_back(std::move(path));
        first = end + 1;
    }
    return first != last && !paths.empty();
}

}

std::vector<std::string> JuiOle::unpackFileDrop(const void *raw, size_t length, size_t budget) {
    if (!raw || length < sizeof(DROPFILES) || length > budget) return {};
    const auto *bytes = static_cast<const char *>(raw);
    DROPFILES files{};
    std::memcpy(&files, bytes, sizeof files);
    if (files.pFiles < sizeof files || files.pFiles >= length) return {};
    const auto *start = bytes + files.pFiles;
    const auto size = length - files.pFiles;
    std::vector<std::string> paths;
    bool valid = false;
    if (files.fWide) {
        if (files.pFiles % alignof(wchar_t)) return {};
        const auto *begin = reinterpret_cast<const wchar_t *>(start);
        valid = readPaths(begin, begin + size / sizeof(wchar_t), budget, paths,
                          [](const wchar_t *value, size_t count, size_t left) {
                              return utf8({value, count}, left);
                          });
    } else {
        valid = readPaths(start, start + size, budget, paths,
                          [](const char *value, size_t count, size_t left) {
                              return utf8(wide({value, count}, CP_ACP), left);
                          });
    }
    if (!valid) return {};
    if (paths.size() == 1) return paths;
    // Preserve the Shell order and avoid copying long paths during deduplication.
    std::array<bool, JUI_DRAG_MAX_PATHS> repeated{};
    {
        std::unordered_set<std::string_view> seen;
        seen.reserve(paths.size());
        for (size_t i = 0; i < paths.size(); ++i)
            repeated[i] = !seen.insert(paths[i]).second;
    }
    size_t kept = 0;
    for (size_t i = 0; i < paths.size(); ++i) {
        if (repeated[i]) continue;
        if (kept != i) paths[kept] = std::move(paths[i]);
        ++kept;
    }
    paths.resize(kept);
    return paths;
}

namespace {
void loadPaths(const JuiDragData &data) {
    const auto budget = JUI_DRAG_MAX_BYTES - data.cachedBytes;
    const Medium medium(data.object.get(), CF_HDROP, budget);
    data.paths = unpackFileDrop(medium.data, medium.size, budget);
    data.pathPointers.reserve(data.paths.size());
    for (const auto &path : data.paths) {
        data.cachedBytes += path.size() + 1;
        data.pathPointers.push_back(path.c_str());
    }
}

void loadText(const JuiDragData &data) {
    const auto budget = JUI_DRAG_MAX_BYTES - data.cachedBytes;
    const Medium medium(data.object.get(), CF_UNICODETEXT, budget);
    if (!medium.data) return;
    const auto *begin = static_cast<const wchar_t *>(medium.data);
    const auto *limit = begin + medium.size / sizeof(wchar_t);
    const auto *end = std::find(begin, limit, L'\0');
    if (end == limit) return;
    data.text = utf8({begin, size_t(end - begin)}, budget);
    // Windows uses CRLF, while native document input accepts LF separators.
    size_t write = 0;
    for (size_t read = 0; read < data.text.size(); ++read) {
        if (data.text[read] == '\r' && read + 1 < data.text.size() && data.text[read + 1] == '\n') continue;
        data.text[write++] = data.text[read];
    }
    data.text.resize(write);
    data.cachedBytes += write;
}

class DataObject final : public IDataObject {
public:
    bool add(CLIPFORMAT id, Bytes bytes, bool replace = false) {
        if (!id || bytes.empty()) return false;
        auto current = std::find_if(entries_.begin(), entries_.end(), [=](const Format &entry) { return entry.id == id; });
        const auto previous = current == entries_.end() ? 0 : current->bytes.size();
        if (bytes.size() > JUI_DRAG_MAX_BYTES - (total_ - previous)) return false;
        const auto added = bytes.size();
        if (current == entries_.end()) {
            if (entries_.size() >= formats) return false;
            entries_.push_back({id, std::move(bytes)});
        } else {
            if (!replace) return false;
            current->bytes = std::move(bytes);
        }
        total_ = total_ - previous + added;
        return true;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IDataObject) return E_NOINTERFACE;
        *out = static_cast<IDataObject *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --refs_;
        if (!remaining) delete this;
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC *format) override {
        if (!format) return E_POINTER;
        if (!(format->tymed & TYMED_HGLOBAL)) return DV_E_TYMED;
        if (format->dwAspect != DVASPECT_CONTENT) return DV_E_DVASPECT;
        if (format->lindex != -1) return DV_E_LINDEX;
        if (format->ptd) return DV_E_DVTARGETDEVICE;
        return lookup(format->cfFormat) ? S_OK : DV_E_FORMATETC;
    }
    HRESULT STDMETHODCALLTYPE GetData(FORMATETC *format, STGMEDIUM *out) override {
        if (!out) return E_POINTER;
        *out = {};
        const auto status = QueryGetData(format);
        if (FAILED(status)) return status;
        const auto &bytes = lookup(format->cfFormat)->bytes;
        auto allocation = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes.size());
        if (!allocation) return E_OUTOFMEMORY;
        auto *target = GlobalLock(allocation);
        if (!target) { GlobalFree(allocation); return E_OUTOFMEMORY; }
        std::memcpy(target, bytes.data(), bytes.size());
        GlobalUnlock(allocation);
        out->tymed = TYMED_HGLOBAL;
        out->hGlobal = allocation;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC *format, STGMEDIUM *medium, BOOL release) override {
        if (!format || !medium) return E_POINTER;
        if (!(format->tymed & TYMED_HGLOBAL) || medium->tymed != TYMED_HGLOBAL || !medium->hGlobal) return DV_E_TYMED;
        if (format->lindex != -1 || format->ptd || format->dwAspect != DVASPECT_CONTENT) return DV_E_FORMATETC;
        const auto size = GlobalSize(medium->hGlobal);
        if (!size || size > JUI_DRAG_MAX_BYTES) return STG_E_MEDIUMFULL;
        const auto *data = static_cast<const char *>(GlobalLock(medium->hGlobal));
        if (!data) return STG_E_MEDIUMFULL;
        bool success = false;
        try { success = add(format->cfFormat, Bytes(data, data + size), true); } catch (...) {}
        GlobalUnlock(medium->hGlobal);
        if (!success) return STG_E_MEDIUMFULL;
        if (release) ReleaseStgMedium(medium);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (direction != DATADIR_GET) return E_NOTIMPL;
        std::array<FORMATETC, formats> requested{};
        for (size_t i = 0; i < entries_.size(); ++i) requested[i] = request(entries_[i].id);
        return SHCreateStdEnumFmtEtc(UINT(entries_.size()), requested.data(), out);
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC *, STGMEDIUM *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC *, FORMATETC *out) override {
        if (!out) return E_POINTER;
        out->ptd = nullptr;
        return DATA_S_SAMEFORMATETC;
    }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC *, DWORD, IAdviseSink *, DWORD *) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA **) override { return OLE_E_ADVISENOTSUPPORTED; }

private:
    const Format *lookup(CLIPFORMAT id) const {
        const auto found = std::find_if(entries_.begin(), entries_.end(), [=](const Format &entry) { return entry.id == id; });
        return found == entries_.end() ? nullptr : &*found;
    }
    ULONG refs_ = 1;
    size_t total_ = 0;
    std::vector<Format> entries_;
};

}

Bytes JuiOle::packFileDrop(const char *const *paths, size_t count) {
    if (!paths || !count || count > JUI_DRAG_MAX_PATHS) return {};
    const DROPFILES header{sizeof(DROPFILES), {}, FALSE, TRUE};
    const auto *raw = reinterpret_cast<const char *>(&header);
    Bytes bytes(raw, raw + sizeof header);
    for (size_t i = 0; i < count; ++i) {
        if (!paths[i]) return {};
        auto path = wide(paths[i]);
        if (path.empty() || path.size() > 32767) return {};
        std::replace(path.begin(), path.end(), L'/', L'\\');
        const auto length = (path.size() + 1) * sizeof(wchar_t);
        if (length + sizeof(wchar_t) > JUI_DRAG_MAX_BYTES - bytes.size()) return {};
        const auto *first = reinterpret_cast<const char *>(path.c_str());
        bytes.insert(bytes.end(), first, first + length);
    }
    bytes.insert(bytes.end(), sizeof(wchar_t), 0);
    return bytes;
}

namespace {
Bytes packText(std::string_view value) {
    if (value.find('\0') != std::string_view::npos) return {};
    const auto text = wide(value);
    if (text.empty()) return {};
    size_t extra = 0;
    for (size_t i = 0; i < text.size(); ++i)
        if (text[i] == L'\n' && (!i || text[i - 1] != L'\r')) ++extra;
    if (text.size() + extra >= JUI_DRAG_MAX_BYTES / sizeof(wchar_t)) return {};
    Bytes bytes((text.size() + extra + 1) * sizeof(wchar_t));
    if (!extra) {
        std::memcpy(bytes.data(), text.data(), text.size() * sizeof(wchar_t));
        return bytes;
    }
    size_t offset = 0;
    const auto write = [&](wchar_t ch) {
        std::memcpy(bytes.data() + offset, &ch, sizeof ch);
        offset += sizeof ch;
    };
    // CF_UNICODETEXT uses CRLF. Leave authored CRLF sequences intact.
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\n' && (!i || text[i - 1] != L'\r')) write(L'\r');
        write(text[i]);
    }
    return bytes;
}
}

FORMATETC JuiOle::request(CLIPFORMAT id) {
    return {id, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
}

CLIPFORMAT JuiOle::format(const char *name) {
    if (!name || !*name) return 0;
    const auto native = wide(name);
    if (native.empty() || native.size() > 255) return 0;
    return CLIPFORMAT(RegisterClipboardFormatW(native.c_str()));
}

CLIPFORMAT JuiOle::preferredFormat() {
    static const auto id = CLIPFORMAT(RegisterClipboardFormatW(L"Preferred DropEffect"));
    return id;
}

Handle<IDataObject> JuiOle::sourceData(const JuiDragSource &source) {
    if (source.path_count > JUI_DRAG_MAX_PATHS || (source.path_count && !source.paths) ||
        source.text_bytes > JUI_DRAG_MAX_BYTES || (source.text_bytes && !source.text) ||
        source.format_count > formats - 3 || (source.format_count && !source.formats) ||
        !(source.path_count || source.text_bytes || source.format_count || source.local_type))
        return {};
    Handle<DataObject> data(new DataObject);
    if (source.path_count && !data->add(CF_HDROP, packFileDrop(source.paths, source.path_count))) return {};
    if (source.text_bytes && !data->add(CF_UNICODETEXT, packText({source.text, source.text_bytes}))) return {};
    for (size_t i = 0; i < source.format_count; ++i) {
        const auto &entry = source.formats[i];
        if (!entry.data || !entry.bytes || entry.bytes > JUI_DRAG_MAX_BYTES) return {};
        const auto *first = static_cast<const char *>(entry.data);
        if (!data->add(format(entry.name), Bytes(first, first + entry.bytes))) return {};
    }
    if (source.preferred) {
        const DWORD action = source.preferred;
        const auto *first = reinterpret_cast<const char *>(&action);
        if (!data->add(preferredFormat(), Bytes(first, first + sizeof action))) return {};
    }
    // A purely local drag still needs a format for OLE to enumerate.
    if (!(source.path_count || source.text_bytes || source.format_count || source.preferred) &&
        !data->add(format("JUI Local Drag"), Bytes{1})) return {};
    return Handle<IDataObject>(data.release());
}

void JuiOle::reportTargetMove(IDataObject *object) {
    const auto id = format("Performed DropEffect");
    if (!id) return;
    const auto allocation = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
    if (!allocation) return;
    auto query = request(id);
    STGMEDIUM medium{};
    medium.tymed = TYMED_HGLOBAL;
    medium.hGlobal = allocation;
    if (FAILED(object->SetData(&query, &medium, TRUE))) ReleaseStgMedium(&medium);
}

JuiDragData::JuiDragData(IDataObject *value, const void *context, const void *type)
    : object(value), local(context), type(type) {
    if (value) value->AddRef();
}

bool jui_drag_has(const JuiDragData *data, const char *name) {
    if (!data || !data->object) return false;
    try {
        const auto id = format(name);
        auto query = request(id);
        return id && data->object->QueryGetData(&query) == S_OK;
    } catch (...) { return false; }
}

const char *const *jui_drag_paths(const JuiDragData *data, size_t *count) {
    if (!count) return nullptr;
    *count = 0;
    if (!data) return nullptr;
    try {
        if (!data->pathsRead) {
            data->pathsRead = true;
            loadPaths(*data);
        }
        *count = data->pathPointers.size();
        return *count ? data->pathPointers.data() : nullptr;
    } catch (...) { return nullptr; }
}

const char *jui_drag_text(const JuiDragData *data, size_t *bytes) {
    if (!bytes) return nullptr;
    *bytes = 0;
    if (!data) return nullptr;
    try {
        if (!data->textRead) {
            data->textRead = true;
            loadText(*data);
        }
        *bytes = data->text.size();
        return *bytes ? data->text.data() : nullptr;
    } catch (...) { return nullptr; }
}

const void *jui_drag_bytes(const JuiDragData *data, const char *name, size_t *bytes) {
    if (!bytes) return nullptr;
    *bytes = 0;
    if (!data) return nullptr;
    try {
        const auto id = format(name);
        if (!id) return nullptr;
        auto found = std::find_if(data->formats.begin(), data->formats.end(), [=](const Format &item) { return item.id == id; });
        if (found == data->formats.end()) {
            if (data->formats.size() >= formats) return nullptr;
            const Medium medium(data->object.get(), id, JUI_DRAG_MAX_BYTES - data->cachedBytes);
            const auto *first = static_cast<const char *>(medium.data);
            data->formats.push_back({id, first ? Bytes(first, first + medium.size) : Bytes{}});
            found = std::prev(data->formats.end());
            data->cachedBytes += found->bytes.size();
        }
        *bytes = found->bytes.size();
        return *bytes ? found->bytes.data() : nullptr;
    } catch (...) { return nullptr; }
}

uint32_t jui_drag_preferred(const JuiDragData *data) {
    if (!data) return JUI_DRAG_NONE;
    try {
        if (!data->preferredRead) {
            data->preferredRead = true;
            const auto id = preferredFormat();
            const Medium medium(data->object.get(), id, 64);
            DWORD action = 0;
            if (medium.data && medium.size >= sizeof action) std::memcpy(&action, medium.data, sizeof action);
            data->preferred = action & effects;
        }
        return data->preferred;
    } catch (...) { return JUI_DRAG_NONE; }
}

const void *jui_drag_local_context(const JuiDragData *data, const void *type) {
    return data && type && type == data->type ? data->local : nullptr;
}
