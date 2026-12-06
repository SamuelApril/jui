#pragma once
#include <jui.h>
#include <windows.h>
#include <ole2.h>
#include <memory>
#include <string>
#include <vector>

namespace JuiOle {
template<class T> struct Release {
    void operator()(T *pointer) const noexcept { if (pointer) pointer->Release(); }
};
template<class T> using Handle = std::unique_ptr<T, Release<T>>;

struct Apartment {
    HRESULT status = OleInitialize(nullptr);
    ~Apartment() { if (SUCCEEDED(status)) OleUninitialize(); }
    Apartment() = default;
    Apartment(const Apartment &) = delete;
    Apartment &operator=(const Apartment &) = delete;
};

using Bytes = std::vector<char>;
struct Format {
    CLIPFORMAT id = 0;
    Bytes bytes;
};
constexpr uint32_t effects = JUI_DRAG_COPY | JUI_DRAG_MOVE | JUI_DRAG_LINK;
constexpr size_t formats = 16;

FORMATETC request(CLIPFORMAT id);
CLIPFORMAT format(const char *name);
CLIPFORMAT preferredFormat();
Bytes packFileDrop(const char *const *paths, size_t count);
std::vector<std::string> unpackFileDrop(const void *data, size_t size, size_t budget);
Handle<IDataObject> sourceData(const JuiDragSource &);
void reportTargetMove(IDataObject *);
}

struct JuiDragData {
    JuiDragData(IDataObject *value, const void *local, const void *type);
    JuiOle::Handle<IDataObject> object;
    const void *local;
    const void *type;
    mutable std::vector<std::string> paths;
    mutable std::vector<const char *> pathPointers;
    mutable std::string text;
    mutable std::vector<JuiOle::Format> formats;
    mutable size_t cachedBytes = 0;
    mutable uint32_t preferred = 0;
    mutable bool pathsRead = false, textRead = false, preferredRead = false;
};
