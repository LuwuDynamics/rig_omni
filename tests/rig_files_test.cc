#include "rig_files.h"
#include "rig_py.h"
#include "rig_repl.h"

#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace {

int failures = 0;
std::string out;
std::string logs;

struct FakeState {
    std::map<std::string, std::string> kv;
    size_t free_entries;
    bool fail_user;
    FakeState() : free_entries(10000), fail_user(false) {}
};

void WriteOut(const char* data, size_t len, void*) {
    out.append(data, len);
}

void WriteLog(const char* line, void*) {
    logs.append(line);
    logs.push_back('\n');
}

void Expect(bool condition, const char* name) {
    if (condition) {
        std::cout << "ok " << name << "\n";
        return;
    }
    std::cout << "FAIL " << name << "\n";
    failures++;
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
    if (fake->fail_user && key[0] != '@') {
        fake->fail_user = false;
        return false;
    }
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

std::string Snapshot(const FakeState& fake) {
    std::string dump;
    for (std::map<std::string, std::string>::const_iterator it = fake.kv.begin(); it != fake.kv.end(); ++it) {
        dump += it->first;
        dump.push_back('=');
        dump += it->second;
        dump.push_back('\n');
    }
    return dump;
}

void Quiet(int64_t, void*) {}

int delay_hits = 0;
int delay_cut = 0;

void DelayAfter(int64_t, void*) {
    delay_hits++;
    if (delay_cut > 0 && delay_hits >= delay_cut) {
        RigPyInterrupt();
    }
}

bool Run(const std::string& src) {
    out.clear();
    RigPySetClock(nullptr, Quiet, nullptr);
    bool ok = RigPySubmit(src.data(), src.size());
    if (!ok) {
        Expect(false, "submit");
    }
    return ok;
}

bool Has(const std::string& needle) {
    return out.find(needle) != std::string::npos;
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

std::string B64Encode(const std::string& raw) {
    static const char kTab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    size_t i = 0;
    const unsigned char* data = reinterpret_cast<const unsigned char*>(raw.data());
    while (i + 3 <= raw.size()) {
        unsigned v = (static_cast<unsigned>(data[i]) << 16) | (static_cast<unsigned>(data[i + 1]) << 8) |
                     static_cast<unsigned>(data[i + 2]);
        o.push_back(kTab[(v >> 18) & 63]);
        o.push_back(kTab[(v >> 12) & 63]);
        o.push_back(kTab[(v >> 6) & 63]);
        o.push_back(kTab[v & 63]);
        i += 3;
    }
    if (i < raw.size()) {
        unsigned v = static_cast<unsigned>(data[i]) << 16;
        if (i + 1 < raw.size()) {
            v |= static_cast<unsigned>(data[i + 1]) << 8;
        }
        o.push_back(kTab[(v >> 18) & 63]);
        o.push_back(kTab[(v >> 12) & 63]);
        if (i + 1 < raw.size()) {
            o.push_back(kTab[(v >> 6) & 63]);
            o.push_back('=');
        } else {
            o.push_back('=');
            o.push_back('=');
        }
    }
    return o;
}

bool B64Decode(const std::string& in, std::string* decoded) {
    if (in.size() % 4 != 0) {
        return false;
    }
    decoded->clear();
    for (size_t i = 0; i < in.size(); i += 4) {
        int v[4];
        int pad = 0;
        for (int k = 0; k < 4; ++k) {
            char c = in[i + static_cast<size_t>(k)];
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
        decoded->push_back(static_cast<char>((v[0] << 2) | (v[1] >> 4)));
        if (pad < 2) {
            decoded->push_back(static_cast<char>(((v[1] & 15) << 4) | (v[2] >> 2)));
        }
        if (pad < 1) {
            decoded->push_back(static_cast<char>(((v[2] & 3) << 6) | v[3]));
        }
    }
    return true;
}

std::string UploadScript(const std::string& path, const std::string& body) {
    std::string src = "import ubinascii\n_f = open('";
    src += path;
    src += "', 'wb')\n";
    size_t i = 0;
    while (i < body.size()) {
        size_t n = body.size() - i;
        if (n > 162) {
            n = 162;
        }
        src += "_f.write(ubinascii.a2b_base64('";
        src += B64Encode(body.substr(i, n));
        src += "'))\n";
        i += n;
    }
    src += "_f.close()\nprint('UPLOAD_OK ";
    src += path;
    src += "', ";
    src += std::to_string(body.size());
    src += ")\n";
    return src;
}

std::string ReadScript(const std::string& path) {
    std::string src = "import ubinascii\nprint('RF_BEGIN')\n_f = open('";
    src += path;
    src += "', 'rb')\nwhile True:\n    _b = _f.read(162)\n    if not _b:\n        break\n";
    src += "    print(ubinascii.b2a_base64(_b).decode().strip())\n_f.close()\nprint('RF_END')\n";
    return src;
}

bool DecodeRead(const std::string& text, std::string* body) {
    const std::string begin = "RF_BEGIN\r\n";
    const std::string end = "RF_END\r\n";
    size_t a = text.find(begin);
    size_t b = text.find(end);
    if (a == std::string::npos || b == std::string::npos || b < a) {
        return false;
    }
    std::string mid = text.substr(a + begin.size(), b - (a + begin.size()));
    body->clear();
    size_t i = 0;
    while (i < mid.size()) {
        size_t j = mid.find("\r\n", i);
        if (j == std::string::npos) {
            return false;
        }
        if (j == i) {
            i += 2;
            continue;
        }
        std::string line = mid.substr(i, j - i);
        std::string chunk;
        if (!B64Decode(line, &chunk)) {
            return false;
        }
        *body += chunk;
        i = j + 2;
    }
    return true;
}

void Seed(FakeState* fake, const std::string& name, const std::string& body) {
    fake->kv[name] = body;
    std::string order;
    if (fake->kv.count("@order") != 0) {
        order = fake->kv["@order"];
        if (order.find(name) == std::string::npos) {
            if (!order.empty()) {
                order.push_back('\n');
            }
            order += name;
        }
    } else {
        order = name;
    }
    fake->kv["@order"] = order;
}

bool StartupClean(const char* path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (text.find("rig_files") != std::string::npos) {
        return false;
    }
    if (text.find("RigFs") != std::string::npos) {
        return false;
    }
    return true;
}

int g_observed = 0;

void Observe(void*) {
    g_observed++;
}

}  // namespace

int main() {
    Expect(B64Encode("print(1)") == "cHJpbnQoMSk=", "base64 of print(1)");

    FakeState fake;
    RigFsStore store;
    store.get = FGet;
    store.put = FPut;
    store.del = FDel;
    store.stats = FStats;
    store.keys = FKeys;
    store.user = &fake;
    RigFsSetStore(&store);
    RigFsSetLog(WriteLog, nullptr);
    RigFsSetExecObserver(Observe, nullptr);
    RigPyInit();
    RigPySetOutput(WriteOut, nullptr);
    RigPySetLog(WriteLog, nullptr);
    RigFsRegister();

    const std::string body = "print(1)";
    Expect(body.size() == 8, "print(1) is 8 bytes");
    Run(UploadScript("/main.py", body));
    Expect(out == "UPLOAD_OK /main.py 8\r\n", "upload main.py");

    Run("import os\nprint('LS_BEGIN')\nfor _n in os.listdir():\n    print(_n)\nprint('LS_END')\n");
    Expect(out == "LS_BEGIN\r\nmain.py\r\nLS_END\r\n", "list main.py");

    Run(ReadScript("main.py"));
    Expect(out == "RF_BEGIN\r\ncHJpbnQoMSk=\r\nRF_END\r\n", "read main.py");
    std::string read_back;
    Expect(DecodeRead(out, &read_back) && read_back == body, "read bytes match upload");

    Run("exec(open('main.py').read())\n");
    Expect(out == "1\r\n", "exec stored main.py");
    Run("exec(open('/main.py').read())\n");
    Expect(out == "1\r\n", "exec stored /main.py");

    Run("import os\ntry:\n    os.remove('/main.py')\n    print('REMOVE_OK /main.py')\nexcept OSError:\n    print('REMOVE_FAIL /main.py')\n");
    Expect(out == "REMOVE_OK /main.py\r\n", "remove main.py");
    Run("import os\ntry:\n    os.remove('/main.py')\n    print('REMOVE_OK /main.py')\nexcept OSError:\n    print('REMOVE_FAIL /main.py')\n");
    Expect(out == "REMOVE_FAIL /main.py\r\n", "remove missing main.py");

    Run(UploadScript("/main.py", "aaa"));
    Run(UploadScript("main.py", "bbb"));
    Run("import os\nprint('LS_BEGIN')\nfor _n in os.listdir():\n    print(_n)\nprint('LS_END')\n");
    Expect(out == "LS_BEGIN\r\nmain.py\r\nLS_END\r\n", "slash is the same file");
    Run(ReadScript("main.py"));
    std::string same;
    Expect(DecodeRead(out, &same) && same == "bbb", "second upload replaced the file");
    fake.kv.clear();

    std::string before = Snapshot(fake);
    Run("try:\n    open('abcdefghijklmnop', 'wb')\n    print('OPENED')\nexcept ValueError:\n    print('VALUE')\nexcept OSError:\n    print('OS')\n");
    Expect(Has("VALUE\r\n") || Has("OS\r\n"), "16 char name errors");
    Expect(!Has("OPENED"), "16 char name does not open");
    Expect(Snapshot(fake) == before, "16 char name stores nothing");

    Run("try:\n    open('a/b', 'wb')\n    print('OPENED')\nexcept ValueError:\n    print('VALUE')\nexcept OSError:\n    print('OS')\n");
    Expect((Has("VALUE\r\n") || Has("OS\r\n")) && !Has("OPENED"), "slash in the name errors");
    Expect(Snapshot(fake) == before, "slash in the name stores nothing");

    Run("try:\n    open('a b', 'wb')\n    print('OPENED')\nexcept ValueError:\n    print('VALUE')\nexcept OSError:\n    print('OS')\n");
    Expect((Has("VALUE\r\n") || Has("OS\r\n")) && !Has("OPENED"), "space in the name errors");
    Expect(Snapshot(fake) == before, "space in the name stores nothing");

    Run(UploadScript("a.py", "a"));
    Run(UploadScript("b.py", "b"));
    Run(UploadScript("c.py", "c"));
    Run("import os\nprint('LS_BEGIN')\nfor _n in os.listdir():\n    print(_n)\nprint('LS_END')\n");
    Expect(out == "LS_BEGIN\r\na.py\r\nb.py\r\nc.py\r\nLS_END\r\n", "list in creation order");
    before = Snapshot(fake);
    Run(UploadScript("d.py", "d"));
    Expect(Has("OSError"), "fourth file errors");
    Expect(!Has("UPLOAD_OK /d.py") && !Has("UPLOAD_OK d.py"), "fourth file does not upload");
    Expect(Snapshot(fake) == before, "fourth file stores nothing");
    fake.kv.clear();

    std::string big(1201, 'x');
    before = Snapshot(fake);
    Run(UploadScript("big.py", big));
    Expect(Has("OSError"), "1201 bytes errors");
    Expect(!Has("UPLOAD_OK"), "1201 bytes does not upload");
    Expect(Snapshot(fake) == before, "1201 bytes stores nothing");

    fake.free_entries = 100;
    before = Snapshot(fake);
    Run(UploadScript("room.py", "hello"));
    Expect(Has("OSError: sin espacio"), "low free entries");
    Expect(Snapshot(fake) == before, "low free entries store nothing");
    fake.free_entries = 10000;
    fake.kv.clear();

    Seed(&fake, "grow.py", "small");
    fake.free_entries = 100;
    Run(UploadScript("grow.py", std::string(1200, 'g')));
    Expect(Has("OSError: sin espacio"), "growing replace needs entries");
    Expect(fake.kv["grow.py"] == "small", "growing replace keeps the old file");
    fake.kv["grow.py"] = std::string(1200, 'g');
    fake.free_entries = 100;
    Run(UploadScript("grow.py", "z"));
    Expect(Has("UPLOAD_OK grow.py 1"), "shrinking replace frees entries");
    Expect(fake.kv["grow.py"] == "z", "shrink stored the short file");
    fake.free_entries = 10000;
    fake.kv.clear();

    Run("import ubinascii\n_f = open('new.py', 'wb')\n_f.write(ubinascii.a2b_base64('YQ=='))\n");
    Expect(fake.kv.count("new.py") == 0, "end before close stores nothing");
    Expect(fake.kv.count("@tmp") == 0, "end before close leaves no temp");

    delay_hits = 0;
    delay_cut = 4;
    RigPySetClock(nullptr, DelayAfter, nullptr);
    out.clear();
    {
        std::string src = "import ubinascii\n_f = open('cut.py', 'wb')\n_f.write(ubinascii.a2b_base64('YQ=='))\nwhile True:\n    pass\n";
        Expect(RigPySubmit(src.data(), src.size()), "ctrl-c submit");
    }
    Expect(Has("KeyboardInterrupt"), "ctrl-c before close");
    Expect(fake.kv.count("cut.py") == 0 && fake.kv.count("@tmp") == 0, "ctrl-c stores nothing");

    Seed(&fake, "main.py", "OLDDATA!!");
    before = Snapshot(fake);
    delay_hits = 0;
    delay_cut = 4;
    RigPySetClock(nullptr, DelayAfter, nullptr);
    out.clear();
    {
        std::string src = "import ubinascii\n_f = open('main.py', 'wb')\n_f.write(ubinascii.a2b_base64('TkVX'))\nwhile True:\n    pass\n";
        Expect(RigPySubmit(src.data(), src.size()), "ctrl-c replace submit");
    }
    Expect(Has("KeyboardInterrupt"), "ctrl-c during replace");
    Expect(fake.kv["main.py"] == "OLDDATA!!", "ctrl-c keeps the old file");
    Expect(fake.kv.count("@tmp") == 0, "ctrl-c replace leaves no temp");

    fake.fail_user = true;
    before = fake.kv["main.py"];
    Run(UploadScript("main.py", "NEWDATA!!"));
    Expect(Has("OSError"), "replace fails halfway");
    Expect(fake.kv["main.py"] == before, "failed replace keeps the old bytes");
    Expect(fake.kv.count("@tmp") == 0, "failed replace leaves no temp");
    Expect(fake.kv["main.py"].find("NEWDATA!!") == std::string::npos, "failed replace has no new bytes");
    fake.kv.clear();

    Seed(&fake, "main.py", "print(1)");
    Run("exec(open('missing.py').read())\n");
    Expect(Has("OSError"), "exec missing file");
    Run("exec('print(1)')\n");
    Expect(Has("NotImplementedError"), "exec string");
    Expect(!Has("1\r\n"), "exec string does not run");
    Run("exec(open('main.py', 'rb').read())\n");
    Expect(Has("NotImplementedError"), "exec open with mode");
    Expect(!Has("1\r\n"), "exec open with mode does not run");

    Seed(&fake, "loop.py", "while True:\n    pass\n");
    int seen = g_observed;
    delay_hits = 0;
    delay_cut = 2;
    RigPySetClock(nullptr, DelayAfter, nullptr);
    out.clear();
    {
        std::string src = "exec(open('loop.py').read())\n";
        Expect(RigPySubmit(src.data(), src.size()), "exec ctrl-c submit");
    }
    Expect(Has("KeyboardInterrupt"), "exec ctrl-c");
    Expect(g_observed == seen + 1, "exec reached the runtime");

    std::string wide;
    wide.append("\xC3\xB1");
    wide.append("\xF0\x9F\x90\xB6");
    while (wide.size() < 1200) {
        wide.push_back('a');
    }
    Expect(wide.size() == 1200, "wide body is 1200");
    fake.kv.clear();
    Run(UploadScript("/wide.py", wide));
    Expect(Has("UPLOAD_OK /wide.py 1200"), "upload 1200");
    Run(ReadScript("wide.py"));
    std::string wide_back;
    Expect(DecodeRead(out, &wide_back) && wide_back == wide, "1200 bytes roundtrip");
    fake.kv.clear();

    logs.clear();
    fake.free_entries = 100;
    Run(UploadScript("SecretFile", "SecretBodyToken"));
    Expect(Has("OSError: sin espacio"), "secret upload refused");
    Expect(logs.find("SecretFile") == std::string::npos, "log hides the name");
    Expect(logs.find("SecretBodyToken") == std::string::npos, "log hides the body");
    Expect(logs.find("error=") != std::string::npos, "log keeps the error");
    Expect(fake.kv.count("SecretFile") == 0, "secret upload stores nothing");
    fake.free_entries = 10000;
    fake.kv.clear();

    Seed(&fake, "main.py", "print(999)\n");
    int execs = RigFsExecCount();
    int observed = g_observed;
    out.clear();
    RigFsBoot();
    Expect(RigFsExecCount() == execs, "boot runs nothing");
    Expect(g_observed == observed, "boot skips the observer");
    Expect(out.find("999") == std::string::npos, "boot prints nothing");
    Expect(fake.kv["main.py"].find("print(999)") != std::string::npos, "boot keeps the stored script");
    RigPySetOutput(WriteOut, nullptr);
    RigReplOnDisconnect();
    RigReplReset();
    uint8_t drained[256];
    std::string repl;
    size_t n = 0;
    while ((n = RigReplDrain(drained, sizeof(drained))) > 0) {
        repl.append(reinterpret_cast<char*>(drained), n);
    }
    Expect(RigFsExecCount() == execs, "service restart runs nothing");
    Expect(g_observed == observed, "service restart skips the observer");
    Expect(repl.find("999") == std::string::npos, "service restart prints nothing");

    const char* startup[] = {"main/main.cc", "main/boards/puppy/puppy_board.cc", "main/boards/puppy/ble_remote_control.cc",
                             "main/boards/puppy/rig_blocks_ble.cc"};
    bool clean = true;
    for (size_t i = 0; i < 4; ++i) {
        if (!StartupClean(startup[i])) {
            clean = false;
            std::cout << "FAIL startup references files " << startup[i] << "\n";
        }
    }
    Expect(clean, "startup does not reference rig_files");

    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "all passed\n";
    return 0;
}
