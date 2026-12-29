#!/usr/bin/env python3
"""Check the documentation's links and layout (docs/Doc-Conventions.md).

  python3 tools/check_docs.py          # from anywhere in the repository

Checks every Markdown file under docs/ (except docs/private/) and README.md:
relative links lead to a file that exists, a #anchor to a heading in it,
page names under docs/ are unique (the website flattens folders), and every
page under docs/ is in docs/_Sidebar.md. Links inside code are skipped.
Exits 1 if anything is wrong.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
DOCS = ROOT / "docs"
LINK = re.compile(r"(?<!!)\[[^\]]*\]\(([^)\s]+)\)|!\[[^\]]*\]\(([^)\s]+)\)")
FENCE = re.compile(r"^(```|~~~)")


def prose(text):
    """The text with fenced blocks and code spans blanked out."""
    out, fenced = [], False
    for line in text.split("\n"):
        if FENCE.match(line.strip()):
            fenced = not fenced
            out.append("")
            continue
        out.append("" if fenced else re.sub(r"`[^`]*`", "``", line))
    return "\n".join(out)


def slug(heading):
    """GitHub's anchor for a heading."""
    s = heading.strip().lower()
    s = re.sub(r"[^\w\- ]", "", s)
    return s.replace(" ", "-")


def anchors(path):
    found, counts = set(), {}
    for line in prose(path.read_text(encoding="utf-8")).split("\n"):
        m = re.match(r"#{1,6}\s+(.*)", line)
        if not m:
            continue
        base = slug(m.group(1))
        n = counts.get(base, 0)
        counts[base] = n + 1
        found.add(base if n == 0 else f"{base}-{n}")
    return found


def pages():
    files = [p for p in DOCS.rglob("*.md") if "private" not in p.relative_to(DOCS).parts]
    return sorted(files) + [ROOT / "README.md"]


def main():
    errors = []
    cache = {}
    for page in pages():
        rel = page.relative_to(ROOT)
        for m in LINK.finditer(prose(page.read_text(encoding="utf-8"))):
            target = m.group(1) or m.group(2)
            if re.match(r"[a-z]+:", target):  # http:, mailto: and the like
                continue
            path, _, frag = target.partition("#")
            dest = (page.parent / path).resolve() if path else page
            if not dest.exists():
                errors.append(f"{rel}: no such file: {target}")
                continue
            if "private" in dest.relative_to(ROOT).parts:
                errors.append(f"{rel}: links to docs/private: {target}")
            if frag and dest.suffix == ".md":
                if dest not in cache:
                    cache[dest] = anchors(dest)
                if frag not in cache[dest]:
                    errors.append(f"{rel}: no heading for #{frag} in {dest.relative_to(ROOT)}")

    names = {}
    for page in pages()[:-1]:
        names.setdefault(page.name, []).append(page.relative_to(ROOT))
    for name, where in names.items():
        if len(where) > 1:
            errors.append(f"page name {name} used more than once: {', '.join(map(str, where))}")

    sidebar = (DOCS / "_Sidebar.md").read_text(encoding="utf-8")
    listed = {(DOCS / t).resolve() for t in re.findall(r"\]\(([^)#]+)\)", sidebar)}
    for page in pages()[:-1]:
        if page.name.startswith("_") or page.name.startswith("ADR-"):
            continue  # the sidebar itself; decision records are listed in Decisions.md
        if not re.fullmatch(r"[A-Z][A-Za-z0-9]*(-[A-Za-z0-9]+)*\.md", page.name):
            continue  # the old documents, still to be split
        if page.resolve() not in listed:
            errors.append(f"not in the sidebar: {page.relative_to(ROOT)}")

    for e in errors:
        print(e)
    print(f"{len(pages())} pages, {len(errors)} problems")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
