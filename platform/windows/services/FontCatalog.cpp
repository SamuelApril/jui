// jui::fonts::Catalog on Windows (see jui.h).
//
// A background WorkQueue lane enumerates the DirectWrite system collection
// (family names, each face's weight, italic, style name and local file) and
// posts an immutable snapshot to the owner thread. The collection's
// expiration event (IDWriteFontCollection3, Windows 10 1803+) is armed with a
// one-shot handle wait; when Windows installs or removes a font it fires and a
// fresh scan replaces the snapshot, then subscribers are notified. Nothing
// here runs on the UI thread except merging the finished snapshot.
#include <jui.h>
#include <windows.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <algorithm>
#include <map>
#include <mutex>

namespace jui::fonts {
namespace {
using Microsoft::WRL::ComPtr;

std::string utf8(const wchar_t *text, size_t length) {
    if (!length) return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text, int(length), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(std::max(bytes, 0)), '\0');
    if (bytes > 0) WideCharToMultiByte(CP_UTF8, 0, text, int(length), out.data(), bytes, nullptr, nullptr);
    return out;
}
// English name when present, otherwise the first localized name.
std::string localized(IDWriteLocalizedStrings *names) {
    if (!names || !names->GetCount()) return {};
    UINT32 index = 0; BOOL exists = FALSE;
    if (FAILED(names->FindLocaleName(L"en-us", &index, &exists)) || !exists) index = 0;
    UINT32 length = 0;
    if (FAILED(names->GetStringLength(index, &length))) return {};
    std::wstring text(length + 1, L'\0');
    if (FAILED(names->GetString(index, text.data(), length + 1))) return {};
    return utf8(text.data(), length);
}
std::string filePath(IDWriteFont *font) {
    ComPtr<IDWriteFontFace> face;
    UINT32 count = 1;
    ComPtr<IDWriteFontFile> file;
    if (FAILED(font->CreateFontFace(&face)) || FAILED(face->GetFiles(&count, &file)) || !file) return {};
    const void *key = nullptr; UINT32 keySize = 0;
    ComPtr<IDWriteFontFileLoader> loader;
    ComPtr<IDWriteLocalFontFileLoader> local;
    if (FAILED(file->GetReferenceKey(&key, &keySize)) || FAILED(file->GetLoader(&loader)) ||
        FAILED(loader.As(&local))) return {};
    UINT32 length = 0;
    if (FAILED(local->GetFilePathLengthFromKey(key, keySize, &length))) return {};
    std::wstring path(length + 1, L'\0');
    if (FAILED(local->GetFilePathFromKey(key, keySize, path.data(), length + 1))) return {};
    return utf8(path.data(), length);
}
struct Scan {
    std::vector<Family> families;
    ComPtr<IDWriteFontCollection> collection; // keeps the expiration event valid
    HANDLE expiration = nullptr;
};
Scan enumerate() {
    Scan out;
    ComPtr<IDWriteFactory3> factory;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory3),
                                   reinterpret_cast<IUnknown **>(factory.GetAddressOf())))) return out;
    ComPtr<IDWriteFontCollection1> collection;
    if (FAILED(factory->GetSystemFontCollection(FALSE, &collection, TRUE)) || !collection) return out;
    ComPtr<IDWriteFontCollection3> expiring;
    if (SUCCEEDED(collection.As(&expiring))) out.expiration = expiring->GetExpirationEvent();
    out.collection = collection;
    const auto count = collection->GetFontFamilyCount();
    out.families.reserve(count);
    for (UINT32 i = 0; i < count && out.families.size() < 8192; ++i) {
        ComPtr<IDWriteFontFamily> family;
        ComPtr<IDWriteLocalizedStrings> names;
        if (FAILED(collection->GetFontFamily(i, &family)) || FAILED(family->GetFamilyNames(&names))) continue;
        Family entry{localized(names.Get()), {}};
        if (entry.name.empty() || entry.name.front() == '@') continue; // vertical CJK aliases
        const auto fonts = family->GetFontCount();
        for (UINT32 f = 0; f < fonts && entry.faces.size() < 64; ++f) {
            ComPtr<IDWriteFont> font;
            if (FAILED(family->GetFont(f, &font)) || font->GetSimulations() != DWRITE_FONT_SIMULATIONS_NONE) continue;
            ComPtr<IDWriteLocalizedStrings> style;
            Face face;
            face.weight = uint16_t(font->GetWeight());
            face.italic = font->GetStyle() != DWRITE_FONT_STYLE_NORMAL;
            if (SUCCEEDED(font->GetFaceNames(&style))) face.style = localized(style.Get());
            face.file = filePath(font.Get());
            entry.faces.push_back(std::move(face));
        }
        if (entry.faces.empty()) continue;
        std::sort(entry.faces.begin(), entry.faces.end(), [](const Face &a, const Face &b) {
            return a.weight != b.weight ? a.weight < b.weight : !a.italic && b.italic;
        });
        out.families.push_back(std::move(entry));
    }
    std::sort(out.families.begin(), out.families.end(), [](const Family &a, const Family &b) {
        return text::fold(a.name) < text::fold(b.name);
    });
    // Several localized families can resolve to one English name.
    out.families.erase(std::unique(out.families.begin(), out.families.end(),
        [](const Family &a, const Family &b) { return text::fold(a.name) == text::fold(b.name); }), out.families.end());
    return out;
}
}

