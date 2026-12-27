#!/usr/bin/env python3
"""Make the README's pictures (docs/images/readme-*.png) from the simulator.

  python3 tools/readme_images.py                # all but the text completion
  python3 tools/readme_images.py --completion   # only that one: a paid request

It writes a few sample notes into a temporary folder and captures each screen
there with the simulator's --screenshot, with no settings file, so nothing of
yours is read or shown and no request is made. The text completion is the
exception: it asks the model for real, with the API key (and E200_MODEL) from
the settings file and only the sample note as text. The key goes to the
simulator in its environment and is written nowhere. The model's words differ
each time, so look at the picture before keeping it. The pictures are the screens'
pixels, doubled, in a thin grey frame. Needs Pillow, and the conversion
dictionary (tools/fetch_mozc.py, then a build) for the Japanese input.
"""
import argparse
import os
import pathlib
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageOps

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "docs" / "images"
SCALE, FRAME, GREY = 2, 2, (150, 150, 150)

NOTES = {
    "Cabin.md": """# Cabin weekend

Leaving Friday after work, back on Sunday night. **No laptops this time**: the only keyboard that comes along is the one in my pocket.

## Before we go

- [x] Book the cabin
- [x] Ask Sam to feed the cat
- [ ] Pick up firewood and coffee
- [ ] Read through chapter two of the [[Novel]]

""",
    "Novel.md": """# The Night Ferry

## Chapter three

The ferry left an hour late. Clara found a seat by the window, wiped the glass with her sleeve and watched the harbor lights grow small. Nobody on board knew her name.

""",
    "Diary.md": "# 日記\n\n駅前の古い喫茶店で、\n一時間ほど本を読んだ。\n\n",
    "Ideas.md": "# Ideas\n\nA short story that starts on a bridge.\n",
    "Packing.md": "# Packing\n\n- [ ] Gloves\n- [ ] Tea\n",
    "recipes/Soup.md": "# Soup\n\nLeeks, potatoes, stock.\n",
}
# name, panel, keys, note
SHOTS = (
    ("editor", "792x272", "Ctrl+End", "Cabin.md"),
    ("completion", "792x272", 'Ctrl+End "She opened her notebook and" Wait', "Novel.md"),
    ("japanese", "320x240", 'Ctrl+End Kana "ashitamoikitai" Space Space Up', "Diary.md"),
    ("launcher", "320x240", "Apps", "Cabin.md"),
    ("plot", "320x240", 'App3 Ctrl+S "Y=X^3/2-2*X" Enter F10 F10 F4', "Cabin.md"),
    ("filer", "320x240", "App4", "Cabin.md"),
)


def completion_settings(path):
    """The API key and the model, from the environment or a settings file."""
    found = {}
    if path.exists():
        for line in path.read_text(encoding="utf-8").splitlines():
            name, eq, value = line.partition("=")
            if eq and name.strip() in ("OPENROUTER_API_KEY", "E200_MODEL"):
                found[name.strip()] = value.strip().strip("\"'")
    key = os.environ.get("OPENROUTER_API_KEY") or found.get("OPENROUTER_API_KEY")
    if not key:
        sys.exit(f"--completion needs OPENROUTER_API_KEY, in the environment or in {path}")
    return key, found.get("E200_MODEL")


def vault(folder):
    """The sample notes, all with one date, for Filer."""
    when = time.mktime((2026, 12, 20, 9, 12, 0, 0, 0, -1))
    for name, text in NOTES.items():
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        os.utime(path, (when, when))
    os.utime(folder / "recipes", (when, when))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--sim", default=ROOT / "build" / "esp200-sim", type=pathlib.Path)
    ap.add_argument("--completion", action="store_true",
                    help="make only the text completion's picture (a real, paid request)")
    ap.add_argument("--config", type=pathlib.Path,
                    default=pathlib.Path.home() / ".config" / "esp200" / "settings.env",
                    help="settings file with the API key, for --completion")
    args = ap.parse_args()
    sim = args.sim.resolve()
    if not (sim.parent / "dict.bin").exists():
        sys.exit(f"no dict.bin beside {sim}: Japanese input would give kana only")
    key, model = completion_settings(args.config) if args.completion else (None, None)
    OUT.mkdir(exist_ok=True)
    for name, panel, keys, note in SHOTS:
        if (name == "completion") != args.completion:
            continue
        with tempfile.TemporaryDirectory() as tmp:      # the keys act for real: afresh each time
            tmp = pathlib.Path(tmp)
            vault(tmp / "vault")
            env = {k: v for k, v in os.environ.items()
                   if k != "OPENROUTER_API_KEY" and not k.startswith("E200_")}
            env["HOME"] = str(tmp)
            config = ["--no-config"]
            if args.completion:
                env["OPENROUTER_API_KEY"] = key
                (tmp / "settings.env").write_text(f"E200_MODEL={model}\n" if model else "")
                (tmp / "settings.env").chmod(0o600)     # or the simulator warns
                config = ["--config", tmp / "settings.env"]
            subprocess.run([sim, *config, "--no-learn", "--no-session", "--display", panel,
                            "--dict", sim.parent / "dict.bin", "--root", tmp / "vault",
                            "--keys", keys, "--screenshot", tmp / "shot.png", note],
                           cwd=tmp / "vault", env=env, check=True)
            shot = Image.open(tmp / "shot.png").convert("RGB")
        shot = shot.resize((shot.width * SCALE, shot.height * SCALE), Image.NEAREST)
        path = OUT / f"readme-{name}.png"
        ImageOps.expand(shot, FRAME, GREY).quantize(16).save(path, optimize=True)
        print(path.relative_to(ROOT), path.stat().st_size, "bytes")


if __name__ == "__main__":
    main()
