#include "call_message.h"
#include "session_policy.h"

#include <iostream>

namespace {

int failures = 0;

void Expect(BridgeControl actual, BridgeControl expected, const char* name) {
    if (actual == expected) {
        std::cout << "ok " << name << "\n";
        return;
    }
    std::cout << "FAIL " << name << "\n";
    failures++;
}

void Expect(bool condition, const char* name) {
    if (condition) {
        std::cout << "ok " << name << "\n";
        return;
    }
    std::cout << "FAIL " << name << "\n";
    failures++;
}

}  // namespace

int main() {
    Expect(ClassifyBridgeControl("call", "start"), BridgeControl::kCallStart, "call state start");
    Expect(ClassifyBridgeControl("call", "stop"), BridgeControl::kCallStop, "call state stop");
    Expect(ClassifyBridgeControl("call", "pause"), BridgeControl::kIgnore, "call state invalid");
    Expect(ClassifyBridgeControl("call", nullptr), BridgeControl::kIgnore, "call without state");
    Expect(ClassifyBridgeControl("keepalive", nullptr), BridgeControl::kKeepalive, "keepalive");

    IdleOpenInput due;
    due.enabled = true;
    due.state = kDeviceStateIdle;
    Expect(PlanIdleOpen(due) == IdleOpenPlace::kOffMainLoop, "idle retry opens off the main loop");
    IdleOpenInput inflight = due;
    inflight.open_in_flight = true;
    Expect(PlanIdleOpen(inflight) == IdleOpenPlace::kSkip, "an open already running is not started again");
    Expect(!CallStopLeaves(false), "call stop leaves a local conversation alone");
    Expect(CallStopLeaves(true), "call stop leaves a remote call");
    Expect(WakeContinuesOnOpenIdle(kDeviceStateIdle, true), "wake word continues when idle already has a channel");
    Expect(!WakeContinuesOnOpenIdle(kDeviceStateListening, true), "listening does not use the idle channel path");

    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "all passed\n";
    return 0;
}
