# Terminal and SSH

Written for people working on ESPuur200's code or hardware.

Step 7 was built in the simulator ahead of the hardware milestone, like
step 6, because it needs no hardware: the emulator (`term.c`), the SSH
client (`ssh.c`) and the terminal app (`app_term.c`), reached from the
editor with Ctrl+F10.

## Emulator

`e200_term` keeps the screen of a remote program as a grid of cells, each a
code point, attributes and a flag for the two halves of a wide character.
It is fed the bytes the program sends and answers with the bytes a key
press sends. It does no I/O, so tests drive it with byte strings.

- **Sequences.** The xterm subset that a shell, less, vim, tmux and top
  use: cursor movement, erase in line and display, insert and delete of
  characters and lines, scrolling regions, origin mode, autowrap with the
  cursor held on the last column until the next character, tab stops,
  saved cursor, the alternate screen (47, 1047, 1049), insert mode, DEC
  line drawing through G0/G1, bracketed paste, window title (OSC 0 and 2),
  and answers to cursor position and device attribute queries. DCS, APC,
  PM and other OSC strings are skipped whole.
- **Widths.** Cells follow the widths a remote system gives (wcwidth, with
  ambiguous characters narrow), not the font: East Asian wide characters
  take two cells and are never split, and combining marks are dropped.
  Overwriting one half of a wide character blanks the other. When the font
  disagrees, for example Greek or ○, which the Shinonome fonts have only at
  full width, a box is drawn in the one cell; a wide character the font
  lacks shows as 〓.
- **Drawing.** Box-drawing characters (U+2500–U+257F, heavy and double
  drawn light) and block elements are drawn as lines and rectangles, so
  they join across cells at every font size. The cursor is an inverse
  block.
- **Attributes on 1 bit.** Bold, dim, underline and reverse map to the
  grid's attributes. Colours are dropped, except that a background colour
  brighter than dark blue shows as inverse (reverse on such a background
  cancels out), so status bars and selections drawn with colour stay
  visible. Erasing takes the background, as in xterm.
- **Scrollback.** Lines that scroll off the top of the whole main screen
  are kept in a ring of a size fixed at creation; scrolling inside a
  region or on the alternate screen keeps nothing. The view can be scrolled
  back; new output does not move what is in view.
- **Memory.** Both screens, the tab stops and the scrollback are taken
  with `malloc` at creation and on resize, nothing while running. 80 × 24
  with 500 lines of scrollback is about 200 KB.

## SSH client

`e200_ssh` runs each connection on a worker thread, in the manner of the
completion client; the apps poll it and are never kept waiting by the
network. A connection carries a shell for the terminal and SFTP for Filer
(step 19c).

- **Protocol from the target.** The core makes the TCP connection and
  hands the socket to `e200_ssh_ops` (hal.h). The simulator's ops are
  libssh2 in non-blocking mode, each call retried while it waits for the
  socket, up to a time limit. The ops are called from the worker only.
- **Host keys.** The device keeps its own known-hosts file, one
  `host:port type SHA256:fingerprint` line each, apart from OpenSSH's. A
  new host is asked about (trust on first use); a different key for the
  same host and key type is refused with a warning, and the user must take
  the old line out by hand. A new key type for a known host is asked about
  like a new host.
- **Host offered.** The connect screen starts with `E200_SSH_HOST`
  (`user@host[:port]`) in its field, when set.
- **Login.** First the key file from the settings, if the server offers
  `publickey`; a locked key asks for its passphrase (three tries). Then a
  password, by the `password` method or, when the server offers only that,
  by `keyboard-interactive` answering each prompt with it (three tries).
  Secrets are copied into the client, used once and wiped; the app wipes
  its field too.
- **Bytes.** What the shell sends goes into a 16 KB buffer that the app
  drains on each tick; when it is full the worker stops reading, so a fast
  remote program waits for the screen instead of growing memory. Typed
  bytes queue in 4 KB. The worker wakes every 15 ms to send them, which
  bounds key-to-send latency; on the device this polling may need to give
  way to an event for power (step 13j).
- **Terminal type** is `xterm`, and the size is sent at the start and on
  every change.
- **Host aliases.** A file in a subset of OpenSSH's client config (`Host`,
  `HostName`, `User`, `Port`, `IdentityFile`) gives short names, so entries
  can be copied from `~/.ssh/config`. Settings before the first `Host` or
  under `Host *` apply to every host; the first value found wins, as in
  OpenSSH; other patterns and `Match` blocks are skipped. A host with
  `ProxyJump` or `ProxyCommand` is refused rather than reached directly,
  which would not be what the entry means. What is typed (user, port) wins
  over the file. The key file is the alias's, then the one for every host,
  then `E200_SSH_KEY`. The file is read again each time the connect screen
  opens, and its hosts are listed there to pick with Up and Down.
- **Connecting again.** A target whose network may still be coming up sets
  `E200_SSH_CONNECT_RETRY_MS` (the device: 30 s), and a failed TCP connect
  is tried again every 0.5 s for that long, until the app cancels. The
  simulator sets none and fails at once.
