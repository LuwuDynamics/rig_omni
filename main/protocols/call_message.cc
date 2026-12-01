#include "call_message.h"

#include <cstring>

BridgeControl ClassifyBridgeControl(const char* type, const char* state) {
    if (type == nullptr) {
        return BridgeControl::kIgnore;
    }
    if (std::strcmp(type, "keepalive") == 0) {
        return BridgeControl::kKeepalive;
    }
    if (std::strcmp(type, "call") != 0) {
        return BridgeControl::kIgnore;
    }
    if (state != nullptr && std::strcmp(state, "start") == 0) {
        return BridgeControl::kCallStart;
    }
    if (state != nullptr && std::strcmp(state, "stop") == 0) {
        return BridgeControl::kCallStop;
    }
    return BridgeControl::kIgnore;
}
