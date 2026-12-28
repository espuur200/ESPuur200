#!/usr/bin/env python3
"""Build the project's website: docs/ as web pages, and the web demo.

  python3 tools/build_site.py OUT                   # the documentation only
  python3 tools/build_site.py --demo build-web/site OUT

Each page of docs/ (docs/private/ never) becomes OUT/NAME.html, Home.md the
front page, and _Sidebar.md the list of pages beside each. Links between
pages lead to the pages, and links to other files in the repository to the
file on GitHub. With --demo, the files of the built demo (web/README.md) go
into OUT/demo. OUT is emptied first if this tool made it, and refused if it
holds anything else. Stops if a link leads nowhere.

It needs markdown-it-py (Debian and Ubuntu: python3-markdown-it).
"""
import argparse
import hashlib
import html
import pathlib
import re
import shutil
import sys

from markdown_it import MarkdownIt

ROOT = pathlib.Path(__file__).resolve().parent.parent
DOCS = ROOT / "docs"
SITE = pathlib.Path(__file__).resolve().parent / "site"
sys.path.insert(0, str(ROOT / "tools"))
import check_docs  # noqa: E402

MARK = ".esp200-site"  # in a folder this tool made
# The demo's files by name: a test page left in its folder stays out.
DEMO = ["index.html", "licences.html", "style.css", "app.js", "keyboard.js",
        "espuur200.mjs", "espuur200.wasm", "dict.bin.gz"]
HERO = """<div class="try">
<img src="images/readme-editor.png" width="794" height="{height}" alt="The ESPuur200's editor with a note open: headings, a task list, a link to another note and the key bar">
{go}</div>
"""
GO = """<a class="go" href="demo/">Try it in your browser</a>
<p>The real program, on a computer, a tablet or a phone. Nothing to install, and nothing you type leaves the page. The Japanese dictionary is a 13 MB download.</p>
"""


