#!/usr/bin/env python3
"""Copy docs/ to the project's GitHub wiki (docs/Doc-Conventions.md).

  python3 tools/publish_wiki.py build OUT      # write the wiki's files into OUT, to look at
  python3 tools/publish_wiki.py publish        # clone the wiki, replace its pages, commit
  python3 tools/publish_wiki.py publish --push # the same, then push

The copy flattens docs/'s folders (page names are unique), drops each
page's first `#` heading (the wiki shows the page's name above it), turns
relative links to pages into wiki links and relative links to anything
else in the repository into links to the file on GitHub, and adds a
footer saying the pages are generated. docs/private/ is never copied, and
nothing is published while tools/check_docs.py finds a problem or docs/
has changes not committed.

The wiki is a git repository of its own. Each publish is one commit whose
message ends with a `Docs-Source:` line naming the commit of this
repository it came from. If the wiki has commits after the last such one
(pages edited on GitHub), publish refuses, as it would overwrite them:
bring those edits into docs/ first, then pass --overwrite. A wiki that has
never been published to (only the page GitHub makes when the wiki is
turned on) needs --overwrite once.

The repository and its wiki are found from the `origin` remote; --repo
OWNER/NAME, --ref BRANCH (default main, the branch that source links
point at) and publish's --wiki URL (an SSH remote, or a scratch repository
for a check) override them.
"""
import argparse
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
DOCS = ROOT / "docs"
sys.path.insert(0, str(ROOT / "tools"))
import check_docs  # noqa: E402

LINK = re.compile(r"(!?)\[((?:[^\]\\]|\\.)*)\]\(([^)\s]+)\)")
FENCE = re.compile(r"^\s*(```|~~~)")
MARK = "Docs-Source:"
FOOTER = (
    "Generated from the `docs/` folder of the repository; edit the pages "
    "there, as changes made here are overwritten by the next copy.\n"
)


def git(*args, cwd=ROOT, check=True):
    r = subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True)
    if check and r.returncode != 0:
        sys.exit(f"git {' '.join(args)}: {r.stderr.strip()}")
    return r.stdout.strip()


def repo_name(arg):
    if arg:
        return arg
    url = git("remote", "get-url", "origin")
    m = re.search(r"github\.com[:/]([^/]+/[^/]+?)(\.git)?/?$", url)
    if not m:
        sys.exit("origin is not a GitHub repository; give --repo OWNER/NAME")
    return m.group(1)


def is_private(path):
    try:
        return "private" in path.relative_to(DOCS).parts
    except ValueError:
        return False


def source_pages():
    return [p for p in sorted(DOCS.rglob("*.md")) if not is_private(p)]


def drop_title(text):
    """The page without its first `#` heading and the blank line after it."""
    lines = text.split("\n")
    for i, line in enumerate(lines):
        if line.startswith("# "):
            del lines[i]
            if i < len(lines) and not lines[i].strip():
                del lines[i]
            break
    return "\n".join(lines)


def outside_code(line, fn):
    """Replace each link that does not start inside a code span by fn(match)."""
    spans = [m.span() for m in re.finditer(r"`[^`]*`", line)]

    def one(m):
        if any(a <= m.start() < b for a, b in spans):
            return m.group(0)
        return fn(m)
    return LINK.sub(one, line)


class Copy:
    def __init__(self, repo, ref):
        self.repo, self.ref = repo, ref
        self.pages = {p.resolve(): p.stem for p in source_pages()}
        self.files = {}  # docs files that are not pages (images): source -> wiki path
        self.errors = []

    def target(self, page, m):
        bang, text, target = m.group(1), m.group(2), m.group(3)
        if re.match(r"[a-z]+:", target) or target.startswith("#"):
            return m.group(0)
        path, _, frag = target.partition("#")
        dest = (page.parent / path).resolve()
        if is_private(dest):
            self.errors.append(f"{page.relative_to(ROOT)}: links to docs/private: {target}")
            return m.group(0)
        frag = f"#{frag}" if frag else ""
        if dest in self.pages:
            new = self.pages[dest] + frag
        elif dest.is_relative_to(DOCS) and dest.is_file():
            rel = dest.relative_to(DOCS).as_posix()
            self.files[dest] = rel
            new = rel
        elif dest.is_relative_to(ROOT) and dest.exists():
            kind = "tree" if dest.is_dir() else "blob"
            rel = dest.relative_to(ROOT).as_posix()
            new = f"https://github.com/{self.repo}/{kind}/{self.ref}/{rel}{frag}"
        else:
            self.errors.append(f"{page.relative_to(ROOT)}: no such file: {target}")
            return m.group(0)
        return f"{bang}[{text}]({new})"

    def page(self, page):
        out, fenced = [], False
        for line in drop_title(page.read_text(encoding="utf-8")).split("\n"):
            if FENCE.match(line):
                fenced = not fenced
            if fenced or FENCE.match(line):
                out.append(line)
                continue
            out.append(outside_code(line, lambda m: self.target(page, m)))
        return "\n".join(out)

    def write(self, out):
        for src, name in self.pages.items():
            (out / f"{name}.md").write_text(self.page(pathlib.Path(src)), encoding="utf-8")
        for src, rel in self.files.items():
            dest = out / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src, dest)
        (out / "_Footer.md").write_text(FOOTER, encoding="utf-8")
        self.check(out)

    def check(self, out):
        """Every wiki link in the copy leads to a page, and its anchor to a heading."""
        names = set(self.pages.values())
        for f in sorted(out.glob("*.md")):
            for m in LINK.finditer(check_docs.prose(f.read_text(encoding="utf-8"))):
                target = m.group(3)
                if re.match(r"[a-z]+:", target):
                    continue
                name, _, frag = target.partition("#")
                if not name:
                    continue
                if name in names:
                    if frag and frag not in check_docs.anchors(out / f"{name}.md"):
                        self.errors.append(f"wiki {f.name}: no heading for #{frag} in {name}")
                elif not (out / name).is_file():
                    self.errors.append(f"wiki {f.name}: no page or file {target}")


