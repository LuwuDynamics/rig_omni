#pragma once

#include <stddef.h>
#include <stdint.h>

enum RigReplEffect {
    kRigEffectNone = 0,
    kRigEffectStand = 1,
    kRigEffectForward = 2,
    kRigEffectStop = 3,
    kRigEffectWave = 4,
    kRigEffectHalt = 5,
};

struct RigReplMotion {
    int effect;
    float vx;
    float vyaw;
    int control_mode;
    int motor_speed;
    int action_id;
    int forward_applies;
    unsigned seq;
};

enum { kRigReplPendingCap = 4096 };

void RigReplReset();
void RigReplDiscardPending();
void RigReplSetFlush(void (*fn)(void* user), void* user);
void RigReplSetNotifyMax(size_t max_bytes);
void RigReplSetLog(void (*fn)(const char* line, void* user), void* user);
void RigReplOnConnect();
void RigReplOnSubscribe();
void RigReplOnDisconnect();
void RigReplFeed(const uint8_t* data, size_t len, int64_t now_ms);
void RigReplTick(int64_t now_ms);
RigReplMotion RigReplMotionNow();
size_t RigReplDrain(uint8_t* dst, size_t cap);