class Site:
    def __init__(self, repo, ref, out, demo):
        self.repo, self.ref, self.out, self.demo = repo, ref, out, demo
        self.md = MarkdownIt("commonmark").enable(["table", "strikethrough"])
        self.names = {}
        for p in check_docs.pages():
            if p.is_relative_to(DOCS) and not p.name.startswith("_"):
                self.names[p.resolve()] = "index.html" if p.name == "Home.md" else f"{p.stem}.html"
        self.errors = []
        self.images = set()

    def address(self, page, target):
        """Where a link in `page` leads on the site."""
        if re.match(r"[a-z]+:", target) or target.startswith("#"):
            return target
        path, _, frag = target.partition("#")
        dest = (page.parent / path).resolve()
        frag = f"#{frag}" if frag else ""
        if dest in self.names:
            name = self.names[dest]
            return ("./" if name == "index.html" else name) + frag
        if not dest.is_relative_to(ROOT) or not dest.exists() or \
                dest.is_relative_to(DOCS / "private"):
            self.errors.append(f"{page.relative_to(ROOT)}: no such file: {target}")
            return target
        if dest.is_relative_to(DOCS / "images"):
            self.images.add(dest)
            return f"images/{dest.name}"
        kind = "tree" if dest.is_dir() else "blob"
        return f"https://github.com/{self.repo}/{kind}/{self.ref}/{dest.relative_to(ROOT).as_posix()}{frag}"

    def render(self, page):
        """The page's HTML and its title."""
        tokens = self.md.parse(page.read_text(encoding="utf-8"))
        seen, title = {}, None
        for i, t in enumerate(tokens):
            if t.type == "heading_open":
                # GitHub's anchors, which the links between pages use.
                source = tokens[i + 1].content
                slug = check_docs.slug(re.sub(r"`", "", re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", source)))
                n = seen.get(slug, 0)
                seen[slug] = n + 1
                t.attrSet("id", slug if n == 0 else f"{slug}-{n}")
                if t.tag == "h1" and title is None:
                    title = "".join(c.content for c in tokens[i + 1].children)
            for c in t.children or []:
                for attr in ("href", "src"):
                    if c.attrGet(attr) is not None:
                        c.attrSet(attr, self.address(page, c.attrGet(attr)))
        body = self.md.renderer.render(tokens, self.md.options, {})
        body = body.replace("<table>", '<div class="table"><table>').replace("</table>", "</table></div>")
        body = re.sub(r'<(h[234]) id="([^"]+)">(.*?)</\1>',
                      r'<\1 id="\2">\3<a class="at" href="#\2" aria-label="Link to this section">#</a></\1>', body)
        return body, title or page.stem

    def write(self, name, title, content, source, sidebar, base=""):
        page = (SITE / "page.html").read_text("utf-8")
        text = re.search(r"<p>((?!<strong>|Written for).*?)</p>", content, re.S)
        about = re.sub(r"\s+", " ", re.sub(r"<[^>]+>", "", text[1])).strip() if text else ""
        values = {
            "TITLE": html.escape(title if name == "index.html" else f"{title} - ESPuur200"),
            "DESCRIPTION": html.escape(html.unescape(about)[:200]),
            "BASE": base or "./", "VERSION": self.version, "REPO": self.repo,
            "DEMO_LINK": f'<a href="{base}demo/">Try it</a>' if self.demo else "",
            "SIDEBAR": sidebar, "CONTENT": content, "SOURCE": source,
            "LICENCES": f'<a href="https://github.com/{self.repo}#licence">Licences</a>.',
        }
        (self.out / name).write_text(
            re.sub(r"@([A-Z_]+)@", lambda m: values[m[1]], page), "utf-8")

    def build(self):
        css = (SITE / "site.css").read_bytes()
        self.version = hashlib.sha256(css).hexdigest()[:10]
        (self.out / "site.css").write_bytes(css)
        side, _ = self.render(DOCS / "_Sidebar.md")
        for page, name in self.names.items():
            page = pathlib.Path(page)
            body, title = self.render(page)
            here = "./" if name == "index.html" else name
            sidebar = side.replace(f'<a href="{here}">', f'<a href="{here}" aria-current="page">')
            if name == "index.html":
                image = DOCS / "images/readme-editor.png"
                self.images.add(image)
                height = int.from_bytes(image.read_bytes()[20:24], "big") * 794 // \
                    int.from_bytes(image.read_bytes()[16:20], "big")
                hero = HERO.format(go=GO if self.demo else "", height=height)
                lead = body.split("</p>\n", 2)  # after the question and its answer
                body = "</p>\n".join(lead[:2]) + "</p>\n" + hero + lead[2]
            rel = page.relative_to(ROOT).as_posix()
            source = f'<a href="https://github.com/{self.repo}/blob/{self.ref}/{rel}">This page\'s source</a>.'
            self.write(name, title, body, source, sidebar)
        # Shown at any address there is no page for, so with whole addresses.
        base = f"/{self.repo.split('/')[1]}/"
        self.write("404.html", "No such page", f"<h1>No such page</h1>\n<p>It may have moved: "
                   f'the <a href="{base}">front page</a> has them all.</p>', "",
                   re.sub(r'href="(?!https?:)(?:\./)?', f'href="{base}', side), base)
        (self.out / "images").mkdir()
        for image in self.images:
            shutil.copyfile(image, self.out / "images" / image.name)
        if self.demo:
            (self.out / "demo").mkdir()
            for f in DEMO:
                if (self.demo / f).is_file():
                    shutil.copyfile(self.demo / f, self.out / "demo" / f)
                else:
                    self.errors.append(f"the demo has no {f}")
        self.check()

    def check(self):
        """Every link inside the site leads to a file, and to a heading there."""
        ids = {f.name: set(re.findall(r'\bid="([^"]+)"', f.read_text("utf-8")))
               for f in self.out.glob("*.html")}
        for f in sorted(self.out.glob("*.html")):
            if f.name == "404.html":
                continue
            for target in re.findall(r'\b(?:href|src)="([^"]*)"', f.read_text("utf-8")):
                if re.match(r"[a-z]+:", target):
                    continue
                path, _, frag = html.unescape(target).partition("#")
                path = path.partition("?")[0]
                dest = self.out / path if path else f
                if dest.is_dir():
                    dest = dest / "index.html"
                if not dest.is_file():
                    self.errors.append(f"{f.name}: leads nowhere: {target}")
                elif frag and dest.name in ids and frag not in ids[dest.name]:
                    self.errors.append(f"{f.name}: no heading for {target}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--repo", default="espuur200/ESPuur200", help="OWNER/NAME on GitHub")
    ap.add_argument("--ref", default="main", help="branch or commit that source links point at")
    ap.add_argument("--demo", type=pathlib.Path, help="the built demo's folder (build-web/site)")
    ap.add_argument("out", type=pathlib.Path)
    a = ap.parse_args()
    if a.out.exists() and any(a.out.iterdir()):
        if not (a.out / MARK).is_file():
            sys.exit(f"{a.out} holds something else; give a new or empty folder")
        for p in a.out.iterdir():
            shutil.rmtree(p) if p.is_dir() else p.unlink()
    a.out.mkdir(parents=True, exist_ok=True)
    (a.out / MARK).touch()
    site = Site(a.repo, a.ref, a.out, a.demo)
    site.build()
    for e in site.errors:
        print(e)
    if site.errors:
        sys.exit(f"{len(site.errors)} problems")
    print(f"{len(site.names)} pages{' and the demo' if a.demo else ''} in {a.out}")


if __name__ == "__main__":
    main()
