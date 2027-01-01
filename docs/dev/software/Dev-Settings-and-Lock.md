# Settings, keys and lock

Written for people working on ESPuur200's code or hardware.

## Setup app

`app_setup.c` (`setup_app.h`) is the 200LX's Setup for the device: it
lists the settings a user may want to change without the USB console, and
writes them back into the settings file. The Connectivity Pack's Setup
(checked in DOSBox, 2026-12-01) has Display, Printer, Comm, Date/Time and
International; the palmtop's (User's Guide, chapter 21) adds the Owner's
Topcard, sound, memory, battery and sort order. Of those, the date and
time formats, setting the clock, the power timeout and the owner's card
apply here; the system password, which the palmtop set with the DOS
`PASSWORD` command, became the lock (below). Printer, ports, colours,
number punctuation, memory and battery have nothing to set on this device.

- **What it lists**, under headings: Wi-Fi (the four networks, name and
  password); Clock (Date, time; `E200_DATE_FORMAT`, `E200_TIME_FORMAT`,
  `E200_TZ`); Keyboard (`E200_KEYBOARD`, `E200_KEYBOARD_SOURCE`); Power
  (`E200_SCREEN_OFF`, `E200_STANDBY`); Lock (`E200_PASSWORD`,
  `E200_LOCK_AFTER`); Owner (`E200_OWNER_NAME`, `_CONTACT`, `_NOTE`);
  Completion (`E200_COMPLETE`, `OPENROUTER_API_KEY`, `E200_MODEL`); Hub
  (`E200_HUB_URL`, `E200_HUB_KEY`); Tailnet (`E200_TAILNET`,
  `E200_TAILNET_AUTH_KEY`, `E200_TAILNET_NAME`); Display: Brightness,
  only on a target whose `e200_hal_brightness(0)` is 0 or more, the
  16-dot font (`E200_FONT_SMOOTH`, applied with `e200_font_set_smooth16`),
  Rotation (`E200_ROTATION`), only on a target whose
  `e200_hal_display_rotation(-1)` is 0 or more (handed to Setup by
  `e200_setup_app_set_rotation`), and, only on a target whose
  `e200_hal_ink_style(-1)` is 0 or more (the e-paper boards), E-paper
  (`E200_INK`), which `e200_setup_app_set_ink` hands Setup; Sound, only on a target
  whose `e200_hal_volume(0)` is 0 or more: Volume, `E200_TTS_MODEL` and
  `E200_TTS_VOICE`; and last Firmware (below). Brightness and Volume
  (`e200_setup_app_set_levels`) are not in the file: Enter, Left and Right
  step them at once, as their keys do, and the target keeps the level. Setup applies Display's
  settings at once when saved, besides the run loop applying them at start;
  Setup's next draw clears the whole framebuffer, which is the full flush
  a driver needs to put the screen up turned. A choice steps through
  its values (Enter, Space, Left and Right): the power and lock times are
  a few fixed values (30 s to 10 min, 5 min to an hour, 1 min to an hour,
  and Never or At start only); a value in the file that is not one of
  them is shown as it is. Text, keys and networks open a dialog. A value
  typed is checked with `e200_settings_set` on a scratch copy, so the app
  takes what the parser takes; one refused keeps the box open with the
  reason on the status row. An empty text takes the name out of the file,
  for its default. `e200_setup_app_choose` picks a row by its name in the
  file, for the tests.
