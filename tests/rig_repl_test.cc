#include "rig_repl.h"
#include "rig_blocks_ble.h"
#include "rig_py.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include <windows.h>

namespace {

int failures = 0;

void Expect(bool condition, const char* name) {
    if (condition) {
        std::cout << "ok " << name << "\n";
        return;
    }
    std::cout << "FAIL " << name << "\n";
    failures++;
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

std::string UuidText(const uint8_t le[16]) {
    char out[37];
    std::snprintf(
        out, sizeof(out),
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        le[15], le[14], le[13], le[12], le[11], le[10], le[9], le[8], le[7], le[6],
        le[5], le[4], le[3], le[2], le[1], le[0]);
    return out;
}

void Feed(const std::string& bytes, int64_t now_ms) {
    RigReplFeed(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), now_ms);
}

std::string Run(const std::string& bytes, size_t chunk, int64_t now_ms) {
    RigReplReset();
    RigReplSetNotifyMax(20);
    for (size_t i = 0; i < bytes.size();) {
        size_t n = chunk;
        if (n > bytes.size() - i) {
            n = bytes.size() - i;
        }
        RigReplFeed(reinterpret_cast<const uint8_t*>(bytes.data() + i), n, now_ms);
        i += n;
    }
    return DrainAll();
}

std::string RunSplit(const std::string& bytes, size_t cut, int64_t now_ms) {
    RigReplReset();
    RigReplSetNotifyMax(20);
    if (cut > 0) {
        RigReplFeed(reinterpret_cast<const uint8_t*>(bytes.data()), cut, now_ms);
    }
    if (cut < bytes.size()) {
        RigReplFeed(reinterpret_cast<const uint8_t*>(bytes.data() + cut), bytes.size() - cut, now_ms);
    }
    return DrainAll();
}

bool ValidUtf8(const std::string& text) {
    size_t i = 0;
    while (i < text.size()) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        size_t span = 1;
        if ((c & 0x80) == 0) {
            span = 1;
        } else if ((c & 0xe0) == 0xc0 && (c & 0xfe) != 0xc0) {
            span = 2;
        } else if ((c & 0xf0) == 0xe0) {
            span = 3;
        } else if ((c & 0xf8) == 0xf0 && c <= 0xf4) {
            span = 4;
        } else {
            return false;
        }
        if (i + span > text.size()) {
            return false;
        }
        for (size_t j = 1; j < span; ++j) {
            if ((static_cast<unsigned char>(text[i + j]) & 0xc0) != 0x80) {
                return false;
            }
        }
        i += span;
    }
    return true;
}

std::string ExecuteBytes() {
    std::string bytes;
    bytes.push_back('\x03');
    bytes.push_back('\x03');
    bytes.push_back('\x05');
    bytes += "print(6*7)\n";
    bytes.push_back('\x04');
    return bytes;
}

const char* kExecuteOut =
    "KeyboardInterrupt\r\n>>> "
    "KeyboardInterrupt\r\n>>> "
    "paste mode; Ctrl-C to cancel, Ctrl-D to finish\r\n=== "
    "print(6*7)\r\n=== "
    "42\r\n>>> ";

std::string g_log;

void CaptureLog(const char* line, void* user) {
    (void)user;
    g_log.append(line);
    g_log.push_back('\n');
}

