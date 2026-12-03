#include "eye_color.h"

#include <cstring>
#include <iostream>

namespace {

int failures = 0;

void Expect(bool condition, const char* name) {
    if (condition) {
        std::cout << "ok " << name << "\n";
        return;
    }
    std::cout << "FAIL " << name << "\n";
    failures++;
}

bool SameFace(const SpeakerFace& a, const SpeakerFace& b) {
    return a.background == b.background && a.foreground == b.foreground && a.gradient == b.gradient &&
           a.active == b.active;
}

SpeakerFace Sentinel() {
    SpeakerFace face;
    face.background = 0x111111;
    face.foreground = 0x222222;
    face.gradient = true;
    face.active = false;
    return face;
}

void ExpectUnchanged(const char* color, const char* name) {
    SpeakerFace face = Sentinel();
    const SpeakerFace before = face;
    Expect(!ParseEyeColor(color, &face) && SameFace(face, before), name);
}

void ExpectBot(const char* color, uint32_t foreground, const char* name) {
    SpeakerFace face = Sentinel();
    SpeakerFace bot;
    const bool parsed = ParseEyeColor(color, &face) && ParseSpeakerMessage("bot", color, &bot);
    Expect(parsed && SameFace(face, bot) && face.background == 0x000000 && face.foreground == foreground &&
               !face.gradient && face.active,
           name);
}

}  // namespace

int main() {
    ExpectBot("#00FF88", 0x00FF88, "#00FF88 paints bot green on black");
    ExpectBot("#00ff88", 0x00FF88, "#00ff88 paints the same green on black");
    ExpectBot("#AaBbCc", 0xAABBCC, "#AaBbCc paints bot 0xAABBCC on black");

    SpeakerFace green;
    Expect(ParseEyeColor("#00FF88", &green), "green face for pixels");
    Expect(RecolorPixel(0xFFFF, 0, 240, green) == 0xF107, "bright eye pixel is #00FF88");
    Expect(RecolorPixel(0x0000, 0, 240, green) == 0x0000, "dark face pixel stays black");

    ExpectUnchanged("00FF88", "00FF88 is rejected");
    ExpectUnchanged("#00FF8", "#00FF8 is rejected");
    ExpectUnchanged("#GG0000", "#GG0000 is rejected");
    ExpectUnchanged(nullptr, "missing color is rejected");
    ExpectUnchanged("", "empty color is rejected");
    ExpectUnchanged("#00FF88 ", "trailing space is rejected");
    ExpectUnchanged("#00FF880", "seven hex digits are rejected");
    ExpectUnchanged("0x00FF88", "0x prefix is rejected");
    ExpectUnchanged("#00FF8G", "non-hex digit is rejected");

    SpeakerFace face;
    Expect(ParseEyeColor("#00FF88", &face), "green before speaker");
    Expect(ParseSpeakerMessage("grok", nullptr, &face), "grok speaker applies");
    Expect(face.background == 0x0077FF, "grok background returns");
    Expect(face.foreground == 0xFF6A00, "grok foreground returns");
    Expect(!face.gradient, "grok is not a gradient");
    Expect(face.active, "grok face is active");

    SpeakerFace held;
    Expect(ParseEyeColor("#00FF88", &held), "green held before an unknown speaker");
    SpeakerFace proposed = held;
    Expect(!ParseSpeakerMessage("nope", nullptr, &proposed) && SameFace(proposed, held),
           "unknown speaker does not replace the eye color");
    Expect(ParseSpeakerMessage("gemini", nullptr, &held), "gemini speaker applies");
    Expect(held.background == 0x7C3AED && held.foreground == 0xF472B6 && held.gradient && held.active,
           "gemini palette returns");

    Expect(std::strcmp(EyeColorMissingArgumentMessage("self.screen.set_eye_color", "color"), "Invalid color") == 0,
           "missing color argument is Invalid color");
    const char* renamed = EyeColorMissingArgumentMessage("self.screen.renamed", "color");
    Expect(renamed != nullptr && std::strcmp(renamed, "Invalid color") == 0,
           "renamed tool still reports Invalid color");
    Expect(EyeColorMissingArgumentMessage("self.dog.move", "dog_vx") == nullptr,
           "other tools keep their own missing-argument error");

    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "eye_color_test passed\n";
    return 0;
}
