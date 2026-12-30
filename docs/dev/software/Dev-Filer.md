# Filer internals

Written for people working on ESPuur200's code or hardware.

Step 19a: the file manager on the card, after the HP 200LX's Filer (User's
Guide, chapter 22) and the Connectivity Pack's, compared in DOSBox on
2026-11-27. One window can show a server over SSH (19d, below), with the
jobs working to and from it (19e).

- **A file system as a table** (`fs.h`): stat, list, mkdir, rmdir,
  remove, rename (which refuses an existing target), replace (a complete
  temporary file over the target, possibly existing), open, read, write,
  close (synced), set the time, and the room left. `fs_local.c` is the
  card through the C library and POSIX; replace does what `safefile.c`
  does, so that FAT, which will not rename onto a file, and a power cut
  leave the old file or the new one, and a listing puts a leftover
  `.e200old` back. The room left comes through a hook the main loop sets
  to `e200_hal_storage_free` (`statvfs` in the simulator,
  `esp_vfs_fat_info` on the device), so the core and its tests need no
  hardware layer for it. An SFTP table (19d) will be the second one, on
  the SSH client's file requests (step 19c, [SSH client](Dev-Terminal-and-SSH.md#ssh-client)).
- **Windows** (`filer.c`): a directory kept relative to the root (the
  storage root; the card on the device) and shown as `/notes`, never left
  above it: typed places are normalised and refused if they climb out.
  `..` first below the root, then directories, then files in the sort
  order (name, extension, date or size, descending if asked; directories
  always first); the filter (`*` and `?`, `;` between patterns, `*.*` as
  every file) picks files only. Names starting with a dot are hidden
  unless asked for; a safefile leftover is hidden and put right by the
  editor's listing, and a `.NAME.e200part` left by a copy that a cut
  stopped is removed. Entries and names are two growing blocks, so a big
  directory is one allocation (PSRAM on the device), up to 5,000 entries.
  Tags and the choice are kept by name across a new reading.
- **Jobs** (`fsjob.c`): Copy, Move and Delete never block the screen. A
  job first lists the sources a directory per slice and makes a plan
  (directories to make, files to copy or remove, directories to remove
  deepest first), then carries it out a block (32 KB) at a time; Filer
  works on it for 60 ms each tick in 32 KB slices, with its loop ticking
  every 20 ms while a job runs, so keys (Esc) are read about ten times a
  second, and draws the progress box at most every 200 ms. A file is
  copied to `.NAME.e200part` beside the target and put in place by
  replace only when complete, with the source's time; a cancel or an error
  removes the temporary file. An existing file at the target stops the job
  with a question (Yes, No, All, Cancel); a directory there is merged into.
  Move renames when nothing is at the target, otherwise copies each file
  and removes its source once the copy is in place, and removes a source
  directory at the end only if it is empty then (so files kept with No
  stay where they were). Copying a file onto itself or a directory into
  itself is refused before anything is written, and so is a copy larger
  than the room left. The plan is two growing blocks too (up to 50,000
  steps). A job's calls are blocking calls into the table, so a remote
  table can run the same job on its SSH worker.
- **The app** (`app_filer.c`, "Filer", fourth in the launcher, Fn+4):
  Filer's screen and keys (docs/user/User-Filer.md lists them) with the menu, dialog
  and help toolkits. Two windows side by side where the content has 76
  columns, each the same width so that both show the same columns: name,
  size or `<DIR>`, and the date (`yy-mm-dd`) and time where a name of 10
  cells still fits; below 76 columns (the CoreS3-Lite) one window, and F7
  shows the other in its place. Filer's `◆` tag mark and `▲View Up▲` are
  drawn as `*` and `View Up` when the font has those characters only at
  full width, as Shinonome does. Enter on a note opens it in Notes through
  a new host call (`e200_host_open_file`, the editor's `open_file`, which
  follows it as a link does: the note on screen saved first, kept in the
  history). Filer reads nothing at start-up: the host tells an app when it
  comes to the front (`shown`), and Filer reads its windows and the room
  left then, so the lists are also fresh after the editor made a note.
