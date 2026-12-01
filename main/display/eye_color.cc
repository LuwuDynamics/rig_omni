#include "eye_color.h"

#include <cstring>

bool ParseEyeColor(const char* color, SpeakerFace* out) {
    if (out == nullptr) {
        return false;
    }
    SpeakerFace face;
    if (!ParseSpeakerMessage("bot", color, &face)) {
        return false;
    }
    *out = face;
    return true;
}

const char* EyeColorMissingArgumentMessage(const char* tool_name, const char* argument_name) {
    if (tool_name == nullptr || argument_name == nullptr) {
        return nullptr;
    }
    if (std::strcmp(tool_name, "self.screen.set_eye_color") == 0 && std::strcmp(argument_name, "color") == 0) {
        return "Invalid color";
    }
    return nullptr;
}
