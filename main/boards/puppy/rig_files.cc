#include "rig_files.h"

#include "rig_py.h"

#include <cstdio>
#include <vector>

#if defined(ESP_PLATFORM)
#include "settings.h"

#include <esp_log.h>
#include <nvs.h>
#include <nvs_flash.h>
#endif

namespace {

constexpr size_t kMaxFiles = 3;
constexpr size_t kMaxBytes = 1200;
constexpr size_t kReserve = 100;
const char* kOrder = "@order";
const char* kTemp = "@tmp";

enum class Why { Ok, Name, Miss, Space, Big, Many, Io };

struct Item {
    std::string name;
    std::string bytes;
};

struct Slot {
    bool live;
    bool writing;
    std::string name;
    std::string data;
    size_t pos;
    Slot() : live(false), writing(false), pos(0) {}
};

RigFsStore g_store{};
bool g_ready = false;
bool g_registered = false;
void (*g_log)(const char*, void*) = nullptr;
void* g_log_user = nullptr;
void (*g_obs)(void*) = nullptr;
void* g_obs_user = nullptr;
int g_execs = 0;
Slot g_slots[4];

size_t BlobEntries(size_t n) {
    if (n <= 8) {
        return 1;
    }
    return 2 + (n + 31) / 32;
}

bool Get(const char* key, std::string* out) {
    if (!g_ready || g_store.get == nullptr) {
        return false;
    }
    return g_store.get(g_store.user, key, out);
}

bool Put(const char* key, const std::string& value) {
    if (!g_ready || g_store.put == nullptr) {
        return false;
    }
    return g_store.put(g_store.user, key, value);
}

bool Del(const char* key) {
    if (!g_ready || g_store.del == nullptr) {
        return false;
    }
    return g_store.del(g_store.user, key);
}

void Stats(size_t* used, size_t* free_entries) {
    *used = 0;
    *free_entries = 0;
    if (!g_ready || g_store.stats == nullptr) {
        return;
    }
    g_store.stats(g_store.user, used, free_entries);
}

void CollectKey(const char* key, void* user) {
    std::vector<std::string>* keys = static_cast<std::vector<std::string>*>(user);
    if (key != nullptr) {
        keys->push_back(key);
    }
}

void Keys(std::vector<std::string>* keys) {
    keys->clear();
    if (!g_ready || g_store.keys == nullptr) {
        return;
    }
    g_store.keys(g_store.user, CollectKey, keys);
}

void Log(const char* reason, size_t files, size_t nbytes) {
    char buf[80];
    std::snprintf(buf, sizeof(buf), "error=%s files=%u bytes=%u", reason, static_cast<unsigned>(files),
                  static_cast<unsigned>(nbytes));
    if (g_log != nullptr) {
        g_log(buf, g_log_user);
    }
#if defined(ESP_PLATFORM)
    ESP_LOGW("rigfs", "%s", buf);
#endif
}

bool Normalize(const std::string& raw, std::string* name) {
    std::string s = raw;
    if (!s.empty() && s[0] == '/') {
        s.erase(s.begin());
    }
    if (s.empty() || s.size() > 15) {
        return false;
    }
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
        if (!ok) {
            return false;
        }
    }
    *name = s;
    return true;
}

std::vector<Item> Load() {
    std::vector<Item> files;
    std::string order;
    if (!Get(kOrder, &order)) {
        return files;
    }
    size_t i = 0;
    while (i < order.size()) {
        size_t j = order.find('\n', i);
        if (j == std::string::npos) {
            j = order.size();
        }
        std::string name = order.substr(i, j - i);
        i = j + 1;
        if (name.empty()) {
            continue;
        }
        std::string body;
        if (!Get(name.c_str(), &body)) {
            continue;
        }
        Item item;
        item.name = name;
        item.bytes = body;
        files.push_back(item);
    }
    return files;
}

std::string Join(const std::vector<Item>& files) {
    std::string order;
    for (size_t n = 0; n < files.size(); ++n) {
        if (n != 0) {
            order.push_back('\n');
        }
        order += files[n].name;
    }
    return order;
}

