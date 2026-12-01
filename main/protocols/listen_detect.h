#pragma once

#include <string>

inline std::string ListenDetectMessage(const std::string& session_id, const std::string& wake_word) {
    return std::string("{\"session_id\":\"") + session_id +
           "\",\"type\":\"listen\",\"state\":\"detect\",\"text\":\"" + wake_word + "\"}";
}