- **Tree, Sync, Backup, Text Search** (step 19b, after Filer's in DOSBox
  on 2026-11-27). A window in the Directory Tree lists `..` and the
  directories below its own, three levels deep, each level by name, as
  entries whose names are paths from the window's directory, so the same
  path, copy and delete code serves both; a directory at the third level
  is marked `...` when it has more below (one more listing each). The
  tree stops at 2,000 directories and 600 listings. Enter re-roots it,
  as Filer's does. Sync keeps the other window on the directory chosen in
  the tree after every key, and forces two windows where they fit. Backup
  is a Copy job of what the directory holds (hidden names included,
  never a `.e200part` or safefile leftover), into a target made after
  asking, with two job options: Modified files only leaves a file whose
  target has the same size and a time not older (2 s either way, for
  FAT's clock) alone, in place of DOS's archive bit; Overwrite replaces
  without the question. Backing up into the directory itself or below it
  is refused. Text Search (`e200_filer_search` in `filer.c`) reads the
  matching files of one directory in 4 KB blocks, keeping the end of each
  block so a text across two is found, ASCII letter case aside, up to 500
  files found; it runs from the tick like a job, Esc stopping it, and
  its results box lists them with View (F8) and OK, as Filer's. Nothing
  found gives Filer's Information box.
- **Jobs with the server** (step 19e). `fs.h` gained `E200_FS_AGAIN`:
  a back end on the network never waits, a call answers AGAIN until its
  answer has come and the caller makes the same call again to take it
  (a read answers minus an `e200_fs_err`); a call not made again is
  still carried out, and a close is finished by the back end. `fsjob.c`
  is resumable at every call: planning keeps the source it is on and the
  directories it has listed, a copy goes through phases of one call each
  (stat the target, compare for Modified files only, ask, open both,
  data, close both, the source's time, set it, replace, remove the
  source for Move), and a step that meets AGAIN stops the slice
  (`e200_fsjob_waiting`), so Filer's tick waits for the next tick rather
  than spinning. The card never answers AGAIN, so its jobs run as
  before. The temporary file counts as made from the moment its open is
  sent, so a cancel removes it even before the answer. The target must
  be a directory that is there, unless the job is to make it (Backup to
  the server, each missing directory down to it). The server's
  `e200_fs` (`remote.c`) keeps one call out at a time (a different call
  leaves the earlier answer to be dropped; one waiting for room in the
  queue is sent first), sends writes ahead four at a time and reads
  ahead the same, closes in the background, and closes a handle whose
  open answer no one took. Directories a job lists are read by a second
  reader, apart from the window's, and handed over once. The SSH queue
  is eight deep; `STAT_LINK` stats with links followed and `link` set.
  Links are never gone through: Copy leaves them, Delete removes the
  link, a link chosen as a source is refused. In Filer a place typed is
  on the other window's side when the server is involved; Rename and
  Create Dir on the server wait for their answer in the tick (other
  commands on the server say Busy meanwhile); after a job the window on
  the server is read again. A connection that breaks during a job
  cancels it (the card's temporary file removed) before the window goes
  back to the card; the server's temporary file, if the connection
  could not remove it, goes when Filer next lists that directory.
- **Notes on the server** (step 19g; `rnote.c`, `rnote.h`). Enter on a
  note in the window on the server opens it in the editor through a copy
  on the card, `ROOT/.esp200/remote/HOST/<the server's path>` (HOST as
  Filer names the connection, with characters FAT refuses made `_`), so
  that it is an ordinary note to the editor and its session: a restart
  reopens the copy. The dot keeps the folder out of Filer's lists and
  the vault's index. Beside each copy, `.NAME.e200rn` (written through
  safefile.c) keeps the server's size and time when it was last fetched
  or sent (the base), whether the copy has unsent changes, and the
  conflict copy its changes go to, if any. Opening stats the server's
  file: a copy that matches the base, or holds unsent changes, or has
  unsaved changes in the editor (Filer asks it, `e200_app_editing`), is
  opened as it is; otherwise the file is fetched with an fsjob copy
  (temporary name, time kept) and the base written. The editor tells
  Filer of each save of a copy (`e200_app_remote`); the copy is then
  unsent, on the card and in memory. Sending stats the server's file
  again: if it is as the base says, an fsjob copy replaces it and the
  server's new size and time become the base; if it changed or is gone,
  the copy goes beside it as `NAME (conflict YYYY-MM-DD HHMM).md` (a
  number added if that name is taken, so no earlier copy is
  overwritten) and later saves go there, until the note is fetched
  again. A save made during a send is sent again after it. Unsent
  copies are sent whenever Filer is connected to their host and has no
  job of its own (the two share the connection, so each waits for the
  other); at each connect the host's copies on the card are looked
  through for unsent ones, so a save made offline goes at the next
  connect, across restarts. The editor shows `host:/path`, with ↑ while
  unsent and ! after a conflict, and says Sent or Conflict copy; Filer
  marks unsent notes `^` in the window on the server. Checked on the
  CoreS3-Lite (USB, the tailnet build) against a home server
  2026-11-27: a note opened, a save sent at once; Wi-Fi off (bench
  command), a save kept with ↑ and the server's file unchanged; a restart
  reopened the copy with ↑, and the next connect sent it, the server's
  file then holding every save; a change made on the server before the
  next save sent that save beside it as the conflict copy, the server's
  note left as changed. The check found that the editor was not drawn
  when a tick brought it to the front (the host now draws whenever a tick
  changes the app in front), and that the title gave up one cell too
  many and cut the note's name at its end (now the room is the status
  row's, and when even `host:.../NAME` does not fit, NAME alone); both
  fixes were then seen on the board, the note opening from Filer
  without a key.
- **Departures from Filer:** the date as `yy-mm-dd` (year first); the Sort
  dialog's order as a Descending check box (the dialog toolkit has one run
  of radio buttons), without "make default"; Tag as Tag All and Untag All;
  Esc at the top does nothing; Ctrl+Q closes, as in the other apps. Left
  out: Print, Undelete, running programs, formatting a card, Hangup and
  the serial settings. Backup's Modified files only compares size and
  time, not an archive bit; Text Search's results close with the file
  chosen in the window. Connect has no Remote Settings: the SSH alias
  file stands in for Filer's `.FCF` files.
