#include "dog_move.h"
#include "rig_blocks_ble.h"
#include "rig_files.h"
#include "rig_module.h"
#include "rig_py.h"
#include "rig_repl.h"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include <windows.h>

namespace {

int failures = 0;
std::string py_out;

struct Row {
    std::string key;
    std::string val;
};

struct FakeState {
    std::map<std::string, std::string> kv;
    size_t free_entries;
    FakeState() : free_entries(10000) {}
};

void Fail(const std::string& key) {
    std::cout << "FAIL " << key << "\n";
    failures++;
}

void Pass(const std::string& key) {
    std::cout << "ok " << key << "\n";
}

void Check(bool condition, const std::string& key) {
    if (condition) {
        Pass(key);
        return;
    }
    Fail(key);
}

std::string ReadOpened(std::ifstream& in) {
    std::string text;
    char buf[4096];
    while (in) {
        in.read(buf, sizeof(buf));
        text.append(buf, static_cast<size_t>(in.gcount()));
    }
    return text;
}

std::string ReadRepoFile(const char* path) {
    std::ifstream direct(path, std::ios::binary);
    if (direct) {
        return ReadOpened(direct);
    }
    char exe[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return {};
    }
    std::string dir(exe, n);
    const auto slash = dir.find_last_of("\\/");
    if (slash == std::string::npos) {
        return {};
    }
    dir.resize(slash);
    std::ifstream from_exe(dir + "\\..\\..\\" + path, std::ios::binary);
    if (!from_exe) {
        return {};
    }
    return ReadOpened(from_exe);
}

std::vector<Row> LoadFixture(const std::string& text) {
    std::vector<Row> rows;
    size_t i = 0;
    while (i < text.size()) {
        size_t end = text.find('\n', i);
        if (end == std::string::npos) {
            end = text.size();
        }
        std::string line = text.substr(i, end - i);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            size_t sp = line.find(' ');
            Row row;
            if (sp == std::string::npos) {
                row.key = line;
            } else {
                row.key = line.substr(0, sp);
                row.val = line.substr(sp + 1);
            }
            rows.push_back(row);
        }
        i = end + 1;
    }
    return rows;
}

const Row* FindOne(const std::vector<Row>& rows, const std::string& key) {
    for (size_t n = 0; n < rows.size(); ++n) {
        if (rows[n].key == key) {
            return &rows[n];
        }
    }
    return nullptr;
}

std::string UuidText(const uint8_t le[16]) {
    char out[37];
    std::snprintf(out, sizeof(out),
                  "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", le[15], le[14],
                  le[13], le[12], le[11], le[10], le[9], le[8], le[7], le[6], le[5], le[4], le[3], le[2],
                  le[1], le[0]);
    return out;
}

bool ParseInt(const std::string& text, int* out) {
    if (text.empty()) {
        return false;
    }
    int value = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
        value = value * 10 + (text[i] - '0');
    }
    *out = value;
    return true;
}

std::string DrainAll() {
    std::string out;
    uint8_t buf[64];
    size_t n = 0;
    while ((n = RigReplDrain(buf, sizeof(buf))) > 0) {
        out.append(reinterpret_cast<char*>(buf), n);
    }
    return out;
}

void FeedChunks(const std::string& bytes, size_t chunk) {
    if (chunk == 0) {
        chunk = bytes.size() == 0 ? 1 : bytes.size();
    }
    for (size_t i = 0; i < bytes.size();) {
        size_t n = chunk;
        if (n > bytes.size() - i) {
            n = bytes.size() - i;
        }
        RigReplFeed(reinterpret_cast<const uint8_t*>(bytes.data() + i), n);
        i += n;
    }
}

