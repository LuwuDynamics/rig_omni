#pragma once

#include <cstdint>
#include <cstring>

struct SpeakerFace {
    uint32_t background = 0;
    uint32_t foreground = 0;
    bool gradient = false;
    bool active = false;
};

inline bool ParseAccentColor(const char* accent, uint32_t* out) {
    if (accent == nullptr || std::strlen(accent) != 7 || accent[0] != '#') {
        return false;
    }
    uint32_t value = 0;
    for (int i = 1; i < 7; ++i) {
        const char c = accent[i];
        int digit = -1;
        if (c >= '0' && c <= '9') {
            digit = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            digit = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            digit = c - 'A' + 10;
        }
        if (digit < 0) {
            return false;
        }
        value = (value << 4) | static_cast<uint32_t>(digit);
    }
    *out = value;
    return true;
}

inline bool ParseSpeakerMessage(const char* speaker, const char* accent, SpeakerFace* out) {
    if (speaker == nullptr || out == nullptr) {
        return false;
    }
    SpeakerFace face;
    face.active = true;
    if (std::strcmp(speaker, "grok") == 0) {
        face.background = 0x0077FF;
        face.foreground = 0xFF6A00;
    } else if (std::strcmp(speaker, "gemini") == 0) {
        face.background = 0x7C3AED;
        face.foreground = 0xF472B6;
        face.gradient = true;
    } else if (std::strcmp(speaker, "claude") == 0) {
        face.background = 0xC45C3E;
        face.foreground = 0xE08A5C;
    } else if (std::strcmp(speaker, "nemo") == 0) {
        face.background = 0x0A1F44;
        face.foreground = 0x000000;
    } else if (std::strcmp(speaker, "linxis-jr") == 0) {
        face.background = 0x000000;
        face.foreground = 0xF5A623;
    } else if (std::strcmp(speaker, "bot") == 0) {
        uint32_t color = 0;
        if (!ParseAccentColor(accent, &color)) {
            return false;
        }
        face.background = 0x000000;
        face.foreground = color;
    } else {
        return false;
    }
    *out = face;
    return true;
}

inline int MixChannel(int from, int to, int t, int denom) {
    return from + (to - from) * t / denom;
}

inline uint32_t MixRgb(uint32_t from, uint32_t to, int t, int denom) {
    if (denom <= 0) {
        return from;
    }
    if (t < 0) {
        t = 0;
    }
    if (t > denom) {
        t = denom;
    }
    const int r = MixChannel((from >> 16) & 0xFF, (to >> 16) & 0xFF, t, denom);
    const int g = MixChannel((from >> 8) & 0xFF, (to >> 8) & 0xFF, t, denom);
    const int b = MixChannel(from & 0xFF, to & 0xFF, t, denom);
    return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

inline uint16_t Rgb888ToPanel565(uint32_t rgb) {
    const uint16_t r = static_cast<uint16_t>((rgb >> 19) & 0x1F);
    const uint16_t g = static_cast<uint16_t>((rgb >> 10) & 0x3F);
    const uint16_t b = static_cast<uint16_t>((rgb >> 3) & 0x1F);
    const uint16_t color = static_cast<uint16_t>((r << 11) | (g << 5) | b);
    return static_cast<uint16_t>((color << 8) | (color >> 8));
}

inline int PanelPixelLuma(uint16_t panel) {
    const uint16_t color = static_cast<uint16_t>((panel << 8) | (panel >> 8));
    const int r = (color >> 11) & 0x1F;
    const int g = (color >> 5) & 0x3F;
    const int b = color & 0x1F;
    return r * 8 + g * 4 + b * 8;
}

inline uint16_t RecolorPixel(uint16_t src, int y, int height, const SpeakerFace& face) {
    if (!face.active) {
        return src;
    }
    const bool bright = PanelPixelLuma(src) >= 280;
    uint32_t rgb = bright ? face.foreground : face.background;
    if (face.gradient) {
        const int denom = height > 1 ? height - 1 : 1;
        int t = y;
        if (t < 0) {
            t = 0;
        }
        if (t > denom) {
            t = denom;
        }
        const int scale = denom * 2;
        rgb = bright ? MixRgb(face.background, face.foreground, t + denom, scale)
                     : MixRgb(face.background, face.foreground, t, scale);
    }
    return Rgb888ToPanel565(rgb);
}
