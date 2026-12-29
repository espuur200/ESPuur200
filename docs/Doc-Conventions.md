# Doc conventions

Written for anyone changing ESPuur200's documentation.

The documentation lives in this repository, under `docs/`, so that a change
to the code and the change to its documentation go in the same commit. The
project's website is made from the same files ([below](#the-website)).

## Where a page goes

Pages are sorted by who reads them, and then by what they are about:

| Folder | For | About |
|---|---|---|
| `user/` | people using the device or the simulator | what you can do and how |
| `user/devices/` | people using the device | one page per board: buying, flashing, keyboards, limits |
| `dev/` | people working on the project | building and testing, repository layout |
| `dev/software/` | developers | how the core, the apps and the server side work |
| `dev/hardware/` | developers | the port layer, one page per board, keyboards, the bench |
| `dev/decisions/` | developers | architecture decision records |
| `future/` | anyone | what is not built yet: roadmap, ideas, open questions |
| `private/` | the owner only | git-ignored: briefs, bring-up diaries, personal notes |

`Home.md`, [Inspiration](Inspiration.md) (what the project owes the HP 200LX,
and what is its own) and this page are in `docs/` itself. User pages say what
a thing does for its reader, and name the 200LX only where that helps someone
who knows it; developer pages name it wherever it is the reference.

The three target boards each have two pages: a user page in `user/devices/`
(`Device-*.md`) and a developer page in `dev/hardware/` (`Port-*.md`), each
linking to the other.

## Rules

- **One fact, one page.** Other pages link to it rather than repeat it. A
  user page says what something does and links to the developer page for how.
- **Pages describe what is there now.** How it got there belongs in a
  decision record (`dev/decisions/ADR-NNNN-*.md`) or in git history, not in
  dated paragraphs. Measurements stay, with the date they were taken.
- **What is not built yet goes in `future/`,** not in the page of the
  feature it would extend. When it is built, it moves to that page.
- **A README beside code documents that folder** (`server/hub/`,
  `third_party/*/`, `research/decmath/`). Pages link to
  it rather than copy it. `server/hub/README.md` is the contract between the
  device, the Hub and Hermes, and stays there.
- **When behaviour changes, update its pages in the same commit.**
- **English.** Japanese appears only as example text.

## Nothing personal

The repository and the website are public. No names, hostnames, addresses,
keys, account names or personal paths. Bench procedures use generic paths.
Facts that are only true of the owner's bench (whose card is in the board,
where their settings live) go in the git-ignored `CLAUDE.local.md` or
`docs/private/`. Tracked files never link to `docs/private/`.

## Names and links

The pages are read in two places, on GitHub and on the website, which puts
them all in one folder and names each after its file, so:

- **File names are unique across `docs/`,** in the form `Prefix-Words.md`
  (`User-`, `Device-`, `Dev-`, `Port-`, `ADR-NNNN-`, `Future-`). Use letters,
  digits and hyphens only (no dots or spaces). A page's name is its address
  on the website, so renaming one breaks links to it from elsewhere.
- **Each page starts with one `#` heading** (its title) and a line naming
  its readers.
- **Link with relative paths that end in `.md`,** such as
  `[Editor internals](dev/software/Dev-Editor.md#undo)`. They work when
  reading on GitHub, and the website's builder turns them into links between
  its pages. Links to source files are relative too
  (`../../../core/src/editor.c`); on the website they lead to the file on
  GitHub.
- **Images go in `docs/images/`,** with unique names, linked relatively.
- **`Home.md` is the front page and `_Sidebar.md` the list of pages.** Add
  every new page to it.
- `docs/private/` is never published.

## The website

`python3 tools/build_site.py OUT` makes the pages into a website: `Home.md`
is its front page, `_Sidebar.md` the list beside each page, and links to
source files lead to GitHub. `--demo build-web/site` adds the web demo
(`web/README.md`) in `demo/`. It stops at a link that leads nowhere. It needs
`markdown-it-py` (`python3-markdown-it` on Debian and Ubuntu); the page's
frame and style are in `tools/site/`.

`.github/workflows/site.yml` builds both on GitHub and publishes them on
GitHub Pages at each push to `main` that changes them, so what is pushed is
published.
