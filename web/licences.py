#!/usr/bin/env python3
"""Make the demo's licences page: web/licences.html with the texts put in.

  python3 web/licences.py --emscripten DIR [--no-dictionary] OUT

`{{FILE}}` or `{{FILE|Title}}` on a line of its own becomes the text of
FILE, a path in the repository or, after `emscripten/`, in Emscripten's
folder; `#first comment` takes only a C file's first comment. The texts
are read here at every build, so that they are always those of the code
built in; a missing one stops the build. The part between the
`dictionary` comments goes when the site has no dictionary.
"""
import argparse
import html
import pathlib
import re
import sys

WEB = pathlib.Path(__file__).resolve().parent


def text_of(name, emscripten):
    name, _, part = name.partition("#")
    if name.startswith("emscripten/"):
        path = emscripten / name.removeprefix("emscripten/")
    else:
        path = WEB.parent / name
    if not path.is_file():
        sys.exit(f"licences.py: no {path}, whose text the page must carry")
    data = path.read_bytes()
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        text = data.decode("euc-jp")  # Shinonome's
    if part == "first comment":
        m = re.match(r"\s*/\*(.*?)\*/", text, re.S)
        if not m or "Copyright" not in m[1]:
            sys.exit(f"licences.py: {path} does not start with its licence")
        text = re.sub(r"^ ?\* ?", "", m[1], flags=re.M)
    elif part:
        sys.exit(f"licences.py: what is #{part}?")
    return text.replace("\r\n", "\n").strip("\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--emscripten", type=pathlib.Path, required=True)
    ap.add_argument("--no-dictionary", action="store_true")
    ap.add_argument("out", type=pathlib.Path)
    a = ap.parse_args()
    page = (WEB / "licences.html").read_text("utf-8")
    if a.no_dictionary:
        page = re.sub(r"<!-- dictionary -->.*?<!-- /dictionary -->\n", "", page, flags=re.S)
    page = re.sub(r"<!-- /?dictionary -->\n", "", page)

    def put(m):
        name, _, title = m[1].partition("|")
        body = html.escape(text_of(name, a.emscripten), quote=False)
        return (f"<details><summary>{html.escape(title or 'The licence')}</summary>\n"
                f"<pre>{body}</pre></details>")

    page = re.sub(r"^\{\{(.+)\}\}$", put, page, flags=re.M)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text(page, "utf-8")


if __name__ == "__main__":
    main()
