#pragma once

enum class BridgeControl {
    kIgnore,
    kKeepalive,
    kCallStart,
    kCallStop,
};

BridgeControl ClassifyBridgeControl(const char* type, const char* state);
