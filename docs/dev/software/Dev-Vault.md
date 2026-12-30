# Vault internals

Written for people working on ESPuur200's code or hardware.

## Markdown

Markdown is edited as source. Nothing is hidden: the editor only changes how
characters are drawn, so the cursor always sits on real text. Headings and
`**bold**` are drawn bold, emphasis and link text are underlined, and the
markers around them are dimmed. Code spans and fenced code blocks are left
as typed. Styling works a line at a time; the only state carried between
lines is whether a fenced block is open, found by counting fence lines from
the start of the document. Wrapped list items and quotes hang under their
text ([Wrapping](Dev-Editor.md#wrapping) above).

**Tasks** (step 11): Ctrl+L (Format, Toggle Checkbox; Obsidian's key)
turns `- [ ]` into `- [x]` (or `[X]`) and back by changing the one
character, gives a list item without a box `[ ] ` after its marker, and
makes any other line a task, `- [ ] ` after its indent and quote marks.
Headings are left alone, and so are empty lines inside a selection; every
line the selection touches is done, as one undo step, from the last line
up as Promote does. Nothing changed says `Not a list`.

## Vault

A vault is a folder of notes. Paths shown to the user are relative to it, and
the editor will not follow a link that leads outside it.

- `[[Note]]` is looked up by name: first as a path from the vault root, then
  as a file name anywhere in the vault, ignoring letter case. The shortest
  matching path wins. `[[Note|shown]]` opens `Note`.
- A link's `#fragment` (step 11) goes on to a place in the note once it is
  open: `[[Note#Heading]]`, `[text](note.md#heading)`, and in the note
  itself `[[#Heading]]` or `[text](#heading)`. A heading matches when its
  text is the fragment, ASCII letter case and the spaces around aside, or
  when its GitHub-style anchor is (lower case, spaces made `-`, ASCII
  punctuation but `-` and `_` dropped, anything not ASCII kept), after
  `%XX` escapes are decoded (`e200_md_heading_matches`). Of `A#B`, as
  Obsidian nests headings, the last part is looked for. `#^id` is
  Obsidian's block reference: the line that ends in ` ^id`. Fenced code is
  passed over. The cursor goes to the start of the line and the line to the
  top of the window, as Goto does. A jump within the note is kept in the
  history, so Back returns to the link; one into another note is part of
  following the link. A fragment not found says `No heading` and leaves
  the note at its top.
- `[text](path)` is a path relative to the note that contains it.
  Percent-escapes are decoded. Web links are recognised and not followed.
- A link to a note that does not exist offers to create it. If the link
  names folders that do not exist either (`[[folder/Note]]`), the question
  reads `+Folder? Y/N` and answering Y creates them along with the note.
  The file browser's new-note field does the same for a name with folders
  in it (`trip/Day 1`), counted from the folder being shown; answering N
  returns to the field. Folders are only ever created inside the vault.

The note index is built by walking the folder when it is needed (for a
`[[link]]` or the quick switcher) and released afterwards, so it is never
stale and costs no memory while writing. It stops at 5,000 notes or eight
folders deep. Names that start with a dot are skipped.

Moving to another note saves the current one first. A history of visited
notes, with the cursor position in each, gives back and forward.

## Search, backlinks and headings

Step 11, built 2026-11-29 and checked on the CoreS3-Lite the same day on a
few test notes (a search of the card's notes came back before the next
screenshot; not timed on a large vault).
`notesearch.c` searches the vault; the editor shows what it finds, and its
own list of headings, as one kind of list (`E200_APP_RESULTS`).

- **Search Notes** (Ctrl+Shift+F, Search in the menus; Obsidian's and VS
  Code's key) asks in Find's dialog: Search for, Case sensitive, OK,
  Cancel. The field starts with the selection when it is a piece of one
  line, else the last text searched for in the notes, else Find's. The
  text is matched as Find matches it, byte for byte with ASCII letter case
  folded unless Case sensitive, within one line (a phrase, not words
  anywhere in the note); the first match of each line counts.
- **Backlinks** (Shift+F6, the other way from F6; Links in the menus) are
  the lines of other notes with a link that leads to the note open: a
  `[[wiki link]]` that resolves to it as F6 resolves one (the vault's
  index, `e200_vault_find`), or an inline link whose path, from the
  linking note's folder or from the root for a leading `/`, decoded and
  normalised, is the note's path (ASCII case aside). Web links, links in
  code spans and fenced code, and the note's own links are left out. A
  note not yet saved for the first time has no backlinks by wiki link (it
  is not in the index).
- **How it reads.** A search walks the vault into an index (as the quick
  switcher does), then reads one note whole at a time, up to 4 MB (larger
  ones are passed over), lines split at LF with a CR before it dropped, so
  line numbers are the editor's. It runs from the app's tick, about 32 KB
  of notes a tick (a note counting 1 KB more for opening it), as Filer's
  Text Search does, so keys are read about ten times a second on the card;
  the app asks for ticks while it runs. The note open, when it has unsaved
  changes, is searched as it is on screen instead of its file
  (`e200_ns_give`).
- **The list.** A row for each note found (its path, bold), then a row for
  each of its lines found: the line from up to 24 bytes before the match
  (`...` before it when cut), its leading blanks left out and tabs made
  spaces, cut at 120 bytes, the match (or the link) underlined. Up to
  1,000 rows; then the search stops and the info field shows `N+ found`.
  The status row says `Search notes` or `Backlinks` and the first content
  row what was searched for (`Notes with: trip`, `Links to: Trip.md`).
  `Searching` shows in the info field while it runs, then `N found` (lines,
  not notes). Up, Down, PgUp, PgDn, Home and End move; Enter or F10 goes to
  the place, the match selected and its line at the top, saving the note
  left as following a link does, and kept in the history; on a note's own
  row Enter goes to its first place. Esc or F9 stops a search that is
  still running (`Stopped`), and closes the list when it is not. The key
  bar has Stop or Close on F9 and Go on F10.
- **Search Results** (Search) comes back to the last search or backlinks
  as left, the selection where it was; a search left unfinished by going to
  a place stays stopped. The places are line and byte offset, so after
  edits a place may be off (it is kept inside the line).
- **Goto Heading** (Ctrl+Shift+O, VS Code's "go to symbol"; Search in the
  menus) lists the note's ATX headings outside fenced code
  (`e200_md_heading`: up to three spaces, one to six `#`, a space or the
  end; a closing run of `#` dropped), each indented two cells a level, with
  the last heading at or before the cursor chosen. Enter goes to it as Goto
  Line does; Esc or F9 closes. `No headings` when there are none. Setext
  headings (a line under `===`) are not headings here.

## Known limits

- The switcher matches words anywhere in the path. It does not rank results.
- A paragraph longer than 16 KB is drawn without styling.
- Walking the folder for each `[[link]]` and each switcher open is fast on a
  PC. It has not been measured on an SD card with a large vault, and
  neither have Search Notes and Backlinks, which read every note.
- Search Notes looks for one phrase within a line; there are no operators
  (words anywhere in the note, `path:`, regular expressions). Backlinks do
  not include unlinked mentions, and the note's name is not searched.
- Rename, move and delete of notes are Filer's (step 19) rather than the
  editor's file browser's; a rename does not change the links to the note.
