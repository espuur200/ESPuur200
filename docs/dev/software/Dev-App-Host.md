# App host and launcher

Written for people working on ESPuur200's code or hardware.

The editor, the terminal and the launcher are apps on a small host
(`host.c`): each is a table of functions (key, draw, tick, wants-tick,
checkpoint, asking, reopen, and since step 19a open-file and shown) with
a name and an icon, and a pointer to its
state, and none knows the others. The host sends keys and drawing to the
app in front and ticks every app, so a session behind the editor keeps
running. It keeps the launcher key (Apps), the app keys (App1-App7, the
apps in the launcher's order, past any with `no_app_key`: Setup), Ctrl+F10 (the app used last, from a list it
keeps in the order used) and closing the window. An app's Leave (Esc or F9
on the terminal's connect screen) goes back to the app before it, or to
the one used last if that was closed since.

- **Open and closed apps,** as on the 200LX: every app starts open and
  stays open while another is in front. An app's Exit (the editor's F8
  after its question, or F6 in the launcher, which gives the app the Quit
  key) closes it and shows the launcher; opening it again calls its
  `reopen`: the editor drops the changes the user chose not to save and
  reads the note again at the same place, the terminal goes back to its
  connect screen. Without a launcher (the tests), Exit closes the program.
- **Closing the program asks every open app.** When the window is closed,
  the host gives the Quit key to each open app that has not agreed yet,
  first to last, bringing each to the front. An app with
  nothing to lose agrees at once; the editor asks about unsaved changes and
  the terminal, while a session is there, `End session?`. An answer of no
  stops the closing with that app in front, and the next close asks them
  all again. The host tells a question from an answer by the app's
  `asking` function, and keeps Ctrl+F10 from leaving an app that asks; the
  questions take F9 and F10 only without Ctrl, so that Ctrl+F10 is not
  read as an answer.
- **The app in front comes back** after a restart or deep standby: the
  host writes its name to a small file beside the session (`front.txt`,
  `e200_hal_front_file`) when another app comes to the front, but not while
  closing, and the main loop brings it back at start unless a note was
  asked for. The terminal comes back on its connect screen, since a session
  does not outlive a restart.
- Deep standby checkpoints every app that has something to keep (the
  editor's session). The main loop (`app_run.c`) and the simulator's
  screenshots drive the host; the editor's own tests still drive the
  editor alone.

## App launcher

`launcher.c` follows the Icons View of the 200LX's Application Manager
(User's Guide, chapter 24): a 32 × 32 icon per app with its name below,
the chosen name in inverse and its first letter underlined as the letter
that opens it, [Applications](../../user/User-Keys.md#applications) and the date and time in the status bar,
and the device's state on the lines under the icons: the network in words
(`Wi-Fi -62 dBm  Tailnet up`; the status row has it as icons), then free
and total memory (`102K free / 323K`, as the 200LX's "426K Free / 529K
Total"; on the device the internal RAM, the scarce part) and the battery's
charge from the AXP2101's fuel gauge. Its keys are those of the Application
Manager that apply: Enter or F5 Open, F6 Close, a letter; Esc or F9 goes
back. Add, Edit, Delete, Order, List and paging are left out while there
are two apps.

- Each place is 10 cells and at least 48 pixels wide, so that a 320-pixel
  screen has four in a row and 640 eight, as the 200LX; a short screen
  without a status bar (640 × 200 at 16 dots) shows the title and clock
  in the first row instead.
- What it shows of the device comes through a function the owner gives
  (`e200_launcher_device_status` in `app_run.c` reads the hardware layer:
  `e200_hal_unix_time`, `e200_hal_battery`, `e200_hal_memory`,
  `e200_hal_net_status`), so the launcher needs no hardware layer and the
  tests draw it with fixed values. It is drawn again every 10 s while it
  shows, for the clock.
- **The clock** is set by SNTP (`pool.ntp.org`) once Wi-Fi first comes up
  (`hal_net.c`) and shown in the zone `E200_TZ` gives (POSIX `TZ`; UTC on
  the device without it). It reads `--:--` until then: no real-time clock
  is read yet.
