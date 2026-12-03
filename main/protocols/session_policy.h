#pragma once

#include "device_state.h"

enum class IdleOpenPlace {
    kSkip,
    kOnMainLoop,
    kOffMainLoop,
};

struct IdleOpenInput {
    bool enabled = false;
    bool channel_open = false;
    bool open_in_flight = false;
    DeviceState state = kDeviceStateUnknown;
    bool session_was_open = false;
    int retry_wait = 0;
};

inline IdleOpenPlace PlanIdleOpen(const IdleOpenInput& in) {
    if (!in.enabled || in.channel_open || in.open_in_flight || in.state != kDeviceStateIdle ||
        in.session_was_open || in.retry_wait > 0) {
        return IdleOpenPlace::kSkip;
    }
    return IdleOpenPlace::kOffMainLoop;
}

inline bool CallStopLeaves(bool remote_call) {
    return remote_call;
}

inline bool WakeContinuesOnOpenIdle(DeviceState state, bool channel_open) {
    return state == kDeviceStateIdle && channel_open;
}