std::string ReadOpened(std::ifstream& in) {
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string ReadRepoFile(const char* path) {
    std::ifstream direct(path);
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
    std::ifstream from_exe(dir + "\\..\\..\\" + path);
    if (!from_exe) {
        return {};
    }
    return ReadOpened(from_exe);
}

void TestUuids() {
    Expect(UuidText(kRigBlocksUuidService) == "bb37a001-b922-4018-8e74-e14824b3a638",
           "service uuid text");
    Expect(UuidText(kRigBlocksUuidRx) == "bb37a002-b922-4018-8e74-e14824b3a638",
           "rx uuid text");
    Expect(UuidText(kRigBlocksUuidTx) == "bb37a003-b922-4018-8e74-e14824b3a638",
           "tx uuid text");
}

void TestConnectPasteAndInterrupt() {
    RigReplReset();
    RigReplSetNotifyMax(20);
    RigReplOnConnect();
    Expect(DrainAll().empty(), "connect does not queue the prompt");
    RigReplOnSubscribe();
    Expect(DrainAll() == ">>> ", "subscribe queues one prompt");
    RigReplReset();
    RigReplOnConnect();
    RigReplOnSubscribe();
    Expect(DrainAll() == ">>> ", "connect then subscribe yields one prompt");

    Feed(std::string("\x05", 1), 0);
    Expect(DrainAll() == "paste mode; Ctrl-C to cancel, Ctrl-D to finish\r\n=== ",
           "ctrl-e paste banner");

    Feed("print(1)\n", 0);
    Expect(DrainAll() == "print(1)\r\n=== ", "paste echoes line");
    Feed("print(2)\n", 0);
    Expect(DrainAll() == "print(2)\r\n=== ", "paste echoes second line");
    Feed(std::string("\x04", 1), 0);
    Expect(DrainAll() == "1\r\n2\r\n>>> ", "ctrl-d runs the script and prompts");

    Feed("print(3)\n", 10);
    Expect(DrainAll() == "print(3)\r\n3\r\n>>> ", "normal line runs python");

    Feed(std::string("\x03", 1), 30);
    Expect(DrainAll().find("KeyboardInterrupt\r\n>>> ") != std::string::npos, "ctrl-c text");
    Expect(RigReplMotionNow().vx == 0.0f && RigReplMotionNow().vyaw == 0.0f &&
               RigReplMotionNow().action_id == 0,
           "ctrl-c leaves motion stopped");
    RigReplTick(5020);
    Expect(RigReplMotionNow().vx == 0.0f, "ctrl-c stays stopped");
}

void TestSilentAndErrors() {
    RigReplReset();
    RigReplSetNotifyMax(20);
    Feed("import time\n", 0);
    Expect(DrainAll() == "import time\r\n>>> ", "import time is silent");
    Feed("from rig import Robot\n", 0);
    std::string rig = DrainAll();
    Expect(rig.find("ImportError: no module named 'rig'") != std::string::npos, "import rig is an error");
    Expect(rig.find(">>> ") != std::string::npos, "import rig returns to the prompt");
    Feed("robot = Robot()\n", 0);
    Expect(DrainAll().find("NameError: name 'Robot' isn't defined") != std::string::npos,
           "Robot is not defined in this cut");
    Feed("\n", 0);
    Expect(DrainAll().empty(), "empty line does nothing");
    Feed("  \n", 0);
    Expect(DrainAll().empty(), "blank line does nothing");
    Feed("nope\n", 0);
    Expect(DrainAll().find("NameError: name 'nope' isn't defined") != std::string::npos, "unknown name");
}

void TestDisconnectAndSoftReboot() {
    RigReplReset();
    RigReplOnDisconnect();
    Expect(RigReplMotionNow().effect == kRigEffectNone && RigReplMotionNow().seq == 0,
           "disconnect without a repl move does not publish a halt");

    RigReplReset();
    Feed(std::string("\x04", 1), 0);
    Expect(DrainAll() == "soft reboot\r\n>>> ", "ctrl-d in normal is soft reboot text");
    Expect(RigReplMotionNow().effect == kRigEffectNone, "soft reboot does not move");
}

void TestPasteOrderAndMemory() {
    RigReplReset();
    Feed(std::string("\x05", 1), 0);
    Feed("print(1)\nprint(2)\n", 0);
    Feed(std::string("\x04", 1), 0);
    std::string ran = DrainAll();
    Expect(ran.find("1\r\n") != std::string::npos && ran.find("2\r\n") != std::string::npos,
           "paste runs both lines in order");

    RigReplReset();
    Feed(std::string("\x05", 1), 0);
    std::string big(2048, 'a');
    Feed(big, 0);
    Expect(DrainAll().find("MemoryError") == std::string::npos, "2048 paste bytes fit");
    Feed("b", 0);
    Expect(DrainAll() == "MemoryError\r\n>>> ", "2049 paste bytes raise MemoryError");

    RigReplReset();
    Feed(std::string("\x05", 1), 0);
    Feed("print(987654)\n", 0);
    Feed(std::string("\x03", 1), 0);
    std::string cut = DrainAll();
    Expect(cut.find("987654\r\n") == std::string::npos, "ctrl-c in paste does not run the buffer");
    Expect(cut.find("KeyboardInterrupt\r\n>>> ") != std::string::npos, "ctrl-c in paste returns to the prompt");
    Feed("print(3)\n", 0);
    Expect(DrainAll().find("3\r\n") != std::string::npos, "repl accepts commands after memory error");
}

void TestExecuteSequenceChunks() {
    std::string bytes = ExecuteBytes();
    std::string whole = Run(bytes, bytes.size(), 0);
    Expect(whole == kExecuteOut, "execute sequence output");

    for (size_t cut = 1; cut < bytes.size(); ++cut) {
        std::string out = RunSplit(bytes, cut, 0);
        if (out != kExecuteOut) {
            Expect(false, "execute sequence split");
            std::cout << "cut " << cut << "\n";
            return;
        }
    }
    Expect(true, "execute sequence every split");

    std::string one = Run(bytes, 1, 0);
    Expect(one == kExecuteOut, "execute sequence one-byte chunks");
    std::string twenty = Run(bytes, 20, 0);
    Expect(twenty == kExecuteOut, "execute sequence 20-byte chunks");
}

void TestUtf8Chunks() {
    RigReplReset();
    RigReplSetNotifyMax(20);
    std::string line = "eco ";
    line += "\xC3\xB1";
    line += " ";
    line += "\xF0\x9F\x98\x80";
    line += " 0123456789abcdefXYZ";
    std::string echo = line + "\r\n";
    Feed(line + "\n", 0);

    std::string joined;
    bool sizes_ok = true;
    bool utf8_ok = true;
    uint8_t buf[64];
    size_t n = 0;
    while ((n = RigReplDrain(buf, 20)) > 0) {
        if (n > 20) {
            sizes_ok = false;
        }
        std::string note(reinterpret_cast<char*>(buf), n);
        if (!ValidUtf8(note)) {
            utf8_ok = false;
        }
        joined += note;
    }
    Expect(sizes_ok, "mtu 23 notes are at most 20 bytes");
    Expect(utf8_ok, "mtu 23 notes are valid utf-8");
    Expect(joined.compare(0, echo.size(), echo) == 0, "notes rejoin the echo");
    Expect(joined.find("\xC3\xB1") != std::string::npos &&
               joined.find("\xF0\x9F\x98\x80") != std::string::npos,
           "echo keeps n and emoji");
}

void TestLogHidesCode() {
    g_log.clear();
    RigReplReset();
    RigReplSetLog(CaptureLog, nullptr);
    Feed(std::string("\x05", 1), 0);
    Feed("robot.forward(80)\nfrom rig import Robot\n", 0);
    Feed(std::string("\x04", 1), 0);
    RigReplSetLog(nullptr, nullptr);
    Expect(g_log.find("state=") != std::string::npos && g_log.find("bytes=") != std::string::npos,
           "log has state and counts");
    Expect(g_log.find("NORMAL") != std::string::npos && g_log.find("PEGADO") != std::string::npos,
           "log names states");
    Expect(g_log.find("robot") == std::string::npos && g_log.find("forward") == std::string::npos &&
               g_log.find("rig") == std::string::npos,
           "log does not contain the code");
}

int64_t g_clock = 0;
int g_second = 0;

void DelaySecond(int64_t ms, void*) {
    g_clock += ms;
    if (ms > 0 && g_second == 0) {
        g_second = 1;
        std::string bytes;
        bytes.push_back('\x05');
        bytes += "print(1)\n";
        bytes.push_back('\x04');
        RigReplFeed(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), g_clock);
    }
}

