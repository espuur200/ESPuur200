# Editor internals

Written for people working on ESPuur200's code or hardware.

## Text buffer

The document is UTF-8 bytes in a gap buffer. Positions are byte offsets kept
on character boundaries. The buffer stores whatever bytes a file contains, so
a file that is not valid UTF-8 loads and saves unchanged; each malformed byte
acts as one character and is shown as a box.

Files up to 4 MB load. CR LF line ends are edited as LF and written back as
CR LF.

Saving goes through `safefile.c`, so that an interruption at any point
leaves either the previous or the new complete file. The new contents go to
`NAME.e200new` beside the target, which is flushed and synced (`fsync`)
before any name points at it, and then renamed over the target. POSIX
rename replaces the target in one step. FAT does not: ESP-IDF's `vfs_fat`
(FatFs `f_rename`) refuses to rename onto an existing file. When the rename
fails and the target exists, the target is first renamed to
`NAME.e200old`, the new file is renamed into place, and the old one is
removed. `.e200old` exists only while `.e200new` is complete, so the
leftovers say how far a save got, and recovery puts things right:

| Found | Meaning | Recovery |
|---|---|---|
| `NAME` (with any leftovers) | `NAME` is complete | remove the leftovers |
| `.e200old` and `.e200new`, no `NAME` | stopped between the two renames | `.e200new` becomes `NAME`, `.e200old` is removed |
| `.e200old` only | not left by the sequence above; handled in case a file system loses a rename | `.e200old` becomes `NAME` |
| `.e200new` only | a first save of a new note stopped | `.e200new` becomes `NAME`, so that whatever reached storage is visible (it may be short) |

Recovery runs before a file is opened (`e200_buf_load`, the learned
conversions) and for each leftover found when a folder is listed; listings
never show leftover names. If a leftover cannot be moved into place (a
storage error), loading reports an I/O error rather than "not found", so a
note that is there but unreadable is never taken for a new one and saved
over. A failed save removes `.e200new`; the editor keeps the text and the
note stays modified. Learned conversions are saved the same way.

One case is not covered. FatFs renames by writing the new directory entry
and then deleting the old one; when the two lie in different directory
sectors, a power cut between the two writes leaves two entries sharing
one cluster chain. Recovery would then remove the leftover and free
clusters the note still uses. The window is the time between two sector
writes, and only directories whose entries cross a sector boundary are
exposed; a PC's disk check repairs such a card.

Unlike the rest of the core, the buffer, the undo history and the clipboard
allocate memory. So do the vault's lists, the completion client, and the
dictionary reader and converter of Japanese input (once, when created).

## Wrapping

Text is soft-wrapped to the width of the window:

- A row may break after a space or tab, and before or after any full-width
  character, except where the Japanese line-breaking rules below forbid it.
- A word longer than the row is cut where it runs out, or a character or
  so earlier where the cut would go against those rules.
- A full-width character is never split.
- When a row is exactly full, the end of the line goes on a row of its own.
  This guarantees every cursor position has a cell to be drawn in.
- A tab advances to the next multiple of four cells.
- In a note, a list item or a quote hangs (step 11): its later rows start
  where its text does, past the indent, the quote marks, the list marker
  and a task box (`e200_md_block_start`), so the marks stand alone at the
  left. The row records its blank cells (`e200_row.indent`), and moving up
  and down counts columns from the window's edge, so Down from the start of
  an item lands on the first character of its next row. No hang when the
  marks would take more than half the row. Fenced code is not told apart:
  a line in a fence that starts like an item hangs too.

Rows are computed from the start of the logical line each time they are
needed. Nothing is cached. A row knows where its logical line starts
(`e200_row.line_start`), so walking down the rows does not look back for
it; only a row asked for by its start alone (`e200_editor_row_from`) in a
note looks back to its line's start, for the hang.

### Japanese line breaking

Since 2026-12-30 the rows keep the basic Japanese line-breaking rules
(kinsoku). The characters are listed in `no_row_start` and `no_row_end` in
`editor.c`, and `may_part` applies them:

- No row starts with closing punctuation or a closing bracket or quote
  (`、。，．・：；？！」』）】` and the like), a wave dash, a voicing or
  iteration mark (`゛゜々ゝヽ`), the long-vowel mark `ー` or small kana
  (`っゃァヶ`); the half-width forms count too.
- No row ends with an opening bracket or quote (`「『（【` and the like).
- The character before the sign goes down with it (or the opening bracket
  goes down to its text), and the row above ends short. Nothing hangs in
  the margin and nothing is squeezed: text is on a grid of cells, and the
  cursor needs a cell inside the window at every position.
