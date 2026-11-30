#pragma once

#include <string>

struct CheckVersionUrlInput {
    std::string nvs_ota_url;
    std::string config_ota_url;
    bool overseas;
};

struct BootProtocolInput {
    bool ota_has_mqtt;
    bool ota_has_websocket;
    std::string nvs_websocket_url;
    std::string config_websocket_url;
};

enum class BootProtocol {
    kMqtt,
    kWebsocket,
};

std::string ResolveCheckVersionUrl(const CheckVersionUrlInput& input);
BootProtocol ChooseBootProtocol(const BootProtocolInput& input);
bool ActivationChallengeErasesNvs(const std::string& check_version_url);
