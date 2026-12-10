"""--write must keep the fixture when the bundle has no keys."""

import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "rig_blocks_extract.py"
WORK = ROOT / "tests" / "host-build" / "extract-test"


def run(bundle, fixture, write):
    cmd = [sys.executable, str(TOOL), "--bundle-dir", str(bundle), "--fixture", str(fixture)]
    if write:
        cmd.append("--write")
    return subprocess.run(cmd, cwd=str(ROOT), capture_output=True, text=True)


def main():
    failures = 0
    bundle = WORK / "empty"
    bundle.mkdir(parents=True, exist_ok=True)
    (bundle / "blank.js").write_text("var minified=function(){return 1};\n", encoding="utf-8")
    fixture = WORK / "fixture.txt"
    original = "uuid.servicio keep\n"
    fixture.write_text(original, encoding="utf-8")
    empty = run(bundle, fixture, True)
    kept = fixture.read_text(encoding="utf-8")
    if empty.returncode != 20 or kept != original:
        print("FAIL write without keys")
        print(empty.returncode)
        print(kept)
        failures += 1
    else:
        print("ok write without keys")

    good_fixture = WORK / "good.txt"
    source = (ROOT / "tests" / "fixtures" / "rig_blocks_ide_expectations.txt").read_text(encoding="utf-8")
    good_fixture.write_text(source.replace("ble.trozo 20", "ble.trozo 99"), encoding="utf-8")
    good = run(ROOT / "tests" / "fixtures" / "rig_blocks_mini_bundle", good_fixture, True)
    text = good_fixture.read_text(encoding="utf-8")
    if good.returncode != 0 or "ble.trozo 20" not in text or "repl.reinicio_suave" not in text:
        print("FAIL write with keys")
        print(good.returncode)
        failures += 1
    else:
        print("ok write with keys")

    partial = WORK / "partial"
    partial.mkdir(parents=True, exist_ok=True)
    (partial / "one.js").write_text("const bleTrozo = 20;\n", encoding="utf-8")
    partial_fixture = WORK / "partial.txt"
    partial_original = "uuid.servicio keep\nble.trozo 20\nrepl.prompt >>> \n"
    partial_fixture.write_text(partial_original, encoding="utf-8")
    dropped = run(partial, partial_fixture, True)
    partial_text = partial_fixture.read_text(encoding="utf-8")
    dropped_out = dropped.stdout.splitlines()
    if dropped.returncode != 10 or partial_text != partial_original or "uuid.servicio" not in dropped_out or "repl.prompt" not in dropped_out:
        print("FAIL write drops keys")
        print(dropped.returncode)
        print(partial_text)
        failures += 1
    else:
        print("ok write keeps missing keys")

    if failures:
        print("%d failed" % failures)
        return 1
    print("all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
