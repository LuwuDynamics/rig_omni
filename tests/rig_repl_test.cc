#include "rig_repl.h"
#include "rig_blocks_ble.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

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
    bytes += "from rig import Robot\nrobot = Robot()\nrobot.forward(80)\n";
    bytes.push_back('\x04');
    return bytes;
}

const char* kExecuteOut =
    "KeyboardInterrupt\r\n>>> "
    "KeyboardInterrupt\r\n>>> "
    "paste mode; Ctrl-C to cancel, Ctrl-D to finish\r\n=== "
    "from rig import Robot\r\n=== "
    "robot = Robot()\r\n=== "
    "robot.forward(80)\r\n=== "
    ">>> ";

std::string g_log;

void CaptureLog(const char* line, void* user) {
    (void)user;
    g_log.append(line);
    g_log.push_back('\n');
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
    Expect(DrainAll() == ">>> ", "connect sends prompt");
    RigReplOnSubscribe();
    Expect(DrainAll() == ">>> ", "subscribe sends prompt");

    Feed(std::string("\x05", 1), 0);
    Expect(DrainAll() == "paste mode; Ctrl-C to cancel, Ctrl-D to finish\r\n=== ",
           "ctrl-e paste banner");

    Feed("from rig import Robot\n", 0);
    Expect(DrainAll() == "from rig import Robot\r\n=== ", "paste echoes line");
    Feed("robot.wave()\n", 0);
    Expect(DrainAll() == "robot.wave()\r\n=== ", "paste echoes wave");
    Feed(std::string("\x04", 1), 0);
    Expect(DrainAll() == ">>> ", "ctrl-d ends with prompt");
    RigReplMotion wave = RigReplMotionNow();
    Expect(wave.effect == kRigEffectWave && wave.action_id == 1 && wave.vx == 0.0f &&
               wave.vyaw == 0.0f && wave.control_mode == 0,
           "wave sets action and stops translation");

    Feed("robot.stand()\n", 10);
    Expect(DrainAll() == "robot.stand()\r\n>>> ", "stand echoes in normal");
    Expect(RigReplMotionNow().effect == kRigEffectStand, "stand effect");

    Feed("robot.forward(80)\n", 20);
    Expect(RigReplMotionNow().vx == 176.0f, "forward 80 is vx 176");
    Feed(std::string("\x03", 1), 30);
    Expect(DrainAll().find("KeyboardInterrupt\r\n>>> ") != std::string::npos, "ctrl-c text");
    Expect(RigReplMotionNow().vx == 0.0f && RigReplMotionNow().vyaw == 0.0f &&
               RigReplMotionNow().action_id == 0,
           "ctrl-c stops motion");
    RigReplTick(5020);
    Expect(RigReplMotionNow().vx == 0.0f, "ctrl-c stays stopped at the old deadline");
}

void TestSilentAndErrors() {
    RigReplReset();
    RigReplSetNotifyMax(20);
    Feed("from rig import Robot\n", 0);
    Expect(DrainAll() == "from rig import Robot\r\n>>> ", "import rig is silent");
    Feed("import time\n", 0);
    Expect(DrainAll() == "import time\r\n>>> ", "import time is silent");
    Feed("robot = Robot()\n", 0);
    Expect(DrainAll() == "robot = Robot()\r\n>>> ", "robot ctor is silent");
    Feed("\n", 0);
    Expect(DrainAll().empty(), "empty line does nothing");
    Feed("  \n", 0);
    Expect(DrainAll().empty(), "blank line does nothing");
    Feed("nope\n", 0);
    Expect(DrainAll() == "nope\r\nNotImplementedError: spike\r\n>>> ", "unknown line");

    Feed("robot.forward(5000)\n", 0);
    Expect(DrainAll() == "robot.forward(5000)\r\nNotImplementedError: spike\r\n>>> ",
           "forward 5000 rejected");
    Expect(RigReplMotionNow().vx == 0.0f && RigReplMotionNow().forward_applies == 0,
           "forward 5000 does not move");
    Feed("robot.forward(-1)\n", 0);
    Expect(DrainAll().find("NotImplementedError: spike\r\n") != std::string::npos,
           "forward -1 rejected");
    Expect(RigReplMotionNow().forward_applies == 0, "forward -1 does not move");
    Feed("robot.forward(x)\n", 0);
    Expect(DrainAll().find("NotImplementedError: spike\r\n") != std::string::npos,
           "forward x rejected");
    Expect(RigReplMotionNow().forward_applies == 0, "forward x does not move");

    Feed("robot.forward(100)\n", 0);
    Expect(RigReplMotionNow().vx == 220.0f && RigReplMotionNow().forward_applies == 1,
           "forward 100 is vx 220");
    Feed("robot.forward(101)\n", 0);
    Expect(DrainAll().find("NotImplementedError: spike\r\n") != std::string::npos,
           "forward 101 rejected");
    Expect(RigReplMotionNow().forward_applies == 1 && RigReplMotionNow().vx == 220.0f,
           "forward 101 does not replace vx 220");
}

