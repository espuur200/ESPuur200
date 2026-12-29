#!/usr/bin/env python3
"""Make the firmware files people download from the boards' builds.

  python3 tools/package_firmware.py board cores3 --fonts build/fonts.bin OUT
  python3 tools/package_firmware.py finish --dictionary build/dict.bin OUT

`board` takes one board's build (port/BOARD/build, or --build DIR) and
writes into OUT:

  espuur200-BOARD-full.bin     everything, for offset 0: the bootloader, the
                               partition table, the firmware and the smoothed
                               fonts. What lies between is blank, so writing
                               it empties the settings and the pairings too.
  espuur200-BOARD-update.bin   the firmware alone, for its own offset
                               (0x10000), which leaves the rest as it was
  espuur200-BOARD-repair.bin   the full file up to the end of the firmware, for
                               offset 0: it mends a board whose update was
                               written at a wrong address and stops before the
                               settings (the pairings are emptied)
  BOARD.licences.json          the licences of what is linked into it

`finish`, once every board is in OUT, joins the licences into
espuur200-licences.txt, makes espuur200-dictionary.zip (.esp200/dict.bin as
the card takes it, with the Mozc notices that must go with it) and writes
SHA256SUMS. With --version it stops if a firmware carries another one.

.github/workflows/firmware.yml runs both (docs/dev/Dev-Building-and-Testing.md).
Python's standard library only.
"""
import argparse
import hashlib
import json
import os
import pathlib
import re
import struct
import sys
import zipfile
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
BOARDS = ("cores3", "tab5", "crowpanel579")
APP_OFFSET = 0x10000  # what the user's page says, for every board
LICENCE = re.compile(r"(LICEN[CS]E|COPYING|NOTICE)", re.I)
NOT_BUILT = {"LwipMibCompiler", "test", "tests", "test_apps", "host_test", "examples", "docs", "build"}
# In ESP-IDF, licences that are not in a file named like one.
IDF_TEXTS = [
    ("docs/en/COPYRIGHT.rst", "ESP-IDF: copyrights and licences of its parts"),
    ("components/wpa_supplicant/README", "wpa_supplicant"),
    ("components/fatfs/src/ff.h#first comment", "FatFs"),
]
# This repository's, for what is compiled into the core.
OWN_TEXTS = [
    ("LICENSE", "ESPuur200"),
    ("third_party/shinonome/LICENSE.upstream", "Shinonome font"),
    ("third_party/mplus/LICENSE_E", "M+ font"),
    ("third_party/misaki/misaki.txt", "Misaki font"),
    ("third_party/miniz/LICENSE", "miniz"),
    ("third_party/opus/COPYING", "Opus"),
    ("third_party/libssh2/COPYING", "libssh2"),
    ("third_party/noto/LICENSE", "Noto Sans Mono CJK JP (the smoothed fonts are made from it)"),
]


def stop(text):
    sys.exit(f"package_firmware.py: {text}")


def partitions(table):
    """{name: (offset, size)} from a partition-table.bin."""
    out = {}
    for i in range(0, len(table), 32):
        magic, _, _, offset, size, name = struct.unpack_from("<HBBII16s", table, i)
        if magic != 0x50AA:
            break
        out[name.rstrip(b"\0").decode()] = (offset, size)
    return out


def version_of(app):
    """The version in the firmware's description (esp_app_desc_t)."""
    magic, = struct.unpack_from("<I", app, 0x20)
    if app[0] != 0xE9 or magic != 0xABCD5432:
        stop("the firmware has no description where ESP-IDF puts it")
    return app[0x30:0x50].split(b"\0")[0].decode()


def read_text(name):
    path, _, part = str(name).partition("#")
    data = pathlib.Path(path).read_bytes()
    for encoding in ("utf-8", "euc-jp", "latin-1"):  # Shinonome's is EUC-JP
        try:
            text = data.decode(encoding)
            break
        except UnicodeDecodeError:
            pass
    if part == "first comment":
        text = re.match(r"\s*/\*(.*?)\*/", text, re.S)[1]
    return text.replace("\r\n", "\n").strip("\n")


def licences(build):
    """[(title, text)] for what is linked into the build."""
    about = json.loads((build / "project_description.json").read_text("utf-8"))
    idf = pathlib.Path(about["idf_path"])
    linked = set(re.findall(r"([\w+.-]+\.a)\(", (build / "esp200.map").read_text("utf-8", "replace")))
    out = []
    for name, title in OWN_TEXTS:
        out.append((title, read_text(ROOT / name)))
    out.append(("ESP-IDF", read_text(idf / "LICENSE")))
    for name, title in IDF_TEXTS:
        out.append((title, read_text(idf / name)))
    chip = about["target"]
    for name, info in sorted(about["build_component_info"].items()):
        top = pathlib.Path(info["dir"])
        if pathlib.Path(info.get("file") or "").name not in linked or \
                top in (ROOT / "port/components/opus", ROOT / "port/components/libssh2"):
            continue
        for here, dirs, files in os.walk(top):
            # Bluetooth's libraries for the other chips are not linked.
            dirs[:] = sorted(d for d in dirs if d not in NOT_BUILT and not d.startswith(".") and not (
                d.startswith("lib_esp32") and
                d != ("lib_esp32c3_family" if chip == "esp32s3" else f"lib_{chip}")))
            for f in sorted(files):
                if LICENCE.search(f) and not f.endswith((".c", ".h", ".py")):
                    path = pathlib.Path(here) / f
                    out.append((f"{name}: {path.relative_to(top).as_posix()}", read_text(path)))
    return out