void TestPendingCap() {
    RigReplReset();
    std::string src = "i = 0\nwhile i < 800:\n    print(\"0123456789\")\n    i = i + 1\n";
    Feed(std::string("\x05", 1), 0);
    Feed(src, 0);
    Feed(std::string("\x04", 1), 0);
    std::string out = DrainAll();
    Expect(out.size() > 0 && out.size() <= static_cast<size_t>(kRigReplPendingCap),
           "print flood stays inside the pending cap");
}

int g_disc = 0;

void DelayDisconnect(int64_t ms, void*) {
    if (ms > 0 && g_disc == 0) {
        g_disc = 1;
        RigReplOnDisconnect();
    }
}

void TestDisconnectInterrupts() {
    g_disc = 0;
    RigReplReset();
    RigPySetClock(nullptr, DelayDisconnect, nullptr);
    Feed(std::string("\x05", 1), 0);
    Feed("import time\ntime.sleep(10)\nprint(\"no\")\n", 0);
    Feed(std::string("\x04", 1), 0);
    std::string out = DrainAll();
    Expect(out.find("KeyboardInterrupt") != std::string::npos, "disconnect interrupts the script");
    Expect(out.find("no\r\n") == std::string::npos, "disconnect stops further prints");
    RigPySetClock(nullptr, nullptr, nullptr);
}

