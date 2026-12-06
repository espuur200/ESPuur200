# Filer

Written for people using an ESPuur200.

Filer (Fn+4, or F in the launcher) is the file manager, after the HP
200LX's Filer and the Connectivity Pack's. It works on the files of the
card (the folder given with `--root` in the simulator), never above it;
the device's settings and keys, kept in its flash, are not on the card
and never shown. One window at a time can show a server over SSH (F10
Connect, below).

It has two windows, each on a directory of its own. Where the screen has
76 columns or more they are side by side and F7 shows one alone; on a
narrower screen (the CoreS3-SE) F7 shows the other window in its place.
A window lists `..` (View Up) below the top, then directories, then
files, with the size or `<DIR>`, and the date and time where they fit.
The row at the foot counts what is listed, or what is tagged, and the
room left on the card. Names starting with a dot are hidden unless View,
Hidden Files is ticked.

| Keys | Action |
|---|---|
| Arrows, PgUp, PgDn, Home, End | Choose |
| Enter | Open: a directory; a note (`.md`) in Notes; another file in File View |
| Esc or Backspace | Up one directory |
| Space | Tag or untag, then down one |
| Letters | The next name that starts with what was typed |
| Left, Right, Tab | The other window |
| Del | Delete the tagged entries or the chosen one, after a question (a directory with all it holds) |
| F1 | Help |
| F2, F3 | Copy, Move: to the other window's directory, or a place (`/notes`, `../old`) or, for one entry, a new name typed in the box |
| F4 | Filter: the files shown, as `*.md` or `*.md;*.txt` |
| F5 | Goto: a directory, or a file's directory with the file chosen |
| F6 | Remote: this window to the server (connecting first if need be); Local in the window on the server, back to the card |
| F7 | Two windows or one; on a narrow screen, the other window |
| F8 | File View: the file as text, wrapped to the screen (Up, Down, PgUp, PgDn, Home, End; F8 or Esc back), the first megabyte. In the Directory Tree: Sync, and Unsync |
| F9 | Directory Tree, and File List again |
| F10 | Connect to a server, and Disconnect |
| Alt alone or Menu | Filer's menus: File (Copy, Move, Delete, Rename, Backup, Create Dir, Exit), View (Full Screen, Split Screen, File List, Directory Tree, Sync, Unsync, File View, Hidden Files, Local, Remote), Options (Filter, Sort, Goto, Text Search, Tag All, Untag All), Comms (Connect, Disconnect), Quit, Help |
| Ctrl+Q | Close |

Copy and Move show how far they have got in a box; Esc stops them. A
directory typed that does not exist is offered to be made; a file
already at the target is asked about (Yes, No, All, Cancel). Each file
is written under a temporary name and put in place only when complete,
with the original's date, so a cancel, a full card or a power cut leaves
the old file or none, never part of one. Move renames where it can, and
otherwise copies and then removes what was copied. Before writing, the
bytes to copy are compared with the room left.

The Directory Tree (F9) shows the window's directories three levels
deep, `...` after one with more below; Enter goes into a directory and
the tree starts from there. Sync (F8 in the tree) makes the other window
list the directory chosen in the tree, following the choice as it moves.

Backup (File, Backup) copies everything the window's directory holds
into another directory, made if it is not there: all directories and
files, or the files alone; with Modified files only, a file whose copy
there has the same size and is not older is left alone; with Overwrite
existing files, files there are replaced without asking. Nothing is
removed from the target.

Text Search (Options, Text Search) lists the files of the window's
directory that have a text, letter case aside (In Files narrows them, as
`*.md`); F8 views one, and Enter closes the list with it chosen.
Directories below are not searched, as in the 200LX's Filer.

Connect (F10) lists the hosts of the SSH alias file, as the terminal's
connect screen does; Up and Down choose one, or type `user@host[:port]`,
and Enter connects. A new host's key is shown in a box to be trusted,
and a password or the key's passphrase is asked for in another (typed as
stars). When the terminal is already connected to the same user, host
and port, Filer joins that connection and nothing is asked. The window
then shows your home directory on the server: the host's name before the
path (`box:/home/me`), `Remote` at the right, `<LINK>` for a link to a
directory, and the status row says Connecting, Reading or Connected.
Enter, Esc and Goto move about the server as on the card; each directory
is read in the background and shown once it has come. F6 takes the
window back to the card and, again, to where it was on the server; only
one window shows the server. F10 Disconnect, or a connection that
breaks, brings the window back to the card with a message.

Copy (F2), Move (F3), Delete, Rename, Create Dir and Backup work on the
server as on the card, and Copy and Move go between the card and the
server both ways, directories included. With a window on the server,
the place typed for Copy, Move or Backup is on the other window's side,
from its directory; on the server it must be there already, except for
Backup, which makes it. Files arrive under a temporary name and take
their place only when complete, with the original's date, on both
sides; a cancel or a connection that breaks leaves the old file or none.
A temporary file left on the server by a broken connection is removed
when Filer next lists its directory. Links on the server are never
copied, and Delete removes the link itself, not what it points to.

Enter on a note (`.md`) on the server opens it in Notes as if it were
edited there. It is copied to the card first, under
`.esp200/remote/HOST/` (the server's path below that), and each save is
sent back. Notes shows its name as `host:/path`, with ↑ before it while
a save waits to be sent; Filer marks such a note `^` in the window on
the server. A save made while not connected stays on the card and goes
at the next Connect to that host, even after a restart. Before sending,
the server's note is compared with what was opened: if it changed (or
was removed) there, it is left alone and the changes go beside it as
`NAME (conflict 2026-11-27 2105).md`, with `!` before the note's name in
Notes and "Conflict copy" in its info field; later saves go to that same
file. Opening the note from the server again takes the server's version
(unless the card's copy has changes not yet sent, which it keeps).

Text Search and File View say "Not on the server yet" on the server, and
there is no Japanese input in Filer's boxes yet.
