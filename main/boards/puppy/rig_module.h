#pragma once

#include <stdint.h>

class RigHost;

enum class RigCallStatus { Supported, Unsupported, Unknown };

constexpr int kRigScriptSpeedCap = 60;

void RigModuleBind(RigHost* host);
void RigModuleRegister();
void RigModuleSetRunningHook(void (*fn)(bool running, void* user), void* user);

bool rig_script_running();
void rig_script_begin();
void rig_script_end();

RigCallStatus rig_call_status(const char* call);
const char* rig_call_reason(const char* call);
const char* rig_blocks_message();

const char* rig_tool_dog_move(int dog_vx, int dog_vyaw, int time_ms, int64_t now_ms, float* vx, float* vyaw,
                              int* control_mode, uint16_t* motor_speed);
const char* rig_tool_action(uint8_t* action_id, uint8_t id);
const char* rig_tool_laser(int mode, int* applied);
const char* rig_tool_gate(int* applied);