void TestStandCitesClearStateMode() {
    const std::string doc = ReadRepoFile("docs/RIG-BLOCKS-MAPEO.md");
    const std::string action = ReadRepoFile("main/boards/puppy/robot_action.cc");
    const std::string marker = "Clear_State(2) en main/boards/puppy/robot_action.cc:";
    const auto at = doc.find(marker);
    Expect(at != std::string::npos, "the block map cites Clear_State(2)");
    if (at == std::string::npos || action.empty()) {
        return;
    }
    int line_no = 0;
    for (size_t i = at + marker.size(); i < doc.size() && doc[i] >= '0' && doc[i] <= '9'; ++i) {
        line_no = line_no * 10 + (doc[i] - '0');
    }
    int current = 1;
    size_t begin = 0;
    while (current < line_no && begin < action.size()) {
        if (action[begin] == '\n') {
            current++;
        }
        begin++;
    }
    const size_t end = action.find('\n', begin);
    const std::string line = end == std::string::npos ? action.substr(begin) : action.substr(begin, end - begin);
    Expect(line.find("mode == 2") != std::string::npos, "Clear_State(2) cites the mode == 2 branch");
}

void TestSecondCtrlD() {
    g_clock = 0;
    g_second = 0;
    RigReplReset();
    RigPySetClock(nullptr, DelaySecond, nullptr);
    Feed(std::string("\x05", 1), 0);
    Feed("import time\ntime.sleep(10)\n", 0);
    Feed(std::string("\x04", 1), 0);
    std::string out = DrainAll();
    Expect(out.find("OSError: script en ejecuci\xc3\xb3n\r\n") != std::string::npos,
           "second ctrl-d while a script runs");
    RigPySetClock(nullptr, nullptr, nullptr);
}

}  // namespace

int main() {
    TestUuids();
    TestConnectPasteAndInterrupt();
    TestSilentAndErrors();
    TestDisconnectAndSoftReboot();
    TestPasteOrderAndMemory();
    TestExecuteSequenceChunks();
    TestUtf8Chunks();
    TestLogHidesCode();
    TestPendingCap();
    TestDisconnectInterrupts();
    TestSecondCtrlD();
    TestStandCitesClearStateMode();
    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "all passed\n";
    return 0;
}