- The signs English shares (`!),.:;?]}`, `([{`, curly quotes) count only
  beside full-width text, so English by itself wraps as before: `.profile`
  after a space may start a row.
- A row is cut at the last break the rules allow. If it has none, as in a
  word or a run of signs too long for it, it is cut at the last place that
  keeps the rules, inside a word if need be; and if there is none of those
  either, as in a window two or three cells wide, where it runs out.

`ー` and small kana are in the list by decision. Styles differ: strict
setting forbids them at the start of a row, looser ones allow them to keep
lines even. Rows here are ragged at the right anyway, so the strict rule
costs a blank or two at the end of a row, and a row that starts with `ー`
or `っ` reads badly.

Not covered: pairs that should stay together (`……`, `――`, a number and
its unit), and a space between an opening bracket and its text. Filer's
File View wraps by itself (`view_layout` in `app_filer.c`) and does not
apply the rules.

## Cursor and selection

- Up and down move by visual row and remember the column.
- Home and End go to the ends of the logical line, which is the whole
  paragraph when it wraps. Whether they should go to the ends of the visual
  row instead is open.
- The cursor is a block. While a selection exists it becomes a thin bar,
  because a block would be indistinguishable from the end of the selection.

## Undo

Every edit is recorded as an insert or a delete. Edits that belong together,
such as typing over a selection, share a group and undo as one step. A run of
typing merges into one step per word. The history is capped at 256 KB and
2,000 records, dropping the oldest steps first.

## Session and recovery copy

The editor's session is kept in a file the target names
(`e200_hal_session_file`), apart from the vault like the settings:
`session.c` writes and reads it, and its format is at the top of
`session.h`. It holds the open note (relative to the vault root), the
cursor, whether Japanese input is on (since 2026-11-25; an older file
reads as off), Character Size (since 2026-12-09; an older file leaves the
size as the display's, and so does a size there is no font of, as when
the fonts file has gone) and, while the note has unsaved changes, the whole text as the
buffer holds it, with its length and an FNV-1a hash. It is replaced
through `safefile.c`, so a write cut short leaves the previous one.

The note itself changes only when the user saves; the session's text is a
recovery copy beside it. The app decides when to write by a mark of the
open note and its text (`e200_session_mark`: which note, the edit count,
the undo depth, modified or not, the input mode and Character Size, so
that switching Japanese input or the size alone is written after the
pause). `e200_app_tick` writes once the mark has
stood still for 2 s and differs from what the file holds, or at the latest
30 s after it first differed while typing goes on; moving the cursor alone
writes nothing. Saving and changing notes change the mark, so the file
then follows without text. Quitting writes it at once, without text, also
when the changes are thrown away; those are thrown away from the buffer
too (the note read again), as the closed editor stays on the host and is
checkpointed with the other apps before deep standby, which brought the
text given up back as `Recovered` at the next start until 2026-12-10.
`e200_app_checkpoint` writes it now, with
the cursor, before the power goes (deep standby, step 13j); it fails, with
`Backup failed`, also when there is no session file and the note has
unsaved changes. The run loop asks the hardware layer after every wait
whether it is about to power down (`e200_hal_power_down_due`), writes the
checkpoint and hands the result to `e200_hal_power_down`, which powers
down only when it was written; otherwise the editor goes on and the target
asks again later. The simulator never powers down. A failed write in
`e200_app_tick` shows `Backup failed` once and is tried again after 10 s.

At start-up (`e200_app_run`) `e200_app_resume` reads it. Unsaved text wins
over the note asked for: its note is opened, and the text replaces the
note's as one undo step, so Ctrl+Z goes back to the note as saved; it stays
unsaved and `Recovered` shows. Without text the session's note opens at its
cursor, unless the caller named a note of its own. Japanese input comes
back on or off as it was, whichever note opens, when a converter is set
(`e200_app_set_japanese` comes first). A note outside the vault
is refused, as a link would be, and a damaged file shows `Recovery bad`
and is left alone until the next write.

Known limits: the text being composed by the input method is not part of
the document and is not kept. A write blocks the main loop for as long as a
save of the same size (on the CoreS3-Lite's flash partition about 0.3 s for
a small note); keys pressed meanwhile wait in the queue. The session does
not notice if the note was changed elsewhere since it was written: the
recovered text simply replaces it, unsaved.

## Known limits

- The whole screen is redrawn after each key, or after each run of keys
  that came in while the last screen was drawn (`app_run.c` takes them all
  first, for up to 100 ms). That is fine for an LCD and wasteful for
  e-paper.
- "Modified" stays set after undoing back to the saved text.
- The line number is found by counting from the start of the document on
  each key press.
