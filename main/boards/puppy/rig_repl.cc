#include "rig_repl.h"

#include "dog_move.h"
#include "rig_files.h"
#include "rig_py.h"

#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace {

enum class Mode { Normal, Paste };

constexpr size_t kPasteLimit = 2048;

Mode mode = Mode::Normal;
std::string line;
std::string paste;
std::string pending;
std::mutex pending_mu;
size_t notify_max = 20;
int64_t now_ms = 0;
RigReplMotion motion{};
void (*log_fn)(const char* line, void* user) = nullptr;
void* log_user = nullptr;
void (*flush_fn)(void* user) = nullptr;
void* flush_user = nullptr;

void AppendPending(const char* data, size_t len) {
    if (data == nullptr || len == 0 || pending.size() >= kRigReplPendingCap) {
        return;
    }
    size_t room = kRigReplPendingCap - pending.size();
    if (len > room) {
        len = room;
    }
    pending.append(data, len);
}

void OnPyWrite(const char* data, size_t len, void* user) {
    (void)user;
    {
        std::lock_guard<std::mutex> lock(pending_mu);
        AppendPending(data, len);
    }
    if (flush_fn != nullptr) {
        flush_fn(flush_user);
    }
}

void OnPyDone(void* user) {
    (void)user;
    {
        std::lock_guard<std::mutex> lock(pending_mu);
        AppendPending(">>> ", 4);
    }
    if (flush_fn != nullptr) {
        flush_fn(flush_user);
    }
}

void OnPyLog(const char* text, void* user) {
    (void)user;
    if (log_fn != nullptr) {
        log_fn(text, log_user);
    }
}

const char* StateName() {
    return mode == Mode::Paste ? "PEGADO" : "NORMAL";
}

void Log(size_t bytes) {
    if (log_fn == nullptr) {
        return;
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "state=%s bytes=%u", StateName(),
                  static_cast<unsigned>(bytes));
    log_fn(buf, log_user);
}

void Out(const char* text) {
    std::lock_guard<std::mutex> lock(pending_mu);
    if (text != nullptr) {
        AppendPending(text, std::strlen(text));
    }
}

void Out(const std::string& text) {
    std::lock_guard<std::mutex> lock(pending_mu);
    AppendPending(text.data(), text.size());
}

void Touch(int effect) {
    motion.effect = effect;
    motion.seq += 1;
}

void HaltMotion() {
    DogMoveCancel();
    motion.vx = 0.0f;
    motion.vyaw = 0.0f;
    motion.control_mode = 0;
    motion.motor_speed = 0;
    motion.action_id = 0;
    Touch(kRigEffectHalt);
}

std::string Trim(const std::string& in) {
    size_t begin = 0;
    while (begin < in.size() && (in[begin] == ' ' || in[begin] == '\t')) {
        begin++;
    }
    size_t end = in.size();
    while (end > begin && (in[end - 1] == ' ' || in[end - 1] == '\t')) {
        end--;
    }
    return in.substr(begin, end - begin);
}

void RunSource(const std::string& src) {
    if (!RigPySubmit(src.data(), src.size())) {
        Out("OSError: script en ejecuci\xc3\xb3n\r\n>>> ");
    }
}

void MemoryError() {
    paste.clear();
    line.clear();
    mode = Mode::Normal;
    Out("MemoryError\r\n>>> ");
}

void EnterInterrupt() {
    RigPyInterrupt();
    HaltMotion();
    mode = Mode::Normal;
    line.clear();
    paste.clear();
    if (!RigPyBusy()) {
        Out("KeyboardInterrupt\r\n>>> ");
    }
}

void FinishPaste() {
    std::string src = paste;
    paste.clear();
    line.clear();
    mode = Mode::Normal;
    RunSource(src);
}

void OnNewlineNormal() {
    if (Trim(line).empty()) {
        line.clear();
        return;
    }
    Out(line);
    Out("\r\n");
    std::string src = line;
    line.clear();
    RunSource(src);
}

void OnNewlinePaste() {
    if (paste.size() + line.size() + 1 > kPasteLimit) {
        MemoryError();
        return;
    }
    paste.append(line);
    paste.push_back('\n');
    Out(line);
    Out("\r\n=== ");
    line.clear();
}

