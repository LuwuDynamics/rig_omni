#include "eye_color.h"

#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include <windows.h>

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

std::string ReadOpened(std::ifstream& in) {
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string ReadRepoFile(const char* path) {
    std::ifstream direct(path);
    if (direct) {
        return ReadOpened(direct);
    }
    char exe[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return {};
    }
    std::string dir(exe, n);
    const auto slash = dir.find_last_of("\\/");
    if (slash == std::string::npos) {
        return {};
    }
    dir.resize(slash);
    std::ifstream from_exe(dir + "\\..\\..\\" + path);
    if (!from_exe) {
        return {};
    }
    return ReadOpened(from_exe);
}

const char* EyeColorMissingReply(const char* registered) {
    if (registered != nullptr) {
        return registered;
    }
    return "Missing valid argument: color";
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

    Expect(std::strcmp(EyeColorMissingArgument(), "Invalid color") == 0,
           "set_eye_color missing color says Invalid color");
    Expect(std::strcmp(EyeColorMissingReply(nullptr), "Missing valid argument: color") == 0,
           "a color property without MissingArgument uses the generic reply");
    Expect(std::strcmp(EyeColorMissingReply(EyeColorMissingArgument()), "Invalid color") == 0,
           "registered missing color replaces the generic reply");
    const std::string board = ReadRepoFile("main/boards/puppy/puppy_board.cc");
    const std::string header = ReadRepoFile("main/display/eye_color.h");
    Expect(!header.empty() && header.find("EyeColorMissingArgumentMessage") == std::string::npos,
           "EyeColorMissingArgumentMessage is not part of the firmware API");
    const auto tool = board.find("self.screen.set_eye_color");
    const auto next = board.find("mcp_server.AddTool", tool == std::string::npos ? 0 : tool + 1);
    const std::string slice = tool == std::string::npos ? std::string() : board.substr(tool, next - tool);
    Expect(slice.find("MissingArgument{EyeColorMissingArgument()}") != std::string::npos,
           "set_eye_color registers MissingArgument for color");

    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "eye_color_test passed\n";
    return 0;
}
