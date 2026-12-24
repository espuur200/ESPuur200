# Keys

Written for people using an ESPuur200.

The keys that work everywhere, the screen's key bar and status row, and Applications (the launcher). Each app's own keys are on its page: [Editor](User-Editor.md#keys), [Calculator](User-Calculator.md), [Filer](User-Filer.md), [SSH terminal](User-Terminal.md), [Japanese input](User-Japanese-Input.md), [Capture](User-Capture.md), [Asking Hermes](User-AI-Editor.md).

## In every app

| Keys | Action |
|---|---|
| Fn+5 (Sym+% on the Tab5 Keyboard) | The conversation, from any app (F17, the fifth app key). Ctrl+Alt+5 in the simulator. |
| Fn+8 (Sym+& on the Tab5 Keyboard) | Applications, the launcher (below). Ctrl+Alt+8 in the simulator. |
| Fn+9 (Sym+C on the Tab5 Keyboard) | Capture: write something down to deal with later, from any app ([Capture](User-Capture.md)). Ctrl+Alt+9 in the simulator. |
| Fn+0 (Sym+V on the Tab5 Keyboard) | Voice memo: starts recording, and the next press stops it, from any app ([Capture](User-Capture.md)); while a long recording runs, a bookmark. Ctrl+Alt+0 in the simulator. |
| Fn+- and Fn+= (Sym+R and Sym+T) | A long recording on and off (the slide switch planned for the device; [Capture](User-Capture.md)). Ctrl+Alt+[ and ] in the simulator. |
| Fn+1, Fn+2, Fn+3 | Notes, Terminal, Calc: the apps in the launcher's order. Ctrl+Alt+1, 2, 3 in the simulator. |
| Ctrl+Alt++, Ctrl+Alt+- | The display brighter, dimmer (`=` and `_` work too), in every app and question, after the HP 200LX's ON with + and -. Nine levels; the board keeps the level for the next start. The simulator leaves its window as it is. |
| Fn+Space (Ctrl+Alt+R on any keyboard) | E-paper only: a full refresh, which clears the traces earlier text left on the glass; the panel flashes for about two seconds, and what you type meanwhile is kept. In every app and question. On other screens it does nothing. |
| Ctrl+Alt+Enter | Lock now, when Setup has a password (after the HP 200LX's ON+Enter); the password brings it back |
| ON on an ESPuur200 keyboard (the LXM5x5) | Deep standby now, with the note, the cursor and any unsaved text kept, and the keyboard switches itself off; ON again switches the keyboard on. A keyboard on the I2C link wakes the device with it; over Bluetooth the device needs its own wake (the reset button on the CoreS3-SE, MENU on the CrowPanel). On the Tab5 the screen goes off instead. |

In every menu, list and question F10 (or Enter, or Y) is OK and F9 (or
Esc) is Cancel, as in the HP 200LX's dialog boxes. The function keys are
Memo's (HP 200LX Memo, compared in its Connectivity Pack); F6, Memo's
print field, follows a link. In a dialog, Tab and Shift+Tab move between
fields and buttons, Alt and an underlined letter goes to one (the letter
alone outside a field), and Japanese input works in its fields.

## The screen

The key bar at the bottom of the screen labels F1-F10 as boxes without
numbers, grouped as on the HP 200LX so that a key is known by its place:
F1-F4, F5-F8 and F9-F10 in one row on a wide screen; on a narrow one (under
64 columns, such as 320×240 with the 16-dot font) F1-F4 with F9 at the
right, and F5-F8 with F10 under them. An empty box is a key that does
nothing there.

The status row at the top shows the network at its right end, in every app
(the terminal keeps it while a session runs), a Bluetooth keyboard while
one is connected, and on an e-paper device, which keeps its picture while
it sleeps, whether it is asleep:

| Icon | Meaning |
|---|---|
| Bluetooth rune | A Bluetooth keyboard is connected; it goes when the keyboard drops (Setup's Keyboard, Bluetooth, says more) |
| Crescent moon | E-paper only: the screen is "off" (short idle, after `E200_SCREEN_OFF`). Any key brings it back at once, and the key is kept |
| Crescent moon with a "z" | E-paper only: deep standby (after `E200_STANDBY`). A key on the keyboard, or the CrowPanel's Menu button, starts it again, with the note and the cursor where they were; the waking key may be lost |
| Wi-Fi fan, 1 to 3 solid arcs | Up; the solid arcs are the signal (about -70 and -60 dBm between them) |
| Arcs filling in turn | Joining |
| All dotted | Off on purpose: Wi-Fi is off in short idle, and comes back with a key |
| All dotted, crossed out | Lost, or no network found; it keeps trying |
| Solid padlock | The tailnet is up (only with `E200_TAILNET=on`) |
| Hollow padlock | The tailnet is joining, or waiting for Wi-Fi |
| Hollow padlock, crossed out | The tailnet could not start, or needs a login |

There is no Wi-Fi icon when the settings name no network. Applications
(below) shows the same in words, with the signal in dBm.

## Applications

The launcher follows the HP 200LX's Application Manager (its Icons View):
the apps as icons with their names, the date and time in the status bar,
and below the icons the network (`Wi-Fi -62 dBm  Tailnet up`, or `Wi-Fi
...`, `lost`, `off`), then the free memory (as `102K free / 323K`, the
device's internal RAM) and the battery (`Battery 85%`, or `Charging 85%`).
The simulator shows no memory or battery. The clock, in Setup's date and
time formats (the year in two digits when the whole date would cut the
title short), shows `--:--` until the device has set it from the network
or by hand in Setup; `E200_TZ` gives the time zone. The owner's name and
contact from Setup show above the network's line when the icons leave room
for them, as the 200LX's Topcard did.

It opens with Fn+8 on the keyboard (the 200LX's `&...` key; Sym+& on the
Tab5 Keyboard, F20 on any other, Ctrl+Alt+8 in the simulator), from any
app, and Fn+8 there goes back to the app used last. Fn+1 to Fn+7 (F13 to
F19) open the apps in the launcher's order without it: Fn+1 Notes, Fn+2
Terminal, Fn+3 Calc, Fn+4 Filer. Setup has no Fn key (Fn+5 stays the
conversation with Hermes): open it with S in the launcher.

| Keys | Action |
|---|---|
| Arrows, Home, End | Choose an app |
| Enter or F5 | Open it |
| A letter | Open the app whose name starts with it (the underlined letter) |
| F6 | Close it: the editor asks about unsaved changes and the terminal about its session first |
| Esc or F9 | Back to the app used last |
| F1 | Help |
| Alt alone or Menu | The Application Manager's menus: Application (Open, Close, Exit), Quit (back to the app used last), Help |

Apps stay open while another is in front, as on the 200LX: a terminal
session goes on behind the editor. Ctrl+Q in the editor closes it and shows the
launcher; opening a closed app starts it afresh (the editor at its note,
the terminal at its connect screen). The app in front when the device
stops, restarts or goes to deep standby is the one it comes back to.

## The Tab5 Keyboard

M5Stack's Tab5 Keyboard has fewer keys than a PC keyboard; it gives the others with Aa and Sym. How to connect it is on the [CoreS3-SE's page](devices/Device-CoreS3-SE.md#keyboards).

| Key | Gives |
|---|---|
| Aa held | Shift, also with arrows and Tab |
| Aa tapped | Shift for the next key; tapped twice, Caps Lock until the next tap |
| Sym held | the key's second symbol: `? / < > { } \| : " = , ~` |
| Sym + 1 … 0, -, + | F1 … F10, F11, F12 |
| Sym + ↑ ↓ ← → | Page Up, Page Down, Home, End |
| Sym + Del | The screen off now, as after Setup's Screen off; the next key brings it back and is kept |
| Sym + Backspace | Insert |
| Ctrl, Alt | themselves (Ctrl+\\ also switches Japanese input) |

Its two lights are turned off whenever the device finds the keyboard, so
they show nothing, not even Shift or Caps Lock.