- **Keys are never shown.** The app reads the file into a scratch
  `e200_settings`, keeps of each key and password (the lock's included)
  only whether it is set, and wipes the copy. The list says `Set
  (hidden)`; the box for a key opens empty with the field shown as stars
  (the dialog's `secret`), and an empty field keeps the stored key. Clear
  takes it out. A key typed is held until saved or dropped, then wiped;
  nothing is logged. The test suite checks that no stored key is anywhere
  in the app's memory. A network's empty password keeps the stored one
  while its name is unchanged; with a new name it means an open network,
  since the old password belongs to another network.
- **The clock** (`I_CLOCK`) is not in the file: its row shows the time
  now (`e200_setup_app_set_clock` gives `e200_hal_unix_time`), drawn
  again as the minute moves on, and its box takes a date and a time in the
  formats in use (`e200_datefmt_parse_date`, `_parse_time`), made a time
  with `mktime` in the time zone set, and sets it at once with
  `e200_hal_set_time`: `settimeofday` and the RTC on the board (the next
  SNTP sync sets both again), an offset on `e200_hal_unix_time` in the
  simulator.
- **The firmware** (`I_VERSION`, `I_BUILT`) is not in the file and only
  shown: `e200_hal_firmware`, handed over by `e200_setup_app_set_firmware`,
  gives the version and the build's day from ESP-IDF's application
  description, and Setup writes the day in the date format in use. The
  simulator and the web demo give NULL, which leaves the part out;
  `E200_SIM_FIRMWARE=VERSION` puts it in the simulator.
- **The time zone** (`E200_TZ`, a POSIX `TZ` rule, which is all newlib and
  picolibc's `tzset` read: there is no zone database on the device) is
  chosen from a list of places (`tzones.c`: about forty, each with
  tzdata's POSIX footer as of 2026 and its offsets for the list, names in
  plain letters rather than `<+03>` to stay within what every libc
  parses), drawn over the app's list (`picking`); Other... opens the text
  box. `settings.c` checks a rule with `e200_tz_valid` (names, offsets,
  `Mm.w.d`, `Jn` and `n` dates with times), so a zone name such as
  `Europe/Paris`, which `tzset` would quietly take as UTC, is refused.
  The clock's row and box add the zone's abbreviation (`strftime` `%Z`).
  Like the other settings it is used after a restart; the clock box until
  then works in the zone running, which it names. Rules hold for today's
  dates only: times before a country's last change of rules show with
  today's rule.
- **Writing** (`e200_settings_update` in `settings.c`): the whole file is
  read (64 KB at most), and the first line naming each changed key takes
  its new value (an `export ` prefix kept), later ones are dropped, a key
  not there is added at the end; comments, blank lines and unknown names
  stay. A value with blanks at its ends, or quotes at both, is written in
  double quotes, which the loader takes off; a line break is refused, so a
  value cannot add a line of its own. The new file replaces the old in one
  step (`safefile.h`; FAT on the `settings` partition included), mode 600
  on the desktop. The buffer read is wiped.
- **When changes apply**: the board reads the settings at start (Wi-Fi in
  `hal_net.c`, the keyboard in `keyboard.c`, the tailnet, the apps, the
  formats, the power timeouts and the lock in `app_run.c`), so the app
  offers Restart after saving where `e200_hal_can_restart` says the target
  can. The restart checkpoints every app first (the editor's session, so
  unsaved text comes back as after deep standby) and calls
  `e200_hal_restart` (`esp_restart`). The simulator cannot restart: it
  says the settings are used at its next start. Changes not saved wait
  while another app is in front; closing the app (F6 in the launcher, the
  program closing) asks Yes, No or Cancel. When it comes to the front with
  no changes waiting it reads the file again, as the console may have
  replaced it.
- **On the host** it is listed after Filer and opened with S, but has
  `no_app_key`: the app keys count only the apps that have one, so Fn+5
  is still the conversation.
- Not listed: the API URL, the reasoning effort, the completion delay,
  the wrap column, the SSH host and key file, the device name and the
  tailnet's test settings. They stay in the file, kept as they are.

### Date and time formats

`datefmt.c` (`datefmt.h`) holds the date style and the 12 or 24 hour clock
for the whole program; `app_run.c` sets them from the settings at start
(ISO and 24 hours until then, and in the tests). Six styles, the
200LX's choices that give a whole date with the year in four digits, plus
the year-first slash form common in Japan: `YYYY-MM-DD` (the default),
`YYYY/MM/DD`, `DD/MM/YYYY`, `MM/DD/YYYY`, `DD.MM.YYYY`, `DD-MMM-YYYY`. They
are for what a person reads and types: the launcher's clock
(`e200_datefmt_when`; with a two-digit year when the whole date would cut
its title short, as `DD-MMM-YYYY` with a 12-hour clock does on the
CoreS3-Lite), Filer's columns (`_date_short` with a two-digit
year, 8 or 9 cells, and `_time_short`, 5 or 6: the time column drops
sooner on a narrow window), Calc's calc line and Date Arithmetic, the lock
screen and Setup's clock. Dates in files for programs (conversation logs,
capture stamps, `rnote` names) stay ISO whatever the choice.

Calc follows HP Calc, which takes its date numbers from the 200LX's Setup:
`e200_datefmt_set` sets `e200_dec_set_date_order`, and `decmath.c` reads
and makes dates as YYYY.MMDD, DD.MMYYYY or MM.DDYYYY (six places shown on
Date Arithmetic's screen for the last two). Date Arithmetic, the Solver's
DATE, DDAYS and CDATE all go through `e200_dec_date_split` and `_make`, so
they follow together. Dates kept in Calc's state file are numbers, so the file
records the order they were written in (`date_order ymd|dmy|mdy`; a file
without it is year first, as before), and `e200_calc_load` converts DATE1
and DATE2 into the order in use (`e200_dec_date_reorder`). Seen on the
board 2026-12-01: dates saved as 2026.1128 came back as 28.112026 after a
change to `DD-MMM-YYYY`, and back again after the change was undone.

## Lock

`lock.c` (`lock.h`), after the 200LX's password protection (User's Guide
1-4): with `E200_PASSWORD` set, the run loop starts locked, and locks again
after `E200_LOCK_AFTER` minutes without a key (0: only at start) or at
Ctrl+Alt+Enter (the 200LX's ON+Enter, Ctrl+Alt standing in for ON as for
the brightness). Every start asks, so deep standby and the power key,
which end in a start, ask too; short idle does not by itself.

- Every key goes to `e200_lock_key` before the host (after the brightness
  and refresh chords). While locked it takes all of them except Quit (the simulator's
  window) and RecOff (a recording's switch, so that the switch and the
  recording do not disagree after unlocking): printable ASCII is typed,
  Backspace and Esc edit, Enter compares (all of both, whatever differs).
  The screen is `e200_lock_render`'s: the owner's card, the time and the
  password as stars. The apps beneath keep their ticks (sending,
  recordings, completion's replies).
- After three wrong tries each try waits, 5 s doubling to 5 min, keys
  dropped meanwhile; `e200_lock_tick` asks for a redraw as the wait counts
  down. The password is kept in `e200_lock` from the settings (which
  `app_run.c` wipes) and wiped when the run ends; what is typed is wiped
  after each try.
- It is deliberately light: the password is plain in the settings file, on
  the board in `/flash`, and the console can still copy settings, read the
  screen dump and send bench commands. It keeps casual hands off. Scripts
  that type over the console meet the lock like a person does, so a bench
  board should run without a password.
- `sim/main.c`'s screenshot path has the lock too (keys through it, its
  screen while locked), with the formats and the owner's card, so they can
  be seen without a window.

### Owner's card

`E200_OWNER_NAME`, `_CONTACT` and `_NOTE`, after the 200LX's Topcard (name,
title, company, shown when no application was open): on the lock screen,
all three, the name in bold; in the launcher, name and contact on one bold
line above the network's, only when every row of icons still fits.