void PushByte(uint8_t byte) {
    if (byte == 0x03) {
        EnterInterrupt();
        return;
    }
    if (byte == 0x0d) {
        return;
    }
    if (mode == Mode::Normal) {
        if (byte == 0x05) {
            mode = Mode::Paste;
            line.clear();
            paste.clear();
            Out("paste mode; Ctrl-C to cancel, Ctrl-D to finish\r\n=== ");
            return;
        }
        if (byte == 0x04) {
            line.clear();
            Out("soft reboot\r\n>>> ");
            return;
        }
        if (byte == '\n') {
            OnNewlineNormal();
            return;
        }
        if (line.size() + 1 > kPasteLimit) {
            MemoryError();
            return;
        }
        line.push_back(static_cast<char>(byte));
        return;
    }
    if (byte == 0x04) {
        FinishPaste();
        return;
    }
    if (byte == '\n') {
        OnNewlinePaste();
        return;
    }
    if (paste.size() + line.size() + 1 > kPasteLimit) {
        MemoryError();
        return;
    }
    line.push_back(static_cast<char>(byte));
}

size_t Utf8Span(unsigned char lead) {
    if ((lead & 0x80) == 0x00) {
        return 1;
    }
    if ((lead & 0xe0) == 0xc0) {
        return 2;
    }
    if ((lead & 0xf0) == 0xe0) {
        return 3;
    }
    if ((lead & 0xf8) == 0xf0) {
        return 4;
    }
    return 1;
}

}  // namespace

void RigReplSetFlush(void (*fn)(void* user), void* user) {
    flush_fn = fn;
    flush_user = user;
}

void RigReplDiscardPending() {
    std::lock_guard<std::mutex> lock(pending_mu);
    pending.clear();
}

void RigReplReset() {
    {
        std::lock_guard<std::mutex> lock(pending_mu);
        mode = Mode::Normal;
        line.clear();
        paste.clear();
        pending.clear();
    }
    now_ms = 0;
    motion = {};
    DogMoveCancel();
    RigPyInit();
    RigFsUseDeviceStore();
    RigFsRegister();
    RigFsBoot();
    RigPySetOutput(OnPyWrite, nullptr);
    RigPySetDone(OnPyDone, nullptr);
    RigPySetLog(OnPyLog, nullptr);
}

void RigReplSetNotifyMax(size_t max_bytes) {
    notify_max = max_bytes == 0 ? 20 : max_bytes;
}

void RigReplSetLog(void (*fn)(const char* line, void* user), void* user) {
    log_fn = fn;
    log_user = user;
}

void RigReplOnConnect() {
    {
        std::lock_guard<std::mutex> lock(pending_mu);
        mode = Mode::Normal;
        line.clear();
        paste.clear();
        pending.clear();
        AppendPending(">>> ", 4);
    }
    Log(0);
}

void RigReplOnSubscribe() {
    Out(">>> ");
    Log(0);
}

void RigReplOnDisconnect() {
    RigPyInterrupt();
    bool repl_move = motion.effect == kRigEffectForward || motion.effect == kRigEffectWave;
    DogMoveCancel();
    {
        std::lock_guard<std::mutex> lock(pending_mu);
        mode = Mode::Normal;
        line.clear();
        paste.clear();
        pending.clear();
    }
    if (repl_move) {
        motion.vx = 0.0f;
        motion.vyaw = 0.0f;
        motion.control_mode = 0;
        motion.motor_speed = 0;
        motion.action_id = 0;
        Touch(kRigEffectHalt);
    }
    Log(0);
}

void RigReplFeed(const uint8_t* data, size_t len, int64_t time_ms) {
    now_ms = time_ms;
    if (data == nullptr) {
        Log(0);
        return;
    }
    for (size_t i = 0; i < len; ++i) {
        PushByte(data[i]);
    }
    Log(len);
}

void RigReplTick(int64_t time_ms) {
    now_ms = time_ms;
    if (motion.effect != kRigEffectForward) {
        return;
    }
    DogMoveSample sample = DogMoveTick(time_ms);
    motion.vx = sample.vx;
    motion.vyaw = sample.vyaw;
}

RigReplMotion RigReplMotionNow() {
    return motion;
}

size_t RigReplDrain(uint8_t* dst, size_t cap) {
    std::lock_guard<std::mutex> lock(pending_mu);
    if (dst == nullptr || cap == 0 || pending.empty()) {
        return 0;
    }
    size_t limit = notify_max;
    if (cap < limit) {
        limit = cap;
    }
    size_t used = 0;
    while (used < pending.size()) {
        size_t span = Utf8Span(static_cast<unsigned char>(pending[used]));
        if (used + span > pending.size()) {
            span = pending.size() - used;
        }
        if (used + span > limit) {
            if (used == 0) {
                span = span > pending.size() ? pending.size() : span;
                std::memcpy(dst, pending.data(), span);
                pending.erase(0, span);
                return span;
            }
            break;
        }
        used += span;
    }
    if (used == 0) {
        return 0;
    }
    std::memcpy(dst, pending.data(), used);
    pending.erase(0, used);
    return used;
}
