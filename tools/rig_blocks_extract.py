"""Regenerate or compare the RIG-Blocks IDE expectation table.

Reads .js files in a bundle directory and emits only UUIDs, the name prefix,
REPL sequences, call signatures, and file-instruction strings. It does not
copy bundle source into the fixture.
"""

import pathlib
import re
import sys


def read_bundle(bundle_dir):
    if not bundle_dir.is_dir():
        raise OSError("bundle dir")
    files = sorted(p for p in bundle_dir.iterdir() if p.is_file() and p.suffix == ".js")
    if not files:
        raise OSError("no js")
    parts = []
    for path in files:
        parts.append(path.read_text(encoding="utf-8"))
    return "\n".join(parts)


def _uuid_rows(text):
    found = {}
    for match in re.finditer(r"bb37a00([123])-b922-4018-8e74-e14824b3a638", text):
        found.setdefault(match.group(1), match.group(0))
    rows = []
    for digit, key in (("1", "uuid.servicio"), ("2", "uuid.rx"), ("3", "uuid.tx")):
        if digit in found:
            rows.append((key, found[digit]))
    return rows


def _one(pattern, text, key):
    match = re.search(pattern, text)
    if match is None:
        return []
    return [(key, match.group(1))]


def _sequence(text, name, key):
    match = re.search(r"function %s\s*\([^)]*\)\s*\{(.*?)\}" % name, text, re.S)
    if match is None:
        return []
    tokens = []
    for part in re.finditer(r"send\(0x([0-9a-fA-F]+)\)|send\(code\)|wait\((\d+)\)", match.group(1)):
        if part.group(1) is not None:
            tokens.append(part.group(1).lower().zfill(2))
        elif part.group(2) is not None:
            tokens.append("w" + part.group(2))
        else:
            tokens.append("CODIGO")
    if not tokens:
        return []
    return [(key, " ".join(tokens))]


def _calls(text):
    match = re.search(r"const llamadas = \[(.*?)\];", text, re.S)
    if match is None:
        return []
    return [("llamada", item) for item in re.findall(r'"([^"]*)"', match.group(1))]


def _files(text):
    rows = []
    for key, const in (
        ("archivos.listar", "archivosListar"),
        ("archivos.leer", "archivosLeer"),
        ("archivos.subir", "archivosSubir"),
        ("archivos.borrar", "archivosBorrar"),
    ):
        match = re.search(r"const %s = \"([^\"]*)\";" % const, text)
        if match is not None:
            rows.append((key, match.group(1)))
    return rows


def extract(text):
    rows = []
    rows.extend(_uuid_rows(text))
    rows.extend(_one(r"namePrefix\s*:\s*['\"]([^'\"]+)['\"]", text, "nombre.prefijo"))
    rows.extend(_one(r"bleTrozo\s*=\s*(\d+)", text, "ble.trozo"))
    rows.extend(_one(r"blePausaMs\s*=\s*(\d+)", text, "ble.pausa_ms"))
    rows.extend(_sequence(text, "ejecutar", "repl.ejecutar"))
    rows.extend(_sequence(text, "detener", "repl.detener"))
    rows.extend(_sequence(text, "reinicio_suave", "repl.reinicio_suave"))
    rows.extend(_one(r'replPrompt\s*=\s*"([^"]*)"', text, "repl.prompt"))
    rows.extend(_calls(text))
    rows.extend(_files(text))
    return rows


def load_fixture(path):
    raw = path.read_text(encoding="utf-8")
    rows = []
    for line in raw.splitlines():
        if line.strip() == "":
            continue
        key, sep, val = line.partition(" ")
        if sep == "":
            raise OSError("fixture line")
        rows.append((key, val))
    return rows


def grouped(rows):
    order = []
    buckets = {}
    for key, val in rows:
        if key not in buckets:
            order.append(key)
            buckets[key] = []
        buckets[key].append(val)
    return order, buckets


def changed_keys(got, expected):
    got_order, got_map = grouped(got)
    exp_order, exp_map = grouped(expected)
    seen = set()
    out = []
    for key in exp_order + got_order:
        if key in seen:
            continue
        seen.add(key)
        if got_map.get(key) != exp_map.get(key):
            out.append(key)
    return out


def format_rows(rows):
    return "".join("%s %s\n" % (key, val) for key, val in rows)


def missing_keys(got, expected):
    got_keys = set()
    for key, _val in got:
        got_keys.add(key)
    missing = []
    seen = set()
    for key, _val in expected:
        if key in seen:
            continue
        seen.add(key)
        if key not in got_keys:
            missing.append(key)
    return missing


def main(argv):
    bundle_dir = None
    fixture = None
    write = False
    i = 0
    while i < len(argv):
        arg = argv[i]
        if arg == "--write":
            write = True
        elif arg == "--bundle-dir" and i + 1 < len(argv):
            i += 1
            bundle_dir = argv[i]
        elif arg == "--fixture" and i + 1 < len(argv):
            i += 1
            fixture = argv[i]
        else:
            return 20
        i += 1
    if bundle_dir is None or fixture is None:
        return 20
    try:
        text = read_bundle(pathlib.Path(bundle_dir))
        rows = extract(text)
    except OSError:
        print("no se pudo leer el bundle", file=sys.stderr)
        return 20
    dest = pathlib.Path(fixture)
    if write:
        if not rows:
            print("el bundle no tiene claves", file=sys.stderr)
            return 20
        if dest.is_file():
            try:
                existing = load_fixture(dest)
            except OSError:
                print("no se pudo leer el fixture", file=sys.stderr)
                return 20
            missing = missing_keys(rows, existing)
            if missing:
                for key in missing:
                    print(key)
                return 10
        try:
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(format_rows(rows).encode("utf-8"))
        except OSError:
            print("no se pudo escribir el fixture", file=sys.stderr)
            return 20
        return 0
    try:
        expected = load_fixture(dest)
    except OSError:
        print("no se pudo leer el fixture", file=sys.stderr)
        return 20
    changed = changed_keys(rows, expected)
    if changed:
        for key in changed:
            print(key)
        return 10
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