int Find(const std::vector<Item>& files, const std::string& name) {
    for (size_t n = 0; n < files.size(); ++n) {
        if (files[n].name == name) {
            return static_cast<int>(n);
        }
    }
    return -1;
}

Why ReadNamed(const std::string& raw, std::string* body) {
    std::string name;
    if (!Normalize(raw, &name)) {
        return Why::Name;
    }
    std::vector<Item> files = Load();
    int found = Find(files, name);
    if (found < 0) {
        return Why::Miss;
    }
    *body = files[static_cast<size_t>(found)].bytes;
    return Why::Ok;
}

Why Commit(const std::string& raw, const std::string& bytes) {
    std::string name;
    if (!Normalize(raw, &name)) {
        return Why::Name;
    }
    if (bytes.size() > kMaxBytes) {
        return Why::Big;
    }
    Del(kTemp);
    std::vector<Item> files = Load();
    int found = Find(files, name);
    if (found < 0 && files.size() >= kMaxFiles) {
        return Why::Many;
    }
    std::string old_order;
    bool had_order = Get(kOrder, &old_order);
    std::vector<Item> next = files;
    if (found < 0) {
        Item item;
        item.name = name;
        item.bytes = bytes;
        next.push_back(item);
    } else {
        next[static_cast<size_t>(found)].bytes = bytes;
    }
    std::string new_order = Join(next);
    size_t used = 0;
    size_t free_entries = 0;
    Stats(&used, &free_entries);
    size_t old_len = found < 0 ? 0 : files[static_cast<size_t>(found)].bytes.size();
    size_t before = (found < 0 ? 0 : BlobEntries(old_len)) + (had_order ? BlobEntries(old_order.size()) : 0);
    size_t after = BlobEntries(bytes.size()) + BlobEntries(new_order.size());
    if (free_entries + before < after || free_entries + before - after < kReserve) {
        return Why::Space;
    }
    if (!Put(kTemp, bytes)) {
        Del(kTemp);
        return Why::Io;
    }
    if (!Put(name.c_str(), bytes)) {
        Del(kTemp);
        return Why::Io;
    }
    if (!Put(kOrder, new_order)) {
        if (found < 0) {
            Del(name.c_str());
        } else if (!Put(name.c_str(), files[static_cast<size_t>(found)].bytes)) {
            Del(kTemp);
            return Why::Io;
        }
        Del(kTemp);
        return Why::Io;
    }
    Del(kTemp);
    return Why::Ok;
}

Why RemoveNamed(const std::string& raw) {
    std::string name;
    if (!Normalize(raw, &name)) {
        return Why::Name;
    }
    std::vector<Item> files = Load();
    int found = Find(files, name);
    if (found < 0) {
        return Why::Miss;
    }
    if (!Del(name.c_str())) {
        return Why::Io;
    }
    files.erase(files.begin() + found);
    if (files.empty()) {
        Del(kOrder);
        return Why::Ok;
    }
    if (!Put(kOrder, Join(files))) {
        return Why::Io;
    }
    return Why::Ok;
}

void Discard(void*) {
    for (size_t n = 0; n < 4; ++n) {
        g_slots[n].live = false;
        g_slots[n].writing = false;
        g_slots[n].name.clear();
        g_slots[n].data.clear();
        g_slots[n].pos = 0;
    }
}

const char* WhyText(Why why) {
    if (why == Why::Name) {
        return "nombre";
    }
    if (why == Why::Miss) {
        return "ausente";
    }
    if (why == Why::Space) {
        return "sin espacio";
    }
    if (why == Why::Big) {
        return "grande";
    }
    if (why == Why::Many) {
        return "llena";
    }
    return "io";
}

void RaiseWhy(Why why) {
    size_t files = Load().size();
    Log(WhyText(why), files, 0);
    if (why == Why::Name) {
        RigPyRaise("ValueError", "nombre");
        return;
    }
    RigPyRaise("OSError", WhyText(why));
}

