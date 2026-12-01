#include "call_message.h"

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

}  // namespace

int main() {
    Expect(ClassifyBridgeControl("call", "start"), BridgeControl::kCallStart, "call state start");
    Expect(ClassifyBridgeControl("call", "stop"), BridgeControl::kCallStop, "call state stop");
    Expect(ClassifyBridgeControl("call", "pause"), BridgeControl::kIgnore, "call state invalid");
    Expect(ClassifyBridgeControl("call", nullptr), BridgeControl::kIgnore, "call without state");
    Expect(ClassifyBridgeControl("keepalive", nullptr), BridgeControl::kKeepalive, "keepalive");

    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "all passed\n";
    return 0;
}