def board(a):
    build = a.build or ROOT / "port" / a.board / "build"
    pieces = []
    for line in (build / "flash_args").read_text().splitlines():
        m = re.fullmatch(r"(0x[0-9a-f]+) (\S+)", line.strip())
        if m:
            pieces.append((int(m[1], 16), (build / m[2]).read_bytes(), m[2]))
    app = next((d for o, d, n in pieces if n == "esp200.bin" and o == APP_OFFSET), None)
    table = next((d for _, d, n in pieces if n.endswith("partition-table.bin")), None)
    if app is None or table is None:
        stop(f"{build}/flash_args is not as expected")
    parts = partitions(table)
    if parts["factory"][0] != APP_OFFSET or len(app) > parts["factory"][1]:
        stop("the firmware does not fit its partition")
    fonts = a.fonts.read_bytes()
    if fonts[:4] != b"E2SF" or zlib.crc32(fonts[32:]) != struct.unpack_from("<I", fonts, 12)[0]:
        stop(f"{a.fonts} is not a whole fonts file (tools/make_fonts.py)")
    if len(fonts) > parts["fonts"][1]:
        stop(f"{a.fonts} is {len(fonts)} bytes; the board has room for {parts['fonts'][1]}")
    # Flash is erased in sectors of 4 KB, so the last one counts whole.
    app_end = -(-(APP_OFFSET + len(app)) // 4096) * 4096
    if any(APP_OFFSET < offset < app_end for offset, _ in parts.values()):
        stop("the repair file would reach what comes after the firmware")
    pieces.append((parts["fonts"][0], fonts, "fonts"))
    full, end = bytearray(), 0
    for offset, data, name in sorted(pieces):
        if offset < end:
            stop(f"{name} overlaps what is before it")
        full += b"\xff" * (offset - end) + data
        end = offset + len(data)
    a.out.mkdir(parents=True, exist_ok=True)
    (a.out / f"espuur200-{a.board}-full.bin").write_bytes(full)
    (a.out / f"espuur200-{a.board}-update.bin").write_bytes(app)
    (a.out / f"espuur200-{a.board}-repair.bin").write_bytes(full[:APP_OFFSET + len(app)])
    (a.out / f"{a.board}.licences.json").write_text(json.dumps(licences(build)), "utf-8")
    print(f"{a.board}: version {version_of(app)}, full {len(full)} bytes, update {len(app)} bytes "
          f"({len(app) * 100 // parts['factory'][1]}% of its partition)")


def finish(a):
    for b in BOARDS:
        app = (a.out / f"espuur200-{b}-update.bin").read_bytes()
        if a.version and version_of(app) != a.version:
            stop(f"{b}'s firmware says version {version_of(app)}, not {a.version}")
    texts = {}  # text: [titles], as many parts share one
    for b in BOARDS:
        path = a.out / f"{b}.licences.json"
        for title, text in json.loads(path.read_text("utf-8")):
            titles = texts.setdefault(text, [])
            if title not in titles:
                titles.append(title)
    with open(a.out / "espuur200-licences.txt", "w", encoding="utf-8") as f:
        f.write("The ESPuur200 Firmware is the project's own code together with the free\n"
                "software and fonts below. Each one's licence is here in full, as its authors\n"
                "wrote it. The dictionary's are in espuur200-dictionary.zip.\n")
        for text, titles in texts.items():
            f.write("\n" + "=" * 76 + "\n" + "\n".join(titles) + "\n" + "=" * 76 + "\n\n" + text + "\n")
    data = a.dictionary.read_bytes()
    if data[:4] != b"E2DC":
        stop(f"{a.dictionary} is not a dictionary made by tools/mkdict.py")
    mozc = ROOT / "third_party" / "mozc"
    with zipfile.ZipFile(a.out / "espuur200-dictionary.zip", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(".esp200/dict.bin", data)
        z.write(mozc / "LICENSE", ".esp200/dict-LICENSE.txt")
        z.write(mozc / "DICTIONARY_README.txt", ".esp200/dict-README.txt")
    for b in BOARDS:
        (a.out / f"{b}.licences.json").unlink()
    names = sorted(p.name for p in a.out.glob("espuur200-*"))
    (a.out / "SHA256SUMS").write_text("".join(
        f"{hashlib.sha256((a.out / n).read_bytes()).hexdigest()}  {n}\n" for n in names))
    print("\n".join(names))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("board", help="one board's files")
    b.add_argument("board", choices=BOARDS)
    b.add_argument("--build", type=pathlib.Path, help="its build folder (default port/BOARD/build)")
    b.add_argument("--fonts", type=pathlib.Path, required=True, help="the smoothed fonts for it")
    f = sub.add_parser("finish", help="the licences, the dictionary and the checksums")
    f.add_argument("--dictionary", type=pathlib.Path, required=True)
    f.add_argument("--version", help="the version every firmware must carry")
    for p in (b, f):
        p.add_argument("out", type=pathlib.Path)
    a = ap.parse_args()
    board(a) if a.cmd == "board" else finish(a)


if __name__ == "__main__":
    main()