bool HexByte(const std::string& tok, int* out) {
    if (tok.empty() || tok.size() > 2) {
        return false;
    }
    int value = 0;
    for (size_t i = 0; i < tok.size(); ++i) {
        char c = tok[i];
        value *= 16;
        if (c >= '0' && c <= '9') {
            value += c - '0';
        } else if (c >= 'a' && c <= 'f') {
            value += c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            value += c - 'A' + 10;
        } else {
            return false;
        }
    }
    *out = value;
    return true;
}

bool SequenceBytes(const std::string& seq, const std::string& code, std::string* out) {
    out->clear();
    size_t i = 0;
    while (i < seq.size()) {
        while (i < seq.size() && seq[i] == ' ') {
            i++;
        }
        if (i >= seq.size()) {
            break;
        }
        size_t j = seq.find(' ', i);
        if (j == std::string::npos) {
            j = seq.size();
        }
        std::string tok = seq.substr(i, j - i);
        i = j;
        if (!tok.empty() && tok[0] == 'w') {
            int ignored = 0;
            if (!ParseInt(tok.substr(1), &ignored)) {
                return false;
            }
            continue;
        }
        if (tok == "CODIGO") {
            out->append(code);
            continue;
        }
        int byte = 0;
        if (!HexByte(tok, &byte)) {
            return false;
        }
        out->push_back(static_cast<char>(byte));
    }
    return true;
}

bool EndsWith(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool StartsWith(const std::string& text, const std::string& prefix) {
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

std::string CallName(const std::string& sig) {
    size_t paren = sig.find('(');
    if (paren == std::string::npos) {
        return sig;
    }
    return sig.substr(0, paren);
}

bool IdentChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
}

bool DocHas(const std::string& doc, const std::string& name) {
    size_t pos = 0;
    while (pos < doc.size()) {
        pos = doc.find(name, pos);
        if (pos == std::string::npos) {
            return false;
        }
        size_t end = pos + name.size();
        bool left = pos == 0 || !IdentChar(doc[pos - 1]);
        bool right = end >= doc.size() || !IdentChar(doc[end]);
        if (left && right) {
            return true;
        }
        pos = end;
    }
    return false;
}

std::string Unescape(const std::string& raw) {
    std::string out;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == 'n') {
            out.push_back('\n');
            i++;
            continue;
        }
        out.push_back(raw[i]);
    }
    return out;
}

std::string QuotedAfter(const std::string& text, const std::string& marker) {
    size_t at = text.find(marker);
    if (at == std::string::npos) {
        return {};
    }
    at += marker.size();
    size_t end = text.find('"', at);
    if (end == std::string::npos) {
        return {};
    }
    return text.substr(at, end - at);
}

bool FGet(void* user, const char* key, std::string* value) {
    FakeState* fake = static_cast<FakeState*>(user);
    std::map<std::string, std::string>::iterator it = fake->kv.find(key);
    if (it == fake->kv.end()) {
        return false;
    }
    *value = it->second;
    return true;
}

bool FPut(void* user, const char* key, const std::string& value) {
    FakeState* fake = static_cast<FakeState*>(user);
    fake->kv[key] = value;
    return true;
}

bool FDel(void* user, const char* key) {
    FakeState* fake = static_cast<FakeState*>(user);
    fake->kv.erase(key);
    return true;
}

void FStats(void* user, size_t* used, size_t* free_entries) {
    FakeState* fake = static_cast<FakeState*>(user);
    *used = fake->kv.size();
    *free_entries = fake->free_entries;
}

void FKeys(void* user, void (*each)(const char* key, void* each_user), void* each_user) {
    FakeState* fake = static_cast<FakeState*>(user);
    for (std::map<std::string, std::string>::iterator it = fake->kv.begin(); it != fake->kv.end(); ++it) {
        each(it->first.c_str(), each_user);
    }
}

void WriteOut(const char* data, size_t len, void*) {
    py_out.append(data, len);
}

void Quiet(int64_t, void*) {}

