#pragma once

#include "speaker_palette.h"

bool ParseEyeColor(const char* color, SpeakerFace* out);

const char* EyeColorMissingArgumentMessage(const char* tool_name, const char* argument_name);
