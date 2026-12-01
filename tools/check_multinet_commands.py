#!/usr/bin/env python3
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from build_default_assets import load_multinet_commands, make_multinet_model_info

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PATH = os.path.join(ROOT, "main", "boards", "puppy", "multinet_commands.json")

# Single-character alphabet from esp-sr tool/multinet_g2p.py (map_phonemes).
ALPHABET = {
    "AE1": "a", "N": "N", "OW1": "b", "V": "V", "AH0": "c", "L": "L", "F": "F",
    "EY1": "d", "S": "S", "B": "B", "R": "R", "AO1": "e", "D": "D", "AH1": "c",
    "EH1": "f", "OW0": "b", "IH0": "g", "G": "G", "HH": "h", "K": "K", "IH1": "g",
    "W": "W", "AY1": "i", "T": "T", "M": "M", "Z": "Z", "DH": "j", "ER0": "k",
    "P": "P", "NG": "l", "IY1": "m", "AA1": "n", "Y": "Y", "UW1": "o", "IY0": "m",
    "EH2": "f", "CH": "p", "AE0": "a", "JH": "q", "ZH": "r", "AA2": "n", "SH": "s",
    "AW1": "t", "OY1": "u", "AW2": "t", "IH2": "g", "AE2": "a", "EY2": "d",
    "ER1": "k", "TH": "v", "UH1": "w", "UW2": "o", "OW2": "b", "AY2": "i",
    "UW0": "o", "AH2": "c", "EH0": "f", "AW0": "t", "AO2": "e", "AO0": "e",
    "UH0": "w", "UH2": "w", "AA0": "n", "AY0": "i", "IY2": "m", "EY0": "d",
    "ER2": "k", "OY2": "u", "OY0": "u",
}

# ARPABET for the English pronunciations. MultiNet7 maps these, it does not
# take the ARPABET tokens themselves as the command string.
PRONUNCIATION = {
    "Groki": ["G", "R", "OW1", "K", "IY1"],
    "Yemi": ["Y", "EH1", "M", "IY1"],
}
GRAPHEME = {
    "Groki": "groki",
    "Yemi": "yemi",
}


def map_phonemes(tokens):
    out = []
    for token in tokens:
        if token not in ALPHABET:
            raise SystemExit("phoneme %s missing from multinet alphabet" % token)
        out.append(ALPHABET[token])
    return "".join(out)


language, commands = load_multinet_commands(PATH)
info = make_multinet_model_info(language, commands)
texts = [item["text"] for item in info["commands"]]
actions = [item["action"] for item in info["commands"]]
if texts != ["Groki", "Yemi"]:
    raise SystemExit("texts %s" % texts)
if actions != ["wake", "wake"]:
    raise SystemExit("actions %s" % actions)
if any(item["text"] == "Gemi" for item in info["commands"]):
    raise SystemExit("Gemi must not be a multinet text")
if info["language"] != "en":
    raise SystemExit("language %s" % info["language"])

print("multinet commands")
for item in info["commands"]:
    text = item["text"]
    expected = map_phonemes(PRONUNCIATION[text])
    command = item["command"]
    phonemes = item.get("phonemes", "")
    if command != GRAPHEME[text]:
        raise SystemExit("grapheme %s for %s" % (command, text))
    if " " in command:
        raise SystemExit("command is not a grapheme: %s" % command)
    if phonemes != expected:
        raise SystemExit("phonemes %s expected %s for %s" % (phonemes, expected, text))
    print("%s phonemes=%s text=%s action=%s" % (command, phonemes, text, item["action"]))
print("check_multinet_commands passed")