Slot* SelfSlot() {
    Slot* slot = static_cast<Slot*>(RigPySelf());
    if (slot == nullptr || !slot->live) {
        RigPyRaise("OSError", "cerrado");
        return nullptr;
    }
    return slot;
}

void PyOpen(void*) {
    if (RigPyArgc() != 2) {
        RigPyRaise("ValueError", "modo");
        return;
    }
    if (RigPyArgKind(0) != kRigPyStr || RigPyArgKind(1) != kRigPyStr) {
        RigPyRaise("TypeError", "str expected");
        return;
    }
    size_t nlen = 0;
    const char* raw_p = RigPyArgStr(0, &nlen);
    size_t mlen = 0;
    const char* mode_p = RigPyArgStr(1, &mlen);
    std::string mode(mode_p, mlen);
    bool reading = mode == "rb";
    bool writing = mode == "wb";
    if (!reading && !writing) {
        RigPyRaise("ValueError", "modo");
        return;
    }
    std::string name;
    if (!Normalize(std::string(raw_p, nlen), &name)) {
        RaiseWhy(Why::Name);
        return;
    }
    Slot* slot = nullptr;
    for (size_t n = 0; n < 4; ++n) {
        if (!g_slots[n].live) {
            slot = &g_slots[n];
            break;
        }
    }
    if (slot == nullptr) {
        RigPyRaise("OSError", "llena");
        return;
    }
    slot->live = true;
    slot->writing = writing;
    slot->name = name;
    slot->pos = 0;
    slot->data.clear();
    if (reading) {
        std::string body;
        Why why = ReadNamed(name, &body);
        if (why != Why::Ok) {
            slot->live = false;
            RaiseWhy(why);
            return;
        }
        slot->data.swap(body);
    }
    RigPyReturnObject(slot, "rigfile");
}

void PyRead(void*) {
    Slot* slot = SelfSlot();
    if (slot == nullptr) {
        return;
    }
    if (slot->writing) {
        RigPyRaise("OSError", "modo");
        return;
    }
    if (slot->pos > slot->data.size()) {
        slot->pos = slot->data.size();
    }
    size_t n = slot->data.size() - slot->pos;
    if (RigPyArgc() >= 1) {
        int64_t want = RigPyArgInt(0);
        if (want < 0) {
            RigPyRaise("ValueError", "modo");
            return;
        }
        if (static_cast<size_t>(want) < n) {
            n = static_cast<size_t>(want);
        }
    }
    const uint8_t* p = reinterpret_cast<const uint8_t*>(slot->data.data());
    RigPyReturnBytes(n == 0 ? nullptr : p + slot->pos, n);
    slot->pos += n;
}

void PyWrite(void*) {
    Slot* slot = SelfSlot();
    if (slot == nullptr) {
        return;
    }
    if (!slot->writing) {
        RigPyRaise("OSError", "modo");
        return;
    }
    size_t n = 0;
    const uint8_t* p = RigPyArgBytes(0, &n);
    if (slot->data.size() + n > kMaxBytes) {
        RaiseWhy(Why::Big);
        return;
    }
    slot->data.append(reinterpret_cast<const char*>(p), n);
    RigPyReturnInt(static_cast<int64_t>(n));
}

void PyClose(void*) {
    Slot* slot = SelfSlot();
    if (slot == nullptr) {
        return;
    }
    bool writing = slot->writing;
    std::string name = slot->name;
    std::string data = slot->data;
    slot->live = false;
    slot->writing = false;
    slot->data.clear();
    slot->name.clear();
    if (!writing) {
        RigPyReturnNone();
        return;
    }
    Why why = Commit(name, data);
    if (why != Why::Ok) {
        RaiseWhy(why);
        return;
    }
    RigPyReturnNone();
}

void PyList(void*) {
    if (RigPyArgc() > 1) {
        RigPyRaise("TypeError", "listdir");
        return;
    }
    if (RigPyArgc() == 1) {
        size_t n = 0;
        const char* path = RigPyArgStr(0, &n);
        if (n != 1 || path[0] != '/') {
            RigPyRaise("OSError", "ruta");
            return;
        }
    }
    std::vector<Item> files = Load();
    RigPyReturnList();
    for (size_t n = 0; n < files.size(); ++n) {
        RigPyListPushStr(files[n].name.data(), files[n].name.size());
    }
}