void TestForwardDeadlineAndDisconnect() {
    RigReplReset();
    Feed("robot.forward(80)\n", 1000);
    Expect(RigReplMotionNow().vx == 176.0f, "forward armed");
    Expect(RigReplMotionNow().control_mode == 0 && RigReplMotionNow().motor_speed == 0 &&
               RigReplMotionNow().action_id == 0,
           "forward clears action and mode");
    RigReplTick(5999);
    Expect(RigReplMotionNow().vx == 176.0f, "still moving at 4999 ms");
    RigReplTick(6000);
    Expect(RigReplMotionNow().vx == 0.0f && RigReplMotionNow().vyaw == 0.0f,
           "forward stops at 5000 ms");

    RigReplReset();
    Feed("robot.forward(80)\n", 0);
    RigReplOnDisconnect();
    Expect(RigReplMotionNow().vx == 0.0f && RigReplMotionNow().effect == kRigEffectHalt,
           "disconnect stops motion");
    RigReplTick(5000);
    Expect(RigReplMotionNow().vx == 0.0f, "disconnect stays stopped at the deadline");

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
    Feed("robot.forward(80)\nrobot.stop()\n", 0);
    Feed(std::string("\x04", 1), 0);
    Expect(RigReplMotionNow().forward_applies == 1, "forward ran once before stop");
    Expect(RigReplMotionNow().effect == kRigEffectStop && RigReplMotionNow().vx == 0.0f,
           "stop runs after forward");

    RigReplReset();
    Feed(std::string("\x05", 1), 0);
    std::string big(2048, 'a');
    Feed(big, 0);
    Expect(DrainAll().find("MemoryError") == std::string::npos, "2048 paste bytes fit");
    Feed("b", 0);
    Expect(DrainAll() == "MemoryError\r\n>>> ", "2049 paste bytes raise MemoryError");

    RigReplReset();
    Feed(std::string("\x05", 1), 0);
    Feed("robot.forward(80)\n", 0);
    Feed(std::string("\x03", 1), 0);
    Expect(RigReplMotionNow().forward_applies == 0 && RigReplMotionNow().vx == 0.0f,
           "ctrl-c in paste does not run the buffered forward");
    Expect(DrainAll().find("KeyboardInterrupt\r\n>>> ") != std::string::npos,
           "ctrl-c in paste returns to the prompt");
    Feed("robot.forward(1)\n", 0);
    Expect(RigReplMotionNow().forward_applies == 1, "repl accepts commands after memory error");
}

void TestExecuteSequenceChunks() {
    std::string bytes = ExecuteBytes();
    std::string whole = Run(bytes, bytes.size(), 0);
    Expect(whole == kExecuteOut, "execute sequence output");
    Expect(RigReplMotionNow().forward_applies == 1 && RigReplMotionNow().vx == 176.0f,
           "execute sequence forwards once at vx 176");

    for (size_t cut = 1; cut < bytes.size(); ++cut) {
        std::string out = RunSplit(bytes, cut, 0);
        if (out != kExecuteOut || RigReplMotionNow().forward_applies != 1 ||
            RigReplMotionNow().vx != 176.0f) {
            Expect(false, "execute sequence split");
            std::cout << "cut " << cut << "\n";
            return;
        }
    }
    Expect(true, "execute sequence every split");

    std::string one = Run(bytes, 1, 0);
    Expect(one == kExecuteOut && RigReplMotionNow().forward_applies == 1 &&
               RigReplMotionNow().vx == 176.0f,
           "execute sequence one-byte chunks");
    std::string twenty = Run(bytes, 20, 0);
    Expect(twenty == kExecuteOut && RigReplMotionNow().forward_applies == 1 &&
               RigReplMotionNow().vx == 176.0f,
           "execute sequence 20-byte chunks");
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

}  // namespace

int main() {
    TestUuids();
    TestConnectPasteAndInterrupt();
    TestSilentAndErrors();
    TestForwardDeadlineAndDisconnect();
    TestPasteOrderAndMemory();
    TestExecuteSequenceChunks();
    TestUtf8Chunks();
    TestLogHidesCode();
    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "all passed\n";
    return 0;
}