struct Catalog::State {
    Snapshot snapshot = std::make_shared<const std::vector<Family>>();
    uint64_t revision = 0, nextListener = 1;
    std::map<uint64_t, Task> listeners;
    WorkQueue lane{2, WorkPriority::background};
    Dispatch dispatch = uiDispatch();
    ComPtr<IDWriteFontCollection> collection;
    JuiHandleWait *wait = nullptr;
    bool scanning = false, again = false;
    std::shared_ptr<std::atomic_bool> alive = std::make_shared<std::atomic_bool>(true);

    void scan() {
        if (scanning) { again = true; return; }
        scanning = true;
        lane.submit([this, alive = alive, dispatch = dispatch] {
            auto result = std::make_shared<Scan>(enumerate());
            post(dispatch, [this, alive, result] { if (*alive) land(std::move(*result)); });
        });
    }
    void land(Scan result) {
        scanning = false;
        collection = std::move(result.collection);
        snapshot = std::make_shared<const std::vector<Family>>(std::move(result.families));
        ++revision;
        if (result.expiration && dispatch) {
            if (!wait) jui_win32_wait_create(dispatch.get(), [](void *state) { static_cast<State *>(state)->scan(); }, this, &wait);
            if (wait) jui_win32_wait_arm(wait, result.expiration);
        }
        // Copy: a listener may unsubscribe while being notified.
        const auto notify = listeners;
        for (const auto &[id, listener] : notify) if (listener) listener();
        if (std::exchange(again, false)) scan();
    }
};

Catalog &Catalog::installed() {
    // Process lifetime: never destroyed, so no wait or lane outlives the
    // dispatcher during static destruction at exit.
    static Catalog *catalog = new Catalog;
    return *catalog;
}
Catalog::Catalog() : state_(std::make_unique<State>()) { state_->scan(); }
Catalog::~Catalog() {
    *state_->alive = false;
    if (state_->wait) jui_handle_wait_destroy(state_->wait);
    state_->lane.clear();
    state_->lane.wait();
}
Snapshot Catalog::snapshot() const { return state_->snapshot; }
uint64_t Catalog::revision() const { return state_->revision; }
uint64_t Catalog::subscribe(Task task) {
    if (!task) return 0;
    const auto id = state_->nextListener++;
    state_->listeners.emplace(id, std::move(task));
    return id;
}
void Catalog::unsubscribe(uint64_t id) { state_->listeners.erase(id); }
const Family *Catalog::find(std::string_view name) const {
    const auto key = text::fold(name);
    const auto &families = *state_->snapshot;
    const auto it = std::lower_bound(families.begin(), families.end(), key,
        [](const Family &family, const std::string &value) { return text::fold(family.name) < value; });
    return it != families.end() && text::fold(it->name) == key ? &*it : nullptr;
}
}