void PyRemove(void*) {
    if (RigPyArgc() != 1) {
        RigPyRaise("TypeError", "remove");
        return;
    }
    size_t n = 0;
    const char* raw = RigPyArgStr(0, &n);
    Why why = RemoveNamed(std::string(raw, n));
    if (why != Why::Ok) {
        RaiseWhy(why);
        return;
    }
    RigPyReturnNone();
}

int B64Val(char c) {
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

bool A2B(const std::string& in, std::string* out) {
    std::string clean;
    for (size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            continue;
        }
        clean.push_back(c);
    }
    if (clean.size() % 4 != 0) {
        return false;
    }
    out->clear();
    for (size_t i = 0; i < clean.size(); i += 4) {
        int v[4];
        int pad = 0;
        for (int k = 0; k < 4; ++k) {
            char c = clean[i + static_cast<size_t>(k)];
            if (c == '=') {
                v[k] = 0;
                pad++;
            } else {
                v[k] = B64Val(c);
                if (v[k] < 0) {
                    return false;
                }
            }
        }
        if (pad > 2) {
            return false;
        }
        out->push_back(static_cast<char>((v[0] << 2) | (v[1] >> 4)));
        if (pad < 2) {
            out->push_back(static_cast<char>(((v[1] & 15) << 4) | (v[2] >> 2)));
        }
        if (pad < 1) {
            out->push_back(static_cast<char>(((v[2] & 3) << 6) | v[3]));
        }
    }
    return true;
}

std::string B2A(const uint8_t* data, size_t n) {
    static const char kTab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    size_t i = 0;
    while (i + 3 <= n) {
        unsigned v = (static_cast<unsigned>(data[i]) << 16) | (static_cast<unsigned>(data[i + 1]) << 8) |
                     static_cast<unsigned>(data[i + 2]);
        o.push_back(kTab[(v >> 18) & 63]);
        o.push_back(kTab[(v >> 12) & 63]);
        o.push_back(kTab[(v >> 6) & 63]);
        o.push_back(kTab[v & 63]);
        i += 3;
    }
    if (i < n) {
        unsigned v = static_cast<unsigned>(data[i]) << 16;
        if (i + 1 < n) {
            v |= static_cast<unsigned>(data[i + 1]) << 8;
        }
        o.push_back(kTab[(v >> 18) & 63]);
        o.push_back(kTab[(v >> 12) & 63]);
        if (i + 1 < n) {
            o.push_back(kTab[(v >> 6) & 63]);
            o.push_back('=');
        } else {
            o.push_back('=');
            o.push_back('=');
        }
    }
    o.push_back('\n');
    return o;
}

void PyA2B(void*) {
    if (RigPyArgc() != 1) {
        RigPyRaise("TypeError", "a2b_base64");
        return;
    }
    size_t n = 0;
    const uint8_t* p = RigPyArgBytes(0, &n);
    std::string out;
    if (!A2B(std::string(reinterpret_cast<const char*>(p), n), &out)) {
        RigPyRaise("ValueError", "base64");
        return;
    }
    RigPyReturnBytes(reinterpret_cast<const uint8_t*>(out.data()), out.size());
}

void PyB2A(void*) {
    if (RigPyArgc() != 1) {
        RigPyRaise("TypeError", "b2a_base64");
        return;
    }
    size_t n = 0;
    const uint8_t* p = RigPyArgBytes(0, &n);
    std::string out = B2A(p, n);
    RigPyReturnBytes(reinterpret_cast<const uint8_t*>(out.data()), out.size());
}

void OnExec(const char* name, size_t len, void*) {
    std::string body;
    Why why = ReadNamed(name == nullptr ? std::string() : std::string(name, len), &body);
    if (why != Why::Ok) {
        RaiseWhy(why);
        return;
    }
    g_execs++;
    if (g_obs != nullptr) {
        g_obs(g_obs_user);
    }
    RigPyExecNested(body.data(), body.size());
}