## Settings and the API key

Settings are `KEY=value` lines in a text file, with `#` for comments, the
same form as a `.env` file:

```
OPENROUTER_API_KEY=sk-or-...
E200_MODEL=openai/gpt-6-luna
```

An optional `export ` prefix and matching quotes around the value are
taken off. Lines that cannot be understood are skipped, and so is a value
that does not fit, keeping the default. `settings.env.example` at the top
of the repository has every name with its default. The core knows these
names (`core/src/settings.c`, one parser for both targets); each is
described in the section given:

| Name | Values (default) | Target | Described in |
|---|---|---|---|
| `OPENROUTER_API_KEY` | the key (none: completion off) | both | this section |
| `E200_MODEL` | a model name (`openai/gpt-6-luna`) | both | Text completion, [Request](Dev-Completion.md#request) |
| `E200_API_URL` | a chat completions URL (OpenRouter's) | both | Text completion, [Request](Dev-Completion.md#request) |
| `E200_REASONING` | an effort, or `off` to leave the field out (`none`) | both | Text completion, [Request](Dev-Completion.md#request) |
| `E200_COMPLETE` | `on`/`off`, `1`/`0`, `true`/`false` (`on`) | both | Text completion, [When a suggestion is asked for](Dev-Completion.md#when-a-suggestion-is-asked-for) |
| `E200_COMPLETE_DELAY_MS` | 0 to 60000 (`400`) | both | Text completion, [When a suggestion is asked for](Dev-Completion.md#when-a-suggestion-is-asked-for) |
| `E200_TTS_MODEL`, `E200_TTS_VOICE` | a speech model and its voice (`google/gemini-3.8-flash-lite-tts`, `Kore`) | both | [Reading aloud](Dev-Read-Aloud.md) |
| `E200_TTS_URL` | an audio/speech URL (OpenRouter's) | both | [Reading aloud](Dev-Read-Aloud.md) |
| `E200_TZ` | a POSIX `TZ` rule, checked (the desktop's; UTC on the device) | both | App launcher; Setup app, "The time zone" |
| `E200_SSH_HOST` | `user@host[:port]` (none) | both | Terminal, [SSH client](Dev-Terminal-and-SSH.md#ssh-client) |
| `E200_SSH_KEY` | a private key file (none) | both | Terminal, [SSH client](Dev-Terminal-and-SSH.md#ssh-client) |
| `E200_WIFI_SSID`, `_2` to `_4` | 1 to 32 bytes (none: offline) | device | Device platform and acceptance gates, "The network" |
| `E200_WIFI_PASSWORD`, `_2` to `_4` | empty, 8 to 63 characters or 64 hex digits (empty) | device | Device platform and acceptance gates, "The network" |
| `E200_KEYBOARD` | `us` or `jis` (`us`) | device | Device platform and acceptance gates, "The keyboard" |
| `E200_KEYBOARD_SOURCE` | `any`, `i2c`, `ble`, `none` (the build's) | device | Keyboard sources |
| `E200_TAILNET` | `on`/`off` (`off`) | device | The tailnet through MicroLink |
| `E200_TAILNET_AUTH_KEY` | `tskey-auth-...` (none) | device | The tailnet through MicroLink |
| `E200_TAILNET_NAME` | a DNS label (`esp200`) | device | The tailnet through MicroLink |
| `E200_TAILNET_TEST` | `host:port` (none) | device | The tailnet through MicroLink |
| `E200_TAILNET_TEST_EVERY` | seconds, 1 to 3600 (`10`) | device | The tailnet through MicroLink |
| `E200_TAILNET_TEST_RELAY` | `on`/`off` (`off`) | device | The tailnet through MicroLink |
| `E200_DATE_FORMAT` | `YYYY-MM-DD`, `YYYY/MM/DD`, `DD/MM/YYYY`, `MM/DD/YYYY`, `DD.MM.YYYY`, `DD-MMM-YYYY`, any case (`YYYY-MM-DD`) | both | Setup app, [Date and time formats](#date-and-time-formats) |
| `E200_TIME_FORMAT` | `24h` or `12h` (`24h`) | both | Setup app, [Date and time formats](#date-and-time-formats) |
| `E200_SCREEN_OFF` | seconds, 0 (never) to 3600 (`60`) | device | Power states |
| `E200_STANDBY` | minutes, 0 (never) to 1440 (`15`) | device | Power states |
| `E200_FONT_SMOOTH` | `on`/`off` (`off`) | both | `e200_font_set_smooth16`, [Architecture overview](Dev-Architecture-Overview.md#smoothed-fonts) |
| `E200_INK` | `crisp` or `soft` (`crisp`) | device (e-paper) | `e200_hal_ink_style`, [Port: CrowPanel 5.79](../hardware/Port-CrowPanel-579.md) |
| `E200_ROTATION` | `0` or `180` (`0`) | both | `e200_hal_display_rotation`; each board's display page |
| `E200_PASSWORD` | printable ASCII, up to 63 (none: no lock) | both | Lock |
| `E200_LOCK_AFTER` | minutes, 0 (only at start) to 1440 (`0`) | both | Lock |
| `E200_OWNER_NAME`, `_CONTACT`, `_NOTE` | up to 63 bytes each (none) | both | Lock, [Owner's card](#owners-card) |

The simulator reads the device-only names without using them, so one file
serves both. docs/user/User-Getting-Started.md, [Every setting](../../user/User-Getting-Started.md#every-setting), lists them for the user.

The file is kept apart from the notes. The vault is synced to other
machines, so a key stored in it would travel with the notes.

| Target | Location |
|---|---|
| Simulator | `~/.config/esp200/settings.env` (or under `XDG_CONFIG_HOME`), readable by the user only (mode 600); the simulator warns if others can read it. `--config FILE` names another file and `--no-config` reads none. |
| Device | `/flash/settings.env`, in the `settings` FAT partition on internal flash. `tools/device_settings.py` writes it over the USB console (see "Device port: settings and the key"). |

- The hardware layer names the file, as it names the vault root. The core
  reads it with the C standard library, so one parser serves both targets.
- `OPENROUTER_API_KEY` in the environment takes precedence over the file.
- The Setup app (above) writes the file on the device and in the
  simulator; `tools/device_settings.py` still copies a whole file over the
  console, with the SSH key.
- The key and the Wi-Fi password are never logged and never drawn. It is held by the completion
  client only, and wiped from memory when the client is freed.
- With an `http://` endpoint the key travels unencrypted. That is meant for
  the tests and for a proxy inside a private network.
- Tests use a made-up key and a stub server on the local machine. They
  never contact OpenRouter, and the simulator's own tests run with
  `--no-config`.
- The key should be one made for this device alone, with a spending limit,
  so that a lost device costs little and the key can be revoked by itself.

## The settings upload

Settings upload: the console byte 0x1D followed by `S` starts it
(`settings_upload.c`, `CONFIG_ESP200_SETTINGS_UPLOAD`): a header line with
the length (4 KB at most) and FNV-1a checksum, then the file, which replaces
`/flash/settings.env` through `safefile.c`. The board answers one line and
never sends the file back. A 0x1D not followed by `S` within 100 ms is the
screen dump, as before, and the byte after it is read as a key.

## Settings on the device

The settings upload waits for the board's `[e200-settings ready]` after
its header before it sends the file (settings_upload.c). Until 2026-11-30
it sent everything in one write, and when the board missed the command
byte (still starting) a whole settings file, keys included, was typed into
the open note as keystrokes. Now a missed command costs at most the
header's digits.

On the CoreS3-Lite the settings file lives in the `settings` partition on
internal flash, separate from the SD card that holds the vault. Flash
encryption is not on yet, so anyone with the board can read the key and
the Wi-Fi password out of the flash. For development it is copied over the
USB console with `tools/device_settings.py`, and since 2026-12-01 the
Setup app changes the Wi-Fi networks, the keys and the other settings
it lists on the board itself; whether a finished device also takes them
over USB, and how the SSH key gets there, is not decided. A proxy on a home server that keeps the
key off the device, reached over plain HTTP inside a private network,
remains an option if the handshake or the key on the device proves a
problem; the endpoint URL is already a setting.

The terminal's files go in the same partition: the SSH private key, the
host alias file and the known-hosts file. None of them may sit in the
vault, which is synced to other machines. The key should be one made for
the device alone, so that a lost device is dealt with by taking its public
key out of each server's `authorized_keys`. Entering a passphrase for it
on each connection keeps it useless on a stolen device without flash
encryption. `tools/device_settings.py` copies the key named by
`E200_SSH_KEY`, its `.pub` and the alias file with the settings, and
points the settings and aliases at the board's copy; the board takes one
key.
