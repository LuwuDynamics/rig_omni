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
    (void)tool_name;
    if (argument_name != nullptr && std::strcmp(argument_name, "color") == 0) {
        return "Invalid color";
    }
    return nullptr;
}