#if defined(ESP_PLATFORM)
bool NvsGet(void*, const char* key, std::string* out) {
    Settings settings("rigfs", false);
    return settings.GetBlob(key, out);
}

bool NvsPut(void*, const char* key, const std::string& value) {
    Settings settings("rigfs", true);
    return settings.SetBlob(key, value);
}

bool NvsDel(void*, const char* key) {
    Settings settings("rigfs", true);
    settings.EraseKey(key);
    return true;
}

void NvsStats(void*, size_t* used, size_t* free_entries) {
    nvs_stats_t stats{};
    if (nvs_get_stats("nvs", &stats) != ESP_OK) {
        *used = 0;
        *free_entries = 0;
        return;
    }
    *used = stats.used_entries;
    *free_entries = stats.free_entries;
}

void NvsKeys(void*, void (*each)(const char* key, void* each_user), void* each_user) {
    nvs_iterator_t it = nullptr;
    esp_err_t err = nvs_entry_find("nvs", "rigfs", NVS_TYPE_ANY, &it);
    while (err == ESP_OK) {
        nvs_entry_info_t info;
        if (nvs_entry_info(it, &info) == ESP_OK && each != nullptr) {
            each(info.key, each_user);
        }
        err = nvs_entry_next(&it);
    }
    nvs_release_iterator(it);
}
#endif

}  // namespace

void RigFsSetStore(const RigFsStore* store) {
    if (store == nullptr) {
        g_ready = false;
        g_store = RigFsStore{};
        return;
    }
    g_store = *store;
    g_ready = true;
}

void RigFsSetLog(void (*fn)(const char* line, void* user), void* user) {
    g_log = fn;
    g_log_user = user;
}

void RigFsSetExecObserver(void (*fn)(void* user), void* user) {
    g_obs = fn;
    g_obs_user = user;
}

void RigFsUseDeviceStore() {
#if defined(ESP_PLATFORM)
    if (g_ready) {
        return;
    }
    RigFsStore store{};
    store.get = NvsGet;
    store.put = NvsPut;
    store.del = NvsDel;
    store.stats = NvsStats;
    store.keys = NvsKeys;
    store.user = nullptr;
    g_store = store;
    g_ready = true;
#endif
}

void RigFsRegister() {
    if (g_registered) {
        return;
    }
    g_registered = true;
    RigPyInit();
    RigPyRegisterBuiltin("open", PyOpen, nullptr);
    RigPyRegisterFn("os", "listdir", PyList, nullptr);
    RigPyRegisterFn("os", "remove", PyRemove, nullptr);
    RigPyRegisterFn("ubinascii", "a2b_base64", PyA2B, nullptr);
    RigPyRegisterFn("ubinascii", "b2a_base64", PyB2A, nullptr);
    RigPyRegisterMethod("rigfile", "read", PyRead, nullptr);
    RigPyRegisterMethod("rigfile", "write", PyWrite, nullptr);
    RigPyRegisterMethod("rigfile", "close", PyClose, nullptr);
    RigPySetExecFile(OnExec, nullptr);
    RigPySetDiscard(Discard, nullptr);
}

void RigFsBoot() {
    Discard(nullptr);
    Del(kTemp);
    std::vector<Item> files = Load();
    std::string order;
    bool had = Get(kOrder, &order);
    std::string rebuilt = Join(files);
    if (had && rebuilt != order) {
        if (rebuilt.empty()) {
            Del(kOrder);
        } else {
            Put(kOrder, rebuilt);
        }
    }
    std::vector<std::string> keys;
    Keys(&keys);
    for (size_t n = 0; n < keys.size(); ++n) {
        if (keys[n] == kOrder || keys[n] == kTemp) {
            continue;
        }
        if (Find(files, keys[n]) >= 0) {
            continue;
        }
        Del(keys[n].c_str());
    }
    Del(kTemp);
}

int RigFsExecCount() {
    return g_execs;
}
