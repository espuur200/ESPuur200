# Simulator

Written for people using an ESPuur200.

The simulator runs the device's software on a PC (Linux; it has also been built on macOS), in a window that shows the panel. How to build it is in [Building and testing](../dev/Dev-Building-and-Testing.md).

The window shows the screen's four shades as the LCD boards show them:
black, dark grey (dimmed text, such as a suggestion or a menu item that
cannot be chosen), light grey (a menu's shadow) and white. `--colour`
gives it a full-colour framebuffer instead, as on a board built in colour;
the screens look the same, as nothing uses colour yet.

```sh
./build/esp200-sim notes.md                     # edit a file on a 640x200 panel
./build/esp200-sim --display 640x480 notes.md   # another built-in panel
./build/esp200-sim --display 800x480 notes.md   # the 5 inch test board: 100 x 30 cells
./build/esp200-sim --display 800x480 --font 12 notes.md   # 133 x 40 cells
./build/esp200-sim --display 320x240 notes.md   # the CoreS3-Lite: 40 x 15 cells
./build/esp200-sim --display 1024x600 notes.md  # any WIDTHxHEIGHT works
./build/esp200-sim --font 10 notes.md            # 10-dot font: 128 x 20 cells on 640x200
./build/esp200-sim --font 8 notes.md             # 8-dot font: 160 x 25 cells
./build/esp200-sim --root vault vault/Home.md    # a note inside a vault folder
./build/esp200-sim                              # edit untitled.md
./build/esp200-sim --demo                       # display demo instead of the editor
./build/esp200-sim --colour notes.md             # a full-colour framebuffer
./build/esp200-sim --no-fonts notes.md           # the bitmap fonts only
./build/esp200-sim --list                       # list the built-in panels
./build/esp200-sim --help
```

With the smoothed fonts made (`build/fonts.bin`, see [Building and
testing](../dev/Dev-Building-and-Testing.md)), the simulator offers them
as the device does: View, Character Size lists 20 to 32 dot for the
note's text, and Setup's 16-dot font (`E200_FONT_SMOOTH` in the
`--config` file) chooses the smoothed or the bitmap font at 16. It takes
`fonts.bin` from `~/.local/share/esp200` if there is one there, or else
the build's; `--fonts FILE` names another, and `--no-fonts` leaves the
bitmap fonts only. `--font` sets the size of the whole screen and takes
only the bitmap sizes, 8 to 16.

To capture a screen without opening a window, use `--screenshot`. Add
`--keys` to press keys first and capture the screen that results:

```sh
./build/esp200-sim --screenshot shot.png notes.md
./build/esp200-sim --screenshot shot.png --keys 'Alt f f Down Enter' --root vault vault/Home.md
./build/esp200-sim --screenshot shot.png --keys 'Ctrl+End "some text" Enter Shift+Left*4' notes.md
./build/esp200-sim --screenshot shot.png --net lost,joining notes.md
./build/esp200-sim --screenshot shot.pbm notes.md
```

A name ending in `.png` gives a PNG with the screen's four shades, 2 bits
a pixel, or 8-bit RGB with `--colour`. Any other name gives a PBM in black
and white, with the greys as patterns, which is what the boards show until
their drivers show grey: dark grey with every third pixel left out along
the diagonals, light grey as a checkerboard.

`--net WIFI[:DBM][,TAILNET]` sets what the status row shows of the network
([the status row](User-Keys.md#the-screen)): WIFI is `up`, `connecting`, `lost`, `off` or `none`, DBM the
signal while up (`up:-75`), and TAILNET `up`, `joining` or `failed`. The
default is `up:-50` with no tailnet. The simulator uses the desktop's
network either way, but the editor counts as offline unless WIFI is `up`.

The simulator has no Bluetooth keyboard, so Setup leaves its Bluetooth row
out. With `E200_SIM_BLE=NAME` in the environment it has a pretend one of
that name, paired and connected: Forget forgets it, and Pair new opens the
two-minute window that no keyboard comes into, the one paired coming back
after it (`E200_SIM_BLE='ZMK Keyboard' ./build/esp200-sim --screenshot
shot.png --keys 'Apps s Down*10 Enter' notes.md` shows its box).

Reading aloud plays on the desktop's speakers, in the windowed mode only.
With `E200_SIM_SPEAKER=FILE` in the environment the samples go to that file
instead, as raw 16-bit mono at the rate the server gave (24 kHz for
Gemini), before the volume, and at the speed they would be heard.

It is no firmware either, so Setup has no Firmware part, unless
`E200_SIM_FIRMWARE=VERSION` in the environment gives it a version to show;
the day is the one the simulator was built.

A key script is words separated by spaces: a key name (`F4`, `Enter`,
`PgDn`), a key with modifiers (`Ctrl+S`, `Shift+Down`), one character (`a`,
`Space`), text in double quotes, or any of these followed by `*N` to repeat
it. The keys act for real, so a script that saves, or that moves to another
note after editing, writes to the file.

In a key script for `--screenshot`, the word `Wait` waits for a suggestion
to arrive, so `--keys '"Dear Tom," Wait'` captures the ghost text. This
makes a real request with your key.

The simulator's keys are the device's; where the device has a key a PC keyboard lacks (Fn), [Keys](User-Keys.md) gives the simulator's stand-in.
