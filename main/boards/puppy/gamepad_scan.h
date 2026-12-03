#pragma once

enum class GamepadScan {
    kNone,
    kActive,
    kPassive,
};

inline GamepadScan PlanGamepadScan(bool synced, bool suspended, bool connecting, bool connected,
                                   bool scanning, bool pairing, bool have) {
    if (!synced || suspended || connecting || connected) {
        return GamepadScan::kNone;
    }
    if (pairing) {
        return GamepadScan::kActive;
    }
    if (scanning) {
        return GamepadScan::kNone;
    }
    if (have) {
        return GamepadScan::kPassive;
    }
    return GamepadScan::kNone;
}

inline bool EngageGait(bool was_stopped, bool driving) {
    return was_stopped && driving;
}