void CheckUuids(const std::vector<Row>& rows) {
    const Row* service = FindOne(rows, "uuid.servicio");
    const Row* rx = FindOne(rows, "uuid.rx");
    const Row* tx = FindOne(rows, "uuid.tx");
    Check(service != nullptr && UuidText(kRigBlocksUuidService) == service->val, "uuid.servicio");
    Check(rx != nullptr && UuidText(kRigBlocksUuidRx) == rx->val, "uuid.rx");
    Check(tx != nullptr && UuidText(kRigBlocksUuidTx) == tx->val, "uuid.tx");
}

void CheckName(const std::vector<Row>& rows) {
    const Row* prefix = FindOne(rows, "nombre.prefijo");
    const std::string firmware = QuotedAfter(ReadRepoFile("main/boards/puppy/ble_remote_control.cc"),
                                             "BLE_DEVICE_NAME_PREFIX \"");
    const std::string advertised = "RIG-Puppy";
    Check(prefix != nullptr && StartsWith(advertised, prefix->val) && StartsWith(firmware, prefix->val),
          "nombre.prefijo");
}

int FirmwareNotifyMax() {
    const std::string src = ReadRepoFile("main/boards/puppy/rig_repl.cc");
    const std::string marker = "size_t notify_max = ";
    const size_t at = src.find(marker);
    if (at == std::string::npos) {
        return -1;
    }
    size_t i = at + marker.size();
    int value = 0;
    bool any = false;
    while (i < src.size() && src[i] >= '0' && src[i] <= '9') {
        any = true;
        value = value * 10 + (src[i] - '0');
        i++;
    }
    if (!any) {
        return -1;
    }
    return value;
}

void CheckRepl(const std::vector<Row>& rows) {
    const Row* chunk_row = FindOne(rows, "ble.trozo");
    const Row* pause_row = FindOne(rows, "ble.pausa_ms");
    const Row* run_row = FindOne(rows, "repl.ejecutar");
    const Row* stop_row = FindOne(rows, "repl.detener");
    const Row* reboot_row = FindOne(rows, "repl.reinicio_suave");
    const Row* prompt_row = FindOne(rows, "repl.prompt");
    int chunk = 0;
    int pause = 0;
    const int notify_max = FirmwareNotifyMax();
    bool chunk_ok = chunk_row != nullptr && ParseInt(chunk_row->val, &chunk) && chunk > 0;
    bool pause_ok = pause_row != nullptr && ParseInt(pause_row->val, &pause) && pause > 0;
    Check(chunk_ok, "ble.trozo");
    Check(pause_ok, "ble.pausa_ms");
    if (!chunk_ok) {
        return;
    }

    if (notify_max <= 0) {
        Check(false, "repl.notify");
    } else {
        RigReplReset();
        std::string probe(static_cast<size_t>(notify_max) + 20, 'a');
        probe.push_back('\n');
        RigReplFeed(reinterpret_cast<const uint8_t*>(probe.data()), probe.size());
        std::vector<uint8_t> note(static_cast<size_t>(notify_max) + 8);
        size_t note_n = RigReplDrain(note.data(), note.size());
        Check(note_n == static_cast<size_t>(notify_max), "repl.notify");
    }

    std::string code_bytes;
    bool seq_ok = run_row != nullptr && SequenceBytes(run_row->val, "print(1)\n", &code_bytes);
    RigReplReset();
    if (seq_ok) {
        FeedChunks(code_bytes, static_cast<size_t>(chunk));
    }
    std::string ran = DrainAll();
    const std::string prompt = prompt_row == nullptr ? std::string() : prompt_row->val;
    Check(seq_ok && code_bytes.find("print(1)\n\n") != std::string::npos && prompt_row != nullptr &&
              ran.find("1\r\n") != std::string::npos && EndsWith(ran, prompt),
          "repl.ejecutar");
    Check(prompt_row != nullptr && prompt == ">>> " && ran.find(prompt) != std::string::npos, "repl.prompt");

    DogMoveCancel();
    DogMoveCommand(0, 22.0f, 0.0f, 0);
    std::string stop_bytes;
    bool stop_ok = stop_row != nullptr && SequenceBytes(stop_row->val, "", &stop_bytes);
    RigReplReset();
    DogMoveCommand(0, 22.0f, 0.0f, 0);
    if (stop_ok) {
        FeedChunks(stop_bytes, static_cast<size_t>(chunk));
    }
    DogMoveSample sample = DogMoveTick(1);
    RigReplMotion motion = RigReplMotionNow();
    Check(stop_ok && sample.vx == 0.0f && sample.vyaw == 0.0f && motion.vx == 0.0f && motion.vyaw == 0.0f &&
              motion.effect == kRigEffectHalt,
          "repl.detener");

    std::string reboot_bytes;
    bool reboot_ok = reboot_row != nullptr && SequenceBytes(reboot_row->val, "", &reboot_bytes);
    RigReplReset();
    DogMoveCommand(0, 22.0f, 0.0f, 0);
    if (reboot_ok) {
        FeedChunks(reboot_bytes, static_cast<size_t>(chunk));
    }
    std::string reboot_out = DrainAll();
    DogMoveSample reboot_sample = DogMoveTick(1);
    RigReplMotion reboot_motion = RigReplMotionNow();
    Check(reboot_ok && reboot_out.find("soft reboot\r\n>>> ") != std::string::npos && reboot_sample.vx == 0.0f &&
              reboot_sample.vyaw == 0.0f && reboot_motion.vx == 0.0f && reboot_motion.vyaw == 0.0f &&
              reboot_motion.effect == kRigEffectHalt,
          "repl.reinicio_suave");
}

