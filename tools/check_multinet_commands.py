#!/usr/bin/env python3
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from build_default_assets import load_multinet_commands, make_multinet_model_info

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PATH = os.path.join(ROOT, "main", "boards", "puppy", "multinet_commands.json")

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
    print("%s text=%s action=%s" % (item["command"], item["text"], item["action"]))
print("check_multinet_commands passed")