- **Stack.** The worker gets `E200_SSH_STACK` bytes when it is set (the
  device: 16 KB), and its send and read buffers live in the session, not on
  the stack.
- **One connection per host** (step 19c; open question 17 in the project
  brief, planned as shared until 19f's measurements). A handle is a shell
  or SFTP; a second handle for the same user, host and port joins the
  connection the first one opened (or is opening) instead of logging in
  again, and either may answer its questions (host key, passphrase,
  password), so the terminal and Filer ask once between them. A
  connection has one shell slot and one SFTP slot; a slot already taken,
  a failed connection, or one whose last handle has just gone is not
  joined. The worker owns the libssh2 session, which allows one thread
  only, and serves both in turn: it closes a channel whose owner left
  (the files open on it too), opens one for a new owner, does one file
  request, then reads the shell for up to 15 ms (1 ms for 200 ms after a
  file request, so that a request sent after an answer is not kept
  waiting: 5 MB down in 0.2 s on the local machine rather than 2.7 s).
  Each new owner of a slot bumps its generation, and bytes, answers and
  handles of an older one are dropped, so nothing of one owner reaches
  the next. The connection ends when its last handle is freed. A shell
  that ends leaves the connection to SFTP; a shell read that finds the
  session broken (the ops' read returns -2) fails every handle with
  "broken" (the terminal used to say "Closed" for it).
- **File requests** (`e200_sftp_req`). Stat and lstat, real path, open
  and read a directory (`.` and `..` skipped; or, for Filer's listings,
  `READDIR_MANY`: as many entries as fit in 32 KB packed as
  `e200_sftp_dirent`, a link's info that of what it points to, with
  `link` set), open for reading or for
  writing (an existing file emptied), read and write up to 32 KB, close,
  set the time, rename (refusing an existing target), replace (over one),
  remove, make and remove a directory. A request is copied into a queue
  of four with its data, and its answer, an `e200_fs_err` with the info,
  name or bytes, waits until taken by its id, so the caller can send
  writes or reads ahead. Files and directories are small handles (eight
  open), valid until closed or the SFTP handle is freed. OpenSSH answers
  most refusals as a plain failure, so after one the worker looks again:
  an existing target is EXISTS (rename, make directory), a directory
  still there is NOT_EMPTY (remove directory). A call that times out (15
  s) or finds the session broken answers LOST: the SFTP channel is then
  in no state to be used, so it is stopped, the queue behind it answers
  LOST and the SFTP handle fails ("broken"), while the shell goes on; a
  new SFTP handle opens SFTP again on the same connection.
- **SFTP on libssh2** (`sim/ssh_sftp.inc`, included by `sim_ssh.c` and the
  device's `hal_ssh.c`). The ops keep their own list of open handles, so
  that stopping SFTP closes what was left. Links are listed as links
  (`E200_FS_LINK`), as the server's directory listing gives them; stat
  follows them. Replace uses OpenSSH's `posix-rename@openssh.com`
  (rename(2) on the server, atomic) where libssh2 has it (1.11.1, the
  device's copy). The simulator's libssh2 1.11.0 lacks it, so there the
  old file is renamed aside to `.NAME.e200old` first and removed after,
  and a cut between the two renames leaves the old file under that name.
  Times go as SFTP version 3's 32 bits. Files are made 0644 and
  directories 0755, less the server's umask.

## SSH on the device

`port/components/e200port/hal_ssh.c` is the simulator's `sim_ssh.c` on
ESP-IDF, built when `CONFIG_ESP200_SSH` is on (the default).

- **Library.** libssh2 is vendored in `third_party/libssh2` and built by
  `port/components/libssh2` with only its mbedTLS backend. ESP-IDF v6.1.1
  ships mbedTLS 4.1.1, whose public API is PSA alone; libssh2 1.11.1 and
  its master branch do not compile against it, so the copy is the head of
  libssh2's unmerged pull request 2284, which moves the backend to PSA.
  That code had been tried only as far as the key exchange, and a key
  login needed three local fixes (the curve sizes, the ECDSA signature's
  wire format, and the algorithm in each private key's PSA policy), listed
  in its README. Move to a release once one has the change.
- **Keys.** mbedTLS has no Ed25519 or curve25519, so the device logs in
  with ECDSA (or RSA in PEM format), and the key exchange is
  ecdh-sha2-nistp256. mbedTLS cannot work out the public key from a key in
  OpenSSH's format, so the `.pub` file goes beside the key. libssh2 reports
  a passphrase that does not open the key and a signature that fails alike
  (-19, "Callback returned error"); a locked key's failure is taken as a
  wrong passphrase and asked again, and the log line has libssh2's message.
  Before the key is tried, `hal_ssh.c` reads its header to know whether it
  is locked, so that the passphrase is asked first.
- **Files.** The key, its `.pub` and the alias file are in the `settings`
  flash partition (`/flash/ssh_key`, `/flash/ssh_key.pub`,
  `/flash/ssh_config`), copied by `tools/device_settings.py` through the
  settings upload, whose header names the file (`<len> <hash> <name>`;
  without a name it is the settings file). Key files are read into PSRAM
  and wiped once used.
- **Memory.** libssh2's allocations go to PSRAM (`libssh2_session_init_ex`);
  the worker's stack stays in internal RAM, as it writes to flash (the
  known-hosts file). The handshake and the login hold the CPU at full speed
  (a PM lock).
- **Network.** While a session is open, short idle does not turn Wi-Fi off
  (`port_power_net_hold`); while files move over it, the CPU stays at full
  speed and deep standby waits (`port_power_transfer`, step 19f). A key that ends idle brings Wi-Fi back and the
  tailnet joins again about 7-15 s later, which the connect retries cover.

Measured 2026-11-25 on the CoreS3-Lite (tailnet build, BLE and I2C keyboard
sources, an ECDSA P-256 key in OpenSSH format with a passphrase, 24 bcrypt
rounds), to OpenSSH 9.6 over the tailnet: the handshake 0.7 s
(ecdh-sha2-nistp256, an ecdsa-sha2-nistp256 host key, chacha20-poly1305);
the key login 5.4 s, nearly all of it bcrypt unlocking the key. Internal
heap at least 23.5 KB free throughout; with the shell open, 32.7 KB free
against 50 KB before, the largest block 15 KB against 31 KB, and about
120 KB more PSRAM in use. The worker's stack kept 8.3 KB of its 16 KB
unused at the deepest (the login), so it could go to about 12 KB.

## Terminal app

The app (`term_app.h`) has a connect screen with a key bar (F10 Login, F9
Close, F3 Font), then shows the emulator below the status row, with no key
bar. Questions while connecting (a new
host key, a password, a passphrase) are printed into the terminal, as
OpenSSH asks them, and answered there; typed secrets are not echoed.

- **Keys.** While the shell runs, every key goes to the remote program,
  the function keys included, because full-screen programs use them. The
  device's commands are then on Ctrl and the same function key: Ctrl+F1
  the list of the device's keys, Ctrl+F3 font, Ctrl+F8 end, Ctrl+F10 back
  to the editor. The session has no key bar, as its labels would name
  keys that go elsewhere; the list (decided 2026-11-25) is how the keys
  are found instead. It covers the terminal with the usual status row
  and key bar (F9 Close), scrolls as the editor's F1 list does, keeps
  every key from the remote program while it shows, and closes with
  Esc, Enter, F9, F10 or Ctrl+F1; before connecting F1 alone opens it,
  as F3 alone is the font there. Ctrl+Space and the Kana
  key switch Japanese input; Ctrl+\\ goes to the remote program (SIGQUIT),
  and Ctrl+@ sends the NUL that Ctrl+Space would. In the questions while
  connecting, F10 is Yes or OK and F9 No or Cancel; after the session,
  Enter or F10 goes back to the connect screen and Esc or F9 to the editor.
- **Japanese input** uses its own `e200_ime` on the editor's converter.
  The text being composed is drawn over the terminal at its cursor and
  the candidate row below it (above on the last row); settled text is sent
  as typed text. Ctrl and Alt chords go to the remote program while
  nothing is being composed.
- **Size.** The terminal takes everything below the status row (the screen
  with no key bar, also while the connect screen shows, so that its size
  does not change on connecting) and follows font changes; the remote
  side is told.
- **With the editor.** `e200_app` holds the terminal app and passes keys,
  drawing and ticks to it while it shows. The session is ticked while the
  editor shows too, so the remote side never stalls. Closing the window
  goes through the editor's question about unsaved changes.
- The candidate row is shared with the editor through `ime_ui.c`.

## Known limits

- Host patterns (`*.example.org`) other than `Host *` are not matched.
- One shell and one SFTP channel per host, on one connection. No port
  forwarding, agent forwarding or X11, and no ssh-agent on the simulator.
- No keepalive: a connection carrying only SFTP and left idle does not
  notice a dead network until its next request, which then waits the full
  15 s before answering LOST.
- SFTP on the device builds but has not been run on the board yet (19f);
  libssh2's SFTP over the PSA-based mbedTLS copy is untried there.
- On the device: no Ed25519 keys or curve25519 key exchange (mbedTLS), one
  key on the board, and libssh2 from an unmerged pull request with local
  fixes. Only ECDSA P-256 login has been tried there; RSA keys and
  password login have not.
- No mosh-style resilience: a dropped connection ends the session.
- No locale is sent (no `LANG`): the remote side's own setting applies,
  which is UTF-8 on an ordinary server. Without it, programs such as vi
  show Japanese as escaped bytes. Sending one was left out because no
  single name (`C.UTF-8`, `en_US.UTF-8`) exists on every system.
- Password login on the live test is not exercised (it needs PAM); the
  stand-in covers the client's side of it.
- Resizing does not reflow text and clears the scrollback.
- No mouse reporting, no colours, no italic, blink or strike-through, no
  double-width lines, no character sets besides ASCII and line drawing.
- Ambiguous-width characters are always narrow; a remote set up for
  ambiguous-wide (common with older Japanese setups) will misplace text.
