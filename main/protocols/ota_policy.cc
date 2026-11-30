#include "ota_policy.h"

#include "tunnel_access.h"

namespace {

const char* kLuwuOverseasCheckVersionUrl = "https://xl-api.luwudynamics.ai/xiaolu/ota/";
const char* kLuwuDomesticCheckVersionUrl = "https://xl-api.xgorobot.com/xiaolu/ota/";

bool LuwuCheckVersionHost(const std::string& check_version_url) {
    std::string host = HostOf(check_version_url);
    return host == "xl-api.luwudynamics.ai" || host == "xl-api.xgorobot.com";
}

}  // namespace

std::string ResolveCheckVersionUrl(const CheckVersionUrlInput& input) {
    return FirstNonEmpty(input.nvs_ota_url,
                         FirstNonEmpty(input.config_ota_url,
                                       input.overseas ? kLuwuOverseasCheckVersionUrl
                                                      : kLuwuDomesticCheckVersionUrl));
}

BootProtocol ChooseBootProtocol(const BootProtocolInput& input) {
    if (input.ota_has_mqtt) {
        return BootProtocol::kMqtt;
    }
    if (input.ota_has_websocket || !input.nvs_websocket_url.empty() ||
        !input.config_websocket_url.empty()) {
        return BootProtocol::kWebsocket;
    }
    return BootProtocol::kMqtt;
}

bool ActivationChallengeErasesNvs(const std::string& check_version_url) {
    return LuwuCheckVersionHost(check_version_url);
}
