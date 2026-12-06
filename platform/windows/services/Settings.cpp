// JuiSettings: typed key/value store persisted to one binary file.
//
// File layout, little endian: "JSET", u32 version (1), u32 record count, then
// for each record u8 kind, u16 key length, key bytes, u32 value length, value
// bytes. Numbers and flags are stored as fixed-width binary values.
//
// Memory holds the authoritative values under one mutex. A change bumps the
// generation and submits one thread-pool work item if none is pending; that
// item snapshots the newest values and replaces the file through a staging
// file. Writes run in generation order. Close waits for the
// work item and flushes.
#include <jui.h>
#include <windows.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <new>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

namespace {
constexpr char fileMagic[4] = {'J', 'S', 'E', 'T'};
constexpr uint32_t fileVersion = 1;
constexpr size_t keyLimit = 512, valueLimit = 1u << 20, fileLimit = 16u << 20;

struct Value {
    JuiSettingKind kind = JUI_SETTING_NONE;
    std::string data;
};
using Values = std::map<std::string, Value, std::less<>>;

std::wstring wide(const char *utf8) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    std::wstring out(size_t(size > 0 ? size - 1 : 0), L'\0');
    if (size > 1) MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out.data(), size);
    return out;
}
template <class T> bool take(std::string_view in, size_t &at, T &value) {
    if (in.size() - at < sizeof(T)) return false;
    std::memcpy(&value, in.data() + at, sizeof(T));
    at += sizeof(T);
    return true;
}
template <class T> std::string encodeNumber(T value) { return std::string(reinterpret_cast<const char *>(&value), sizeof(T)); }
} // namespace

struct JuiSettings {
    std::wstring file;
    std::mutex lock;
    std::mutex writeLock;
    Values values;
    uint64_t generation = 0, written = 0;
    bool pending = false;
    PTP_WORK work = nullptr;

    bool load();
    bool write(const Values &) const;
    bool flush(bool worker);
    void changed();
    static void CALLBACK run(PTP_CALLBACK_INSTANCE, void *self, PTP_WORK) noexcept;
};

bool JuiSettings::load() {
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    if (!stream) return false;
    const auto size = size_t(stream.tellg());
    if (size < 12 || size > fileLimit) return false;
    std::string in(size, '\0');
    stream.seekg(0);
    if (!stream.read(in.data(), std::streamsize(size))) return false;
    size_t at = 4;
    uint32_t version = 0, count = 0;
    if (std::memcmp(in.data(), fileMagic, 4) != 0 || !take(std::string_view(in), at, version) ||
        version != fileVersion || !take(std::string_view(in), at, count)) return false;
    Values loaded;
    const std::string_view view(in);
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t kind = 0;
        uint16_t keySize = 0;
        uint32_t valueSize = 0;
        if (!take(view, at, kind) || kind < JUI_SETTING_FLAG || kind > JUI_SETTING_BYTES) return false;
        if (!take(view, at, keySize) || keySize > keyLimit || view.size() - at < keySize) return false;
        std::string key(view.substr(at, keySize));
        at += keySize;
        if (!take(view, at, valueSize) || valueSize > valueLimit || view.size() - at < valueSize) return false;
        loaded[std::move(key)] = {JuiSettingKind(kind), std::string(view.substr(at, valueSize))};
        at += valueSize;
    }
    values = std::move(loaded);
    return true;
}

bool JuiSettings::write(const Values &snapshot) const {
    std::string out(fileMagic, 4);
    out += encodeNumber(fileVersion);
    out += encodeNumber(uint32_t(snapshot.size()));
    for (const auto &[key, value] : snapshot) {
        out.push_back(char(value.kind));
        out += encodeNumber(uint16_t(key.size()));
        out += key;
        out += encodeNumber(uint32_t(value.data.size()));
        out += value.data;
    }
    return !jui::filesystem::writeFileAtomic(file, out, true);
}

void CALLBACK JuiSettings::run(PTP_CALLBACK_INSTANCE, void *self, PTP_WORK) noexcept {
    auto &store = *static_cast<JuiSettings *>(self);
    try { store.flush(true); } catch (...) {}
}

// Call with lock held after changing values.
void JuiSettings::changed() {
    ++generation;
    if (pending || !work) return;
    pending = true;
    SubmitThreadpoolWork(work);
}

// Definitions take C linkage from the declarations in jui.h.
JgeStatus jui_settings_open(const char *path, JuiSettings **out) {
    if (!out) return JGE_INVALID_ARGUMENT;
    *out = nullptr;
    if (!path || !*path) return JGE_INVALID_ARGUMENT;
    auto *store = new (std::nothrow) JuiSettings;
    if (!store) return JGE_OUT_OF_MEMORY;
    store->file = wide(path);
    store->work = CreateThreadpoolWork(JuiSettings::run, store, nullptr);
    if (!store->work) { delete store; return JGE_OUT_OF_MEMORY; }
    store->load();
    *out = store;
    return JGE_OK;
}
void jui_settings_close(JuiSettings *store) {
    if (!store) return;
    WaitForThreadpoolWorkCallbacks(store->work, FALSE);
    CloseThreadpoolWork(store->work);
    store->work = nullptr;
    jui_settings_flush(store);
    delete store;
}
bool JuiSettings::flush(bool worker) {
    // Lock before taking the snapshot. Flush and background writes must not
    // publish out of order. Edits hold only the short-lived values lock.
    std::lock_guard writer(writeLock);
    Values snapshot;
    uint64_t snapshotGeneration;
    {
        std::lock_guard guard(lock);
        if (worker) pending = false;
        if (written == generation) return true;
        snapshot = values;
        snapshotGeneration = generation;
    }
    if (!write(snapshot)) return false;
    std::lock_guard guard(lock);
    written = snapshotGeneration;
    return true;
}
bool jui_settings_flush(JuiSettings *store) {
    try { return store && store->flush(false); } catch (...) { return false; }
}