def build(args, out):
    copy = Copy(repo_name(args.repo), args.ref)
    copy.write(out)
    for e in copy.errors:
        print(e)
    if copy.errors:
        sys.exit(f"{len(copy.errors)} problems; nothing published")
    return len(copy.pages)


def foreign_commits(wiki):
    """Commits in the wiki after the last one this tool made."""
    log = git("log", "--format=%H%x00%B%x01", cwd=wiki, check=False)
    foreign = []
    for entry in filter(None, (e.strip() for e in log.split("\x01"))):
        sha, _, body = entry.partition("\x00")
        if MARK in body:
            return foreign, True
        foreign.append(sha[:10])
    return foreign, False


def publish(args):
    if subprocess.run([sys.executable, str(ROOT / "tools" / "check_docs.py")]).returncode:
        sys.exit("tools/check_docs.py found problems; nothing published")
    if git("status", "--porcelain", "--", "docs", "tools/publish_wiki.py"):
        sys.exit("docs/ has changes not committed; commit them first")
    head = git("rev-parse", "HEAD")
    repo = repo_name(args.repo)
    with tempfile.TemporaryDirectory(prefix="esp200-wiki-") as tmp:
        wiki = pathlib.Path(tmp) / "wiki"
        url = args.wiki or f"https://github.com/{repo}.wiki.git"
        r = subprocess.run(["git", "clone", "-q", url, str(wiki)],
                           capture_output=True, text=True)
        if r.returncode:
            sys.exit("could not clone the wiki (turn it on and make its first page on GitHub): "
                     + r.stderr.strip())
        foreign, ours = foreign_commits(wiki)
        if foreign and not args.overwrite:
            what = "commits made outside this tool" if ours else "a history this tool never wrote"
            sys.exit(f"the wiki has {what} ({', '.join(foreign)}); bring their changes into "
                     "docs/ and pass --overwrite")
        for p in wiki.iterdir():
            if p.name != ".git":
                shutil.rmtree(p) if p.is_dir() else p.unlink()
        n = build(args, wiki)
        git("add", "-A", cwd=wiki)
        if not git("status", "--porcelain", cwd=wiki):
            print(f"{n} pages; the wiki is already up to date")
            return
        git("commit", "-q", "-m", f"Copy of docs/ at {head[:10]}\n\n{MARK} {head}", cwd=wiki)
        print(git("show", "--stat", "--format=%s", "HEAD", cwd=wiki))
        if args.push:
            git("push", "-q", "origin", "HEAD", cwd=wiki)
            print(f"{n} pages pushed to {url}")
        else:
            print(f"{n} pages committed in a temporary clone, not pushed (add --push)")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--repo", help="OWNER/NAME on GitHub (default: from origin)")
    ap.add_argument("--ref", default="main", help="branch or commit that source links point at")
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build", help="write the wiki's files into a new folder")
    b.add_argument("out", type=pathlib.Path)
    p = sub.add_parser("publish", help="replace the wiki's pages and commit")
    p.add_argument("--wiki", help="the wiki's git URL (default: OWNER/NAME.wiki.git on GitHub)")
    p.add_argument("--push", action="store_true", help="push the commit")
    p.add_argument("--overwrite", action="store_true",
                   help="replace the wiki even though it has commits made elsewhere")
    args = ap.parse_args()
    if args.cmd == "build":
        if args.out.exists() and any(args.out.iterdir()):
            sys.exit(f"{args.out} is not empty")
        args.out.mkdir(parents=True, exist_ok=True)
        print(f"{build(args, args.out)} pages written to {args.out}")
    else:
        publish(args)


if __name__ == "__main__":
    main()