void CheckCalls(const std::vector<Row>& rows) {
    const std::string doc = ReadRepoFile("docs/RIG-BLOCKS-MAPEO.md");
    bool any = false;
    for (size_t n = 0; n < rows.size(); ++n) {
        if (rows[n].key != "llamada") {
            continue;
        }
        any = true;
        const std::string name = CallName(rows[n].val);
        const std::string key = "llamada " + rows[n].val;
        RigCallStatus status = rig_call_status(name.c_str());
        Check(status != RigCallStatus::Unknown && DocHas(doc, name), key);
    }
    if (!any) {
        Fail("llamada");
    }
}

void CheckFiles(const std::vector<Row>& rows) {
    FakeState fake;
    RigFsStore store;
    store.get = FGet;
    store.put = FPut;
    store.del = FDel;
    store.stats = FStats;
    store.keys = FKeys;
    store.user = &fake;
    RigFsSetStore(&store);
    RigPySetOutput(WriteOut, nullptr);
    RigPySetClock(nullptr, Quiet, nullptr);
    RigFsRegister();

    const char* keys[] = {"archivos.subir", "archivos.listar", "archivos.leer", "archivos.borrar"};
    const char* needles[] = {"UPLOAD_OK", "LS_END", "RF_END", "REMOVE_OK"};
    for (int i = 0; i < 4; ++i) {
        const Row* row = FindOne(rows, keys[i]);
        py_out.clear();
        bool submitted = false;
        if (row != nullptr) {
            std::string src = Unescape(row->val);
            submitted = RigPySubmit(src.data(), src.size());
        }
        Check(row != nullptr && submitted && py_out.find(needles[i]) != std::string::npos, keys[i]);
    }
}

}  // namespace

int main() {
    const std::string text = ReadRepoFile("tests/fixtures/rig_blocks_ide_expectations.txt");
    if (text.empty()) {
        Fail("fixture");
        std::cout << failures << " failed\n";
        return 1;
    }
    const std::vector<Row> rows = LoadFixture(text);
    CheckUuids(rows);
    CheckName(rows);
    CheckRepl(rows);
    CheckCalls(rows);
    CheckFiles(rows);
    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "all passed\n";
    return 0;
}
