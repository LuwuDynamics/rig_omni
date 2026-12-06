#pragma once

#include <stdint.h>

constexpr int kRigScriptMoveLimitMs = 10000;
constexpr int kRigBootStopBudgetMs = 200;

enum class RigBootClick : int {
    ToggleChat = 0,
    EmergencyStop = 1,
};

struct RigStopOps {
    int64_t (*now_ms)(void* user);
    void (*interrupt)(void* user);
    void (*set_velocity)(float vx, float vyaw, void* user);
    void (*cancel_move)(void* user);
    void (*clear_state)(void* user);
    void (*laser_off)(void* user);
    void* user;
};

struct RigStopTimes {
    int64_t event_ms;
    int64_t flag_ms;
    bool within_budget;
};

struct RigCommandSpeed {
    double vx;
    double vyaw;
};

void RigSafetySetLog(void (*fn)(const char* line, void* user), void* user);
void RigSafetyOnScriptBegin();
void RigSafetyOnScriptEnd();
double RigSafetyClipAxis(double speed);
void RigSafetyNoteCommand(double vx, double vyaw);
RigCommandSpeed RigSafetyLastCommand();
int RigSafetyMoveLimitMs();
void RigSafetyCommandMove(int64_t now_ms, float vx, float vyaw, float* out_vx, float* out_vyaw);
bool RigSafetyPollStop(int64_t now_ms, float* vx, float* vyaw);
RigBootClick RigSafetyBootClick(bool script_running);
RigStopTimes RigSafetyEmergencyStop(const RigStopOps* ops);