- **The window on the server** (step 19d; `remote.c`, `remote.h`). F10
  Connect opens a box of its own (the dialog toolkit has no list): a
  field for `user@host[:port]` and the hosts of the alias file, picked
  with Up and Down, resolved as the terminal does (`e200_ssh_resolve`).
  `e200_remote` opens an SFTP handle on the SSH client, which joins a
  connection the terminal has to the same user, host and port (19c), so
  nothing is asked twice; its questions become boxes (the host key with
  No and Yes; a password or passphrase in a field shown as stars, the
  dialog's `secret`, wiped once sent). After an answer Filer waits for
  the connection to move (`e200_ssh_take_change`) before asking again,
  so a wrong passphrase is asked for once more, not twice. A question
  answered in the terminal closes Filer's box. Once in, `REALPATH .`
  gives the home directory, and the window that pressed F10 goes there.
  A directory is read in the background: `OPENDIR`, then
  `READDIR_MANY` requests (as many entries as fit in 32 KB, links
  followed on the worker, so a listing is a few round trips, not one an
  entry), then `CLOSE`, a step a tick (20 ms while anything is under
  way). Once read, it is what the remote `e200_fs` lists and stats, so
  `filer.c` makes the window's list, sort and filter from it in one step
  as on the card. A reading that
  fails leaves the window where it was, with the error; a newer one
  replaces one under way. The window's root is the server's `/`, its
  title `host:/path` (the end kept when it is too long) with `Remote` at
  the right, a link to a directory `<LINK>`; the status row says
  Connecting, Reading... or Connected. F6 moves the window between the
  card and the server, each keeping its place; making one window remote
  takes the other back to the card, as the two are never both remote.
  Text Search, File View, the tree, Sync and Enter on a file say "Not on
  the server yet" where the server is either side of them. Disconnect
  frees the handle (the
  connection ends if the terminal is not on it); a connection that fails
  (the SFTP channel lost, the session broken) takes the window back to
  the card with an Error box ("Connection lost", or why it could not
  connect); the terminal on the same connection goes on when only SFTP
  broke.

Checked on the CoreS3-Lite 2026-11-27 (PPK2 bench, the bench UART build),
all in `/e200test` on the card. The device build logs one `[e200-filer]`
line per reading of the windows and per job, with counts and times only
(`E200_FILER_TRACE`). Results:

- Nothing is read at start-up: with Notes in front, the boot log has no
  Filer line.
- Reading the root (19 entries) took 48 ms, and the room left 92 ms the
  first time and 0-1 ms after (FatFs keeps the free count). A
  sub-directory reads in 13-17 ms.
- Copying the two files from `e200test` (52 KB) into a new directory took
  746 ms. A 31 MB file took 60.7 s; a second run, with each tick working
  for 60 ms in 32 KB slices rather than 64 KB a tick, took 62.0 s.
- Esc stopped a copy within 50 ms, with no `.e200part` left; the old file
  kept all its bytes, and copies kept their source's dates.
- Enter on a note opened it in Notes, and Alt+Left went back.
- Rename, Create Dir and Move by rename (181 ms for the 31 MB file) all
  worked, as did File View with PgDn and Delete of a tree (314 ms).
- Afterwards the room left was back to the byte it had been.
- 19b, the same day: Text Search over `/e200test` (2 files, 52 KB) in 64
  ms, finding the note with a Japanese name; the tree of a new
  `f19b/a/b/c/d` with `b...`; a Backup of two files in 528 ms, then
  again with Modified files only, 0 copied and 2 unchanged in 40 ms (the
  times survive FAT); the tree deleted again.

Found and fixed on the way:

- Keys that came before File View's first drawing, such as PgDn right
  after F8, found no lines; the lines are now made when it opens.
- Deleting only directories said "Deleted 0 files"; directories are now
  counted.

**With the server** (step 19f), checked on the CoreS3-Lite 2026-11-27 on
the PPK2 bench: the bench UART build with the tailnet
(`build-uart-tailnet`), Wi-Fi at -69 dBm, the keyboard source `i2c`
(the XIAO stand-in), and `tools/test_sshd.sh` as the server, a private
sshd on the dev machine's tailnet address reached over a direct
WireGuard path, with a key made for it that has no passphrase. The test
tree was 42 files, 6.5 MB: a 1 MB and a 5 MB file and 40 notes of 5.4 KB
with Japanese names in a Japanese-named directory. Everything on the card
was in `/e200test`.

- Connect, the host key box, the server window, Goto and Create Dir there
  worked. The terminal opened to the same alias joined Filer's
  connection: the sshd logged no second login.
- Down to the card: 6,512,896 bytes in 53.8 s, about 121 KB/s. Up to the
  server: 47.4 s, about 137 KB/s. The tree that went up again had the
  same bytes, and times to the second (all SFTP carries), as on the
  server at the start. 1 MB with `top -d 0.5` running in the terminal on
  the same connection: 7.3 s.
- The rate is not the TCP window: 17,280 bytes in place of 5,760 gave
  54.7 s. Plain TCP through the tunnel (the tailnet probe fetching 1 MB
  over HTTP, no SSH) took 3.5-4.7 s, 220-300 KB/s, so MicroLink's
  WireGuard is the first limit and SFTP gets about half of it. The SSH
  worker carries out one file request at a time, each one or more round
  trips; more requests in flight on the worker is the next thing to try.
- While files move, `port_power_transfer` holds the CPU at full speed (a
  `transfer` PM lock, which also keeps light sleep away) and deep
  standby waits; Wi-Fi was already held by any open session. The SSH
  worker turns it on while file requests are queued and for 2 s after
  the last (`sftp_busy` in `e200_ssh_ops`). The lock dump showed it held
  through every copy and released after; short idle (the screen off)
  came during a long copy and did not slow it.
- Internal RAM: 65 KB free with the tailnet up (largest block 31 KB);
  with Filer connected and the terminal running `top`, at least 35.7 KB
  through a copy, the largest block 31.7 KB, against the step 13
  margins of 16 KB and 8 KB.
- A power cut (`ppk2.py cycle`) 15 s into downloading the 5 MB file left
  no file of that name and no temporary file once Filer listed the
  directory. The room left was 640 KB lower than before: FatFs writes the
  chain of a file being written to the FAT as it goes, but the file's
  directory entry, which points to the chain, only at sync or close, so
  removing the temporary file after the cut cannot free the clusters
  (a PC's disk check does).
- Against the same server the same day (OpenSSH 9.6's
  `sftp-server`, its key unlocked by passphrase on the board; the board
  on USB with the Tab5 Keyboard and the keyboard source `i2c`): the
  same tree down in 54.6 s (119 KB/s) and up in 45.1 s (144 KB/s), the
  same bytes; times came back a second early where the source's was
  odd, as FAT keeps two-second times, which Backup's comparison allows
  for: Backup from the server to the card copied 42 files in 54.8 s and,
  run again with Modified files only, "Backed up 0, 42 unchanged" in
  1.9 s. Create Dir, Rename and Delete of a 42-file tree (1.4 s) on the
  server worked. The 640 KB lost in the power cut above was still gone
  after restarts.

Found and fixed on the way:

- With the keyboard source `any` (BLE scanning) and the tailnet, internal
  RAM after the tailnet started was 22-27 KB with an 11 KB largest
  block, too little for the SSH worker's 16 KB stack: Connect said "Out
  of memory". The tailnet's start takes 58 KB of internal RAM and BLE
  about 36 KB. Fixed in step 12 (2026-11-29, "The tailnet through
  MicroLink"): with BLE scanning, the tailnet and an SSH session running
  `top`, 41.6 KB stays free, 15 KB the largest block.
- The host key box lost the fingerprint on the CoreS3-Lite: a dialog's
  text rows were centred, and a row wider than the screen (the
  fingerprint is 50 characters, the screen 40) started off its left
  edge. A row too wide now wraps from the left (`dialog.c`), so the
  fingerprint shows whole over two lines.

## Known limits

- A rename that changes only the letter case is refused on FAT ("Name
  already used"): the card sees the same name. Rename through another name.
- Filer does not tell the editor when the note it has open is renamed,
  moved or deleted; the editor's next save writes it back at the old path.
- No Japanese input in Filer's boxes yet, so a Japanese name cannot be
  typed for Rename or Create Dir (it can be copied and listed).
- The windows' places, the sort and the filter are not kept across a
  restart.
- File View reads the first megabyte and wraps it as text; it does not
  guess other encodings than UTF-8.
- Copying runs at about 500 KB/s from the card to the card (a 31 MB file
  in 61-62 s), whatever the pacing: the card and its SPI bus are the
  limit, read and write sharing them. With a server over the tailnet it
  is 120-140 KB/s either way (19f).
- A power cut while a file is being written to the card leaves its
  clusters taken until a PC's disk check (19f): the temporary file is
  removed at the next listing, but its directory entry never pointed to
  them. Syncing the temporary file once after its first block would let
  that removal free them.
- The app's state is about 9 KB of static internal RAM (the dialog's
  fields, the help state and the paths, 3.3 KB more for the server's
  places and the key file in 19d); 19f found internal RAM enough with it
  where it is (above), so it stays. The alias list for Connect (about 19 KB) is
  allocated when Connect first opens.
- A note on the server is taken to have changed there when its size or
  its time (to the second, as SFTP gives it) differs from the base; a
  change in the same second that keeps the size is not seen, and is
  overwritten by the next send.
- Filer does not keep its place on the server across a disconnect: the
  window comes back at the home directory.
- On the server: no Text Search or File View yet. A directory of more than 5,000 entries is cut, as on the
  card. Goto there takes directories only. A place typed for Copy or
  Move on the server must be there (Backup makes it); one file onto a
  new name there is not offered. Create Dir there makes one directory,
  in one that is there. The connection is not kept alive: a dead
  network shows at the next request, up to 15 s later, and the screen
  keeps working meanwhile but the job waits.
- Replace on the server is atomic through OpenSSH's posix-rename where
  libssh2 has it (the device); the simulator's libssh2 1.11.0 moves the
  old file aside first.
- A name of full-width characters is cut to the window's width with its
  extension, as `日本語メモ.m` on the CoreS3-Lite.
