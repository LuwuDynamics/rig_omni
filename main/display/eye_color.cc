#include "eye_color.h"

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

const char* EyeColorMissingArgument() {
    return "Invalid color";
}
