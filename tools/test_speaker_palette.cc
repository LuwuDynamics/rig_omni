#include "../main/display/speaker_palette.h"
#include "../main/protocols/listen_detect.h"

#include <cstdio>

static int g_failures = 0;

static void Expect(bool ok, const char* name) {
    if (ok) {
        std::printf("PASS %s\n", name);
        return;
    }
    std::printf("FAIL %s\n", name);
    g_failures += 1;
}

static int MaxChannelGap(uint16_t panel_a, uint16_t panel_b) {
    const uint16_t a = static_cast<uint16_t>((panel_a << 8) | (panel_a >> 8));
    const uint16_t b = static_cast<uint16_t>((panel_b << 8) | (panel_b >> 8));
    const int ar = ((a >> 11) & 0x1F) * 8;
    const int ag = ((a >> 5) & 0x3F) * 4;
    const int ab = (a & 0x1F) * 8;
    const int br = ((b >> 11) & 0x1F) * 8;
    const int bg = ((b >> 5) & 0x3F) * 4;
    const int bb = (b & 0x1F) * 8;
    int dr = ar - br;
    int dg = ag - bg;
    int db = ab - bb;
    if (dr < 0) {
        dr = -dr;
    }
    if (dg < 0) {
        dg = -dg;
    }
    if (db < 0) {
        db = -db;
    }
    int gap = dr;
    if (dg > gap) {
        gap = dg;
    }
    if (db > gap) {
        gap = db;
    }
    return gap;
}

static int PanelRed(uint16_t panel) {
    const uint16_t color = static_cast<uint16_t>((panel << 8) | (panel >> 8));
    return ((color >> 11) & 0x1F) * 8;
}

static SpeakerFace KeepPrevious(const SpeakerFace& current, const char* speaker, const char* accent) {
    SpeakerFace next;
    if (!ParseSpeakerMessage(speaker, accent, &next)) {
        return current;
    }
    return next;
}

int main() {
    Expect(ListenDetectMessage("sess", "Groki") ==
               "{\"session_id\":\"sess\",\"type\":\"listen\",\"state\":\"detect\",\"text\":\"Groki\"}",
           "wake json Groki");
    Expect(ListenDetectMessage("sess", "Yemi") ==
               "{\"session_id\":\"sess\",\"type\":\"listen\",\"state\":\"detect\",\"text\":\"Yemi\"}",
           "wake json Yemi");

    SpeakerFace grok;
    Expect(ParseSpeakerMessage("grok", nullptr, &grok) && grok.background == 0x0077FF &&
               grok.foreground == 0xFF6A00 && !grok.gradient,
           "grok palette");
    SpeakerFace gemini;
    Expect(ParseSpeakerMessage("gemini", nullptr, &gemini) && gemini.gradient &&
               gemini.background == 0x7C3AED && gemini.foreground == 0xF472B6,
           "gemini palette");
    SpeakerFace claude;
    Expect(ParseSpeakerMessage("claude", nullptr, &claude) && claude.background == 0xC45C3E &&
               claude.foreground == 0xE08A5C,
           "claude palette");
    SpeakerFace nemo;
    Expect(ParseSpeakerMessage("nemo", nullptr, &nemo) && nemo.background == 0x0A1F44 &&
               nemo.foreground == 0x000000,
           "nemo palette");
    SpeakerFace linxis;
    Expect(ParseSpeakerMessage("linxis-jr", nullptr, &linxis) && linxis.background == 0x000000 &&
               linxis.foreground == 0xF5A623,
           "linxis-jr palette");
    SpeakerFace bot;
    Expect(ParseSpeakerMessage("bot", "#00ff00", &bot) && bot.background == 0x000000 &&
               bot.foreground == 0x00FF00,
           "bot lowercase accent");
    Expect(!ParseSpeakerMessage("bot", nullptr, &bot), "bot without accent");
    Expect(!ParseSpeakerMessage("bot", "00FF00", &bot), "bot accent missing hash");
    Expect(!ParseSpeakerMessage("bot", "#", &bot), "bot accent hash only");
    Expect(!ParseSpeakerMessage("bot", "#00FF0", &bot), "bot accent short");
    Expect(!ParseSpeakerMessage("bot", "#00FF00GG", &bot), "bot accent long");
    Expect(!ParseSpeakerMessage("Grok", nullptr, &grok), "speaker case");
    Expect(!ParseSpeakerMessage("Gemi", nullptr, &grok), "Gemi is not a speaker");
    Expect(!ParseSpeakerMessage("gemi", nullptr, &grok), "gemi is not a speaker");

    const SpeakerFace kept = KeepPrevious(grok, "bot", nullptr);
    Expect(kept.background == grok.background && kept.foreground == grok.foreground &&
               kept.gradient == grok.gradient,
           "invalid bot keeps previous");

    const uint16_t black = 0;
    const uint16_t white = 0xFFFF;
    const uint16_t grok_bg = RecolorPixel(black, 0, 240, grok);
    const uint16_t grok_fg = RecolorPixel(white, 0, 240, grok);
    const uint16_t claude_bg = RecolorPixel(black, 0, 240, claude);
    const uint16_t nemo_bg = RecolorPixel(black, 0, 240, nemo);
    const uint16_t nemo_fg = RecolorPixel(white, 0, 240, nemo);
    const uint16_t linxis_fg = RecolorPixel(white, 0, 240, linxis);
    const uint16_t bot_fg = RecolorPixel(white, 0, 240, bot);
    const uint16_t gemini_top = RecolorPixel(black, 0, 240, gemini);
    const uint16_t gemini_bottom = RecolorPixel(black, 239, 240, gemini);
    Expect(grok_bg != grok_fg, "grok two colors");
    Expect(gemini_top != gemini_bottom, "gemini gradient");
    const int gemini_rows[] = {0, 90, 119, 239};
    for (int y : gemini_rows) {
        const uint16_t eye = RecolorPixel(white, y, 240, gemini);
        const uint16_t ground = RecolorPixel(black, y, 240, gemini);
        Expect(MaxChannelGap(eye, ground) >= 48, "gemini eye stands off background");
        Expect(PanelRed(eye) > PanelRed(ground), "gemini eye stays pinker than background");
    }
    Expect(nemo_fg != nemo_bg, "nemo inverted eyes");
    Expect(grok_bg != claude_bg && grok_bg != nemo_bg && claude_bg != nemo_bg, "backgrounds differ");
    Expect(linxis_fg != bot_fg && linxis_fg != grok_fg, "foregrounds differ");
    Expect(RecolorPixel(white, 10, 240, SpeakerFace{}) == white, "inactive leaves pixel");

    if (g_failures != 0) {
        std::printf("failures %d\n", g_failures);
        return 1;
    }
    std::printf("speaker palette host test passed\n");
    return 0;
}