namespace {
const Value *find(JuiSettings *store, const char *key, size_t bytes) {
    if (!store || !key) return nullptr;
    const auto found = store->values.find(std::string_view(key, bytes));
    return found == store->values.end() ? nullptr : &found->second;
}
void put(JuiSettings *store, const char *key, size_t bytes, JuiSettingKind kind, std::string data) {
    if (!store || !key || !bytes || bytes > keyLimit || data.size() > valueLimit) return;
    std::lock_guard guard(store->lock);
    const std::string_view name(key, bytes);
    auto found = store->values.find(name);
    if (found != store->values.end()) {
        if (found->second.kind == kind && found->second.data == data) return;
        found->second = {kind, std::move(data)};
    } else {
        store->values.emplace(std::string(name), Value{kind, std::move(data)});
    }
    store->changed();
}
} // namespace

JuiSettingKind jui_settings_kind(JuiSettings *store, const char *key, size_t bytes) {
    if (!store) return JUI_SETTING_NONE;
    std::lock_guard guard(store->lock);
    const auto *value = find(store, key, bytes);
    return value ? value->kind : JUI_SETTING_NONE;
}
bool jui_settings_flag(JuiSettings *store, const char *key, size_t bytes, bool fallback) {
    if (!store) return fallback;
    std::lock_guard guard(store->lock);
    const auto *value = find(store, key, bytes);
    if (!value) return fallback;
    switch (value->kind) {
    case JUI_SETTING_FLAG: return !value->data.empty() && value->data[0] != 0;
    case JUI_SETTING_NUMBER: { int64_t n = 0; std::memcpy(&n, value->data.data(), sizeof n); return n != 0; }
    case JUI_SETTING_TEXT: return value->data == "true" || value->data == "1";
    default: return fallback;
    }
}
int64_t jui_settings_number(JuiSettings *store, const char *key, size_t bytes, int64_t fallback) {
    if (!store) return fallback;
    std::lock_guard guard(store->lock);
    const auto *value = find(store, key, bytes);
    if (!value) return fallback;
    if (value->kind == JUI_SETTING_NUMBER && value->data.size() == sizeof(int64_t)) {
        int64_t n = 0;
        std::memcpy(&n, value->data.data(), sizeof n);
        return n;
    }
    if (value->kind == JUI_SETTING_FLAG) return !value->data.empty() && value->data[0] != 0;
    if (value->kind == JUI_SETTING_TEXT && !value->data.empty()) {
        char *end = nullptr;
        const auto n = std::strtoll(value->data.c_str(), &end, 10);
        if (end && *end == '\0') return n;
    }
    return fallback;
}
size_t jui_settings_read(JuiSettings *store, const char *key, size_t bytes, void *out, size_t capacity) {
    if (!store) return 0;
    std::lock_guard guard(store->lock);
    const auto *value = find(store, key, bytes);
    if (!value || (value->kind != JUI_SETTING_TEXT && value->kind != JUI_SETTING_BYTES)) return 0;
    if (out) std::memcpy(out, value->data.data(), std::min(capacity, value->data.size()));
    return out ? std::min(capacity, value->data.size()) : value->data.size();
}
void jui_settings_set_flag(JuiSettings *store, const char *key, size_t bytes, bool value) {
    put(store, key, bytes, JUI_SETTING_FLAG, std::string(1, char(value ? 1 : 0)));
}
void jui_settings_set_number(JuiSettings *store, const char *key, size_t bytes, int64_t value) {
    put(store, key, bytes, JUI_SETTING_NUMBER, encodeNumber(value));
}
void jui_settings_set_text(JuiSettings *store, const char *key, size_t bytes, const char *text, size_t size) {
    put(store, key, bytes, JUI_SETTING_TEXT, text && size ? std::string(text, size) : std::string());
}
void jui_settings_set_bytes(JuiSettings *store, const char *key, size_t bytes, const void *data, size_t size) {
    put(store, key, bytes, JUI_SETTING_BYTES, data && size ? std::string(static_cast<const char *>(data), size) : std::string());
}
void jui_settings_remove(JuiSettings *store, const char *key, size_t bytes) {
    if (!store || !key) return;
    std::lock_guard guard(store->lock);
    const auto found = store->values.find(std::string_view(key, bytes));
    if (found == store->values.end()) return;
    store->values.erase(found);
    store->changed();
}
void jui_settings_remove_group(JuiSettings *store, const char *prefix, size_t bytes) {
    if (!store || !prefix) return;
    std::lock_guard guard(store->lock);
    const std::string name(prefix, bytes), group = name + "/";
    bool removed = store->values.erase(name) > 0;
    for (auto it = store->values.lower_bound(group);
         it != store->values.end() && it->first.compare(0, group.size(), group) == 0;) {
        it = store->values.erase(it);
        removed = true;
    }
    if (removed) store->changed();
}
