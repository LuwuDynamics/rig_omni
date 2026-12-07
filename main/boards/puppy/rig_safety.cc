#include "rig_safety.h"

#include "dog_move.h"
#include "rig_module.h"

#include <cstdio>

namespace {

void (*g_log)(const char* line, void* user) = nullptr;
void* g_log_user = nullptr;
int g_clips = 0;
bool g_logged = false;
RigCommandSpeed g_last{0, 0};

void Log(const char* line) {
    if (g_log != nullptr && line != nullptr) {
        g_log(line, g_log_user);
    }
}

}  // namespace

void RigSafetySetLog(void (*fn)(const char* line, void* user), void* user) {
    g_log = fn;
    g_log_user = user;
}

void RigSafetyOnScriptBegin() {
    g_clips = 0;
    g_logged = false;
}

void RigSafetyOnScriptEnd() {
    if (g_clips <= 0 || g_logged) {
        return;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "clips %d", g_clips);
    Log(buf);
    g_logged = true;
}

double RigSafetyClipAxis(double speed) {
    const double cap = kRigScriptSpeedCap;
    if (speed > cap) {
        g_clips += 1;
        return cap;
    }
    if (speed < -cap) {
        g_clips += 1;
        return -cap;
    }
    return speed;
}

void RigSafetyNoteCommand(double vx, double vyaw) {
    g_last.vx = vx;
    g_last.vyaw = vyaw;
}

RigCommandSpeed RigSafetyLastCommand() {
    return g_last;
}

int RigSafetyMoveLimitMs() {
    return kRigScriptMoveLimitMs;
}

void RigSafetyCommandMove(int64_t now_ms, float vx, float vyaw, float* out_vx, float* out_vyaw) {
    DogMoveSample sample = DogMoveCommand(now_ms, vx, vyaw, kRigScriptMoveLimitMs);
    if (out_vx != nullptr) {
        *out_vx = sample.vx;
    }
    if (out_vyaw != nullptr) {
        *out_vyaw = sample.vyaw;
    }
}

bool RigSafetyPollStop(int64_t now_ms, float* vx, float* vyaw) {
    DogMoveSample sample = DogMoveTick(now_ms);
    if (!sample.write_stop || vx == nullptr || vyaw == nullptr) {
        return false;
    }
    return DogMoveWriteStopIfCurrent(sample.epoch, vx, vyaw);
}

RigBootClick RigSafetyBootClick(bool script_running) {
    if (script_running) {
        return RigBootClick::EmergencyStop;
    }
    return RigBootClick::ToggleChat;
}

RigStopTimes RigSafetyEmergencyStop(const RigStopOps* ops) {
    RigStopTimes times;
    times.event_ms = 0;
    times.flag_ms = 0;
    times.within_budget = false;
    if (ops == nullptr) {
        return times;
    }
    if (ops->now_ms != nullptr) {
        times.event_ms = ops->now_ms(ops->user);
    }
    if (ops->interrupt != nullptr) {
        ops->interrupt(ops->user);
    }
    if (ops->now_ms != nullptr) {
        times.flag_ms = ops->now_ms(ops->user);
    }
    times.within_budget = times.flag_ms >= times.event_ms &&
                          (times.flag_ms - times.event_ms) <= kRigBootStopBudgetMs;
    if (ops->set_velocity != nullptr) {
        ops->set_velocity(0, 0, ops->user);
    }
    if (ops->cancel_move != nullptr) {
        ops->cancel_move(ops->user);
    }
    if (ops->clear_state != nullptr) {
        ops->clear_state(ops->user);
    }
    if (ops->laser_off != nullptr) {
        ops->laser_off(ops->user);
    }
    Log("boot stop");
    return times;
}
