# Keyboard hardware

Written for people working on ESPuur200's code or hardware.

The folders in `hardware/` hold the designs, each with a README: [the own device's two boards and their parts](../../../hardware/own_device/README.md), [the keyboard board's switch grid](../../../hardware/keyboard_pcb/README.md), [the HP 200LX's keypad](../../../hardware/keyboard_pcb/hp200lx_keypad.md), [cases](../../../hardware/case/README.md), [the phone keyboard](../../../hardware/phone_keyboard/README.md) (the same keyboard board in a folding case that holds a phone) and [the joining plate](../../../hardware/plate/README.md).

The owner built two HP 200LX-style keyboards in 2024, neither finished
(first prototypes only). They are not designs to copy; they show what the
owner tends to want, which the keyboard's own hardware (K8 and after)
should weigh.

| | Choc version | 5×5 version |
|---|---|---|
| Keys | 88 Kailh Choc v1, 15 × 6, 15.4 mm pitch, 3D-printed keycaps | 83 6×6 mm SMD tactile switches, 14 × 6 and an on/off key, 10.6 mm pitch |
| Board | 231 × 92 mm, two layers | 152 × 68 mm, two layers (the 200LX is about 160 × 86) |
| Controller | Feather nRF52840 Express, every row and column on a GPIO | XIAO nRF52840, most rows and columns on a PCF8575 I2C expander |
| LEDs | Status and indicator LEDs on a PCA9685 (I2C PWM) | A backlight LED under every key on one PCA9685 channel, Fn and Shift indicators |
| Other | Three slide switches; case with a tilt base, side walls and a leather bottom | TrackPoint on PS/2 (5 V charge pump that can be switched off, level shifters), rotary encoder with push, LiPo connector, Qwiic (I2C) connector, power slide switch |
| Firmware | CircuitPython and KMK, BLE | The same; Mac layout with 英数 and かな beside Space, a Fn layer with the USB and BLE controls; deep sleep on a pin tried |

Both are grid layouts with 15 or 14 columns. The Choc version's printed
face plate puts the shifted symbols and the Fn functions above each key in
two colours, as the 200LX does (orange for shifted, blue for Fn): F11,
F12, Insert, Print Screen, Caps Lock, Page Up and Down, Home and End on the
arrows, off, brightness and volume.

Tendencies: the nRF52840 on a XIAO-sized module, which the firmware plan
already uses; I2C for every helper chip, which suits the I2C link to the
ESP32-S3; a hard power switch; indicator and backlight LEDs; a pointing
device and an encoder; Fn legends printed 200LX-style; Japanese input keys
next to Space; parts that can be hand-soldered (0805) and boards made by
JLCPCB. If the matrix goes through an I2C expander again, ZMK's support for
scanning through it needs checking first, and the expander must leave pins
for the mode switch and the interrupt line.

**The 5×5 version under ZMK (shield `lxm5x5`, 2026-12-06).** The
prototype runs this repository's ZMK as a BLE (and USB) keyboard:
`tools/zmk.py flash --shield lxm5x5`, built in `keyboard/build-lxm5x5`.
The pins come from its board file (the schematic's netlist has a column
too many) and its KMK firmware: the matrix's diodes have the anode on the
row, rows 0-2, 4 and 5 and columns 0-10 are on the PCF8575 (0x20), row 3
and columns 11-13 on D1, D6, D9 and D0. ZMK scans it with its own matrix
driver, `col2row` with every pin active low (columns sunk one at a time,
rows read with the expander's weak pull-ups), polled every 10 ms because
the expander's INT is not connected; a scan is about 40 I2C transfers at
400 kHz. Zephyr's `pcf857x` driver cannot do this (it writes 0 to a pin
configured as an input, which on this chip drives it low, and refuses the
pull-up flag), so the module has its own small GPIO driver for the chip
(`src/pcf8575.c`, compatible `e200,pcf8575`). The PCA9685 (0x40) comes
out of reset with its outputs pushed and low, which lights the Fn, Shift
and ON LEDs (wired from the battery to the pins), and asleep it holds every
output in its off state, which is that same low: the first version, which
put the chip to sleep with the outputs as they come from reset, kept all
three lit whenever no LED was meant to be. `src/pca9685_indicators.c`
therefore makes the outputs open-drain and inverted (MODE2 INVRT, OUTDRV
clear), so that off is floating and on sinks: it lights the ON LED for a
second at start, the Fn LED while the Fn layer is on and the Shift LEDs
while a Shift is in the report, and puts the chip to sleep (it draws
milliamps awake) while all are dark. The backlight's BSS138 gate has a 10 k
pull-down, so its floating channel keeps it off; open-drain outputs could
not light it. A press of the ON key (D10 to ground) sends the ESPuur200's standby key
and turns the keyboard off (`e200,behavior-standby` through a sideband
kscan, [Dev-Keyboard-Firmware](Dev-Keyboard-Firmware.md), "The ON key";
until 2026-12-18 a 2 s hold, ZMK's soft off alone), and a press wakes it. EN5V
(NFC1) is held low, so the TrackPoint's charge pump stays off; the
TrackPoint, the encoder and the backlight are not used. The keymap is the
KMK firmware's Mac layout with Fn momentary instead of a toggle, ESPuur200's
app keys on Fn+1-0, - and = (as in `e200_test`), the KMK firmware's
output, bond, restart and bootloader keys on Fn+Q-T, BLE profiles on
Fn+A-G, PgUp, PgDn, Home and End on Fn and the arrows, and Ctrl+Alt+R
(the e-paper's full refresh) on Fn+Space. The command port
is in (`zmk.py st`, `tap`, `uf2`), so the tools reach it as they reach the
bench XIAO; its USB and BLE name is "ESPuur200 LXM5x5". The KMK files on the
XIAO's CircuitPython drive were saved before the first flash.
Checked 2026-12-06: both chips answer, the matrix scans with no I2C
errors and no phantom keys, it pairs with the dev machine's BlueZ (an input
device made from its HID service) and keys pressed through the keymap go
out over BLE without errors. The owner's presses all reached the expected
positions, the Fn layer included, and the ON key's hold took the keyboard
off USB and a press brought it back (seen in the log; with the first LED
driver nothing on the board showed it).

**The keyboard board's parts (decided 2026-12-12).** The owner settled
the open choices below. The switch is the SKRWAEE030, on the 14 × 6 grid
of `hardware/keyboard_pcb`, with the candidate layout's 83 keys as they
are: Caps and Enter 1u, left Shift two 1u keys, three 1u keys around Space
(mouse buttons or Space). The controller is the Raytac MDBT50Q-P1MV2, with
a 32.768 kHz crystal outside it. There is no TrackPoint and no encoder.
The board has backlight and indicator LEDs, the Off / I2C / Wireless
slide switch, the battery with a fuel gauge, and USB-C. It is one of two
boards, and a wire harness through the hinge joins it to the display board
with the ESP32-S3 and the 5.79-inch e-paper panel. No test board comes
first. The two boards' blocks, pins, harness and bill of materials are in
[`hardware/own_device`](../../../hardware/own_device/README.md). The
keyboard board's schematic (KiCad 10, four sheets) is made by a Python
script that also checks KiCad's netlist against the circuit it describes
and against the bill of materials
([`hardware/keyboard_pcb`](../../../hardware/keyboard_pcb/README.md)); the
display board's is made the same way
([`hardware/display_pcb`](../../../hardware/display_pcb/README.md)), with
the code both share in
[`hardware/kicad_gen`](../../../hardware/kicad_gen/README.md).

**Tools and suppliers (decided 2026-11-23).**

- Schematic and board layout in KiCad.
- Boards made and assembled by JLCPCB. Parts are chosen from JLCPCB's
  parts library (jlcpcb.com/parts): Basic parts first, then Extended parts
  in stock (each Extended part type adds a setup fee to an assembled
  order). Parts JLCPCB does not list come from LCSC.
- Helpers to try: `kicad-jlcpcb-tools` (BOM and placement files for
  JLCPCB, part search), `easyeda2kicad.py` and `kicad-lcsc-manager`
  (symbols, footprints and 3D models from LCSC part numbers), SKiDL
  (schematics written in Python), and the `@jlcpcb/mcp` server for part
  searches.
- Mechanical parts (case, keycaps, plates) in Python with build123d, and
  SolidCraft (solidcraft.io), a CAD program with an MCP server built in.

**Key switch under consideration (2026-11-24): Panasonic EVQQ2B03W**
(LCSC C79178). A light-touch switch said to be of better quality than the
cheap 6×6 tactile switches of the 5×5 prototype: 0.25 mm travel, 0.5 N,
3.1 mm tall, a φ3 mm plunger, rated for 2,000,000 cycles; body 6.5 × 6.0
mm, J-bent terminals 6.6 mm apart. Panasonic's land pattern for reference
spans 10.0 × 5.0 mm (pads 3.2, 3.6 and 3.2 mm across, 4.0 mm between
rows), wider than the body.

- Pitch. With the reference pads along the row, the tightest pitch is
  about 10.5 mm (0.5 mm between neighbouring pads); front to back the body
  would allow about 7 mm, so the keycap decides. At the 5×5 prototype's
  10.6 mm, 14 × 6 keys take 148.4 × 63.6 mm, about 152 × 68 mm with a 2 mm
  edge (10.5 mm: about 151 × 67; 11 mm: about 158 × 70), inside the
  200LX's width of about 160 mm. The controller, the on/off key and any
  encoder or pointing device are extra, under the keys or beside them.
- Room on the board. At 10.6 mm only about 0.6 mm is left between the pads
  of neighbouring switches in a row, which reflow at JLCPCB handles but
  which leaves no place there for the matrix diodes and LEDs (the 5×5
  board had them between switches). They go in the strip of about 4.6 mm
  between rows or on the back. Turning the switch 90° puts the 10 mm front
  to back and frees room in the row. Pads trimmed towards the 6.6 mm
  terminals (about 8 mm overall) would still reflow and free room too.
- Keycaps sit on the φ3 mm plunger, so they need a socket or glue joint
  for it rather than the 6×6 switch's stem.

**Key switch chosen on 2026-12-01: ALPS Alpine SKRWAME030
(LCSC C19724052), a metal dome switch,** in place of the EVQQ2B03W above; since 2026-12-27 its twin SKRWAEE030 (table below).
A metal dome may give a click closer to the 200LX's
than a tactile switch. KeebDeck Basic (github.com/solderparty/keebdeck_basic_hw)
shows a simple stack with metal domes under a silicone keypad, but its
domes are a sheet made to its own layout, which is hard to have made for
another layout. The SKRW is a single dome switch placed like any SMD part:
3.7 × 3.7 × 0.35 mm, 0.15 mm travel, "sharp feeling type", reflow at most
twice.

| Model | Force | Rated life | Supply |
|---|---|---|---|
| SKRWANE030 | 1.27 N | 1,000,000 | not on LCSC when looked up; datasheet on DigiKey |
| SKRWAME030 | 1.57 N | 1,000,000 | LCSC C19724052 (chosen first; 3 in stock in December 2026) |
| SKRWAEE030 | 1.57 N | 500,000 | LCSC C110294 (chosen since 2026-12-27: the same drawing, land pattern and travel, and in stock) |
| SKRWADE030 | 2.35 N | 50,000 (Alps; JLCPCB's page says 500,000) | LCSC, JLCPCB C110290 |

- Force. All are much stiffer than the EVQQ2B03W's 0.5 N, and a keycap with
  a nub over the dome passes the force through unchanged. Whether 1.27-1.57
  N feels like the 200LX or tiring is the first thing to try. The ADE030's
  2.35 N and (by Alps) 50,000 presses rule it out for typing keys; at most
  for the on/off key.
- Room on the board. At 10.6 mm pitch about 7 mm is left between switches,
  so the diodes and backlight LEDs go beside each key again, as on the 5×5
  board, and the EVQQ2's pad crowding goes away.
- Keycaps carry the design. Alps asks for stemless types to be pressed at
  the centre and warns that a hinged actuator shifts the activation point,
  so a cap of about 10 mm over a 3.7 mm dome needs a nub over the dome's
  centre (the datasheet's operating range is a 0.7 mm circle, so the nub
  must be within about 0.35 mm of it), guidance that keeps it level when
  pressed off centre, and
  something to hold it, as the dome's 0.15 mm stroke does not. The custom
  part moves from the dome sheet to the keypad: a cast silicone mat with
  nubs (KeebDeck's stack with single domes), or a printed face plate with a
  guide per key and caps with a nub and a retaining lip.
- Assembly. No washing, no flux on the switch's top and no flux on the
  board before soldering (flux under a dome kills the click), so one reflow
  pass at JLCPCB with the switches in it. The footprint in
  `hardware/keyboard_pcb` is drawn from the land dimensions in the
  datasheet on DigiKey (four 0.6 × 0.65 mm pads at x ±1.55, y ±1.375 mm;
  pins 1-3 and 2-4 joined inside), as EasyEDA's could not be downloaded;
  check it against EasyEDA's, and the AME030's JLCPCB part number, before
  ordering. The force-stroke curve is members-only.
- Debounce. The datasheet leaves bounce to the firmware per model; ZMK's
  debounce settings may need a look once real switches are on a board.

Planned as the next step, then dropped on 2026-12-12 in favour of the full boards: a small test board, for example one row at 10.6 mm pitch with
AME030 (and ANE030 if it can be had) beside EVQQ2B03W, with one or two
keycap designs printed in build123d, pressed side by side with the owner's
200LX. `hardware/keyboard_pcb` already has the 83 switches on the 5×5
board's grid and outline (no circuit yet) and a 3D assembly with the
Waveshare 5 inch display beside it.

Keypad (2026-12-02, `hardware/keyboard_pcb/keypad.py`): one printed part
(PA11 or PETG) after the 200LX's, whose keypad is one moulding with each
key hung from the frame by two thin strips at its front edge, the stem
under its rear edge over the contact, and the top rising toward the rear.
Modelled the same way over the SKRW, with the stem over the switch's centre.
A beam estimate puts the click at about 1.9 N pressed at the rear edge and
2.5 N mid-key, with about 0.12 mm of stroke mid-key against the 200LX's
0.5 mm (the 200LX's dome is a plastic dome sheet, softer and longer than
the SKRW). Stroke, printing and fixing are open; see the folder's README.
The 200LX's keypad, layer by layer, with the teardown it comes from:
`hardware/keyboard_pcb/hp200lx_keypad.md`.

**The 200LX's pitch and gaps (decided 2026-12-13).** Measured on a 200LX's
key moulding, the 200LX's keys are about 10.5 mm apart across and 10.0 mm
front to back, with key tops about 7.0 × 4.4-4.8 mm and 3.5 mm between
them across (`hardware/keyboard_pcb/hp200lx_keypad.md`, "Size measured on
a 200LX"). The owner moved the grid from the 5×5 prototype's 10.6 × 10.1
mm to 10.5 × 10.0 and the key tops to 7.0 mm across, for the 200LX's
3.5 mm gap, which keeps a finger off the next key when touch typing. In
the same change Enter became 1.5 keys wide, filling the home row's half
gap at the right; Caps stays 1u, so the half gap after it stays as a mark
for the left hand, and Space stays three 1u keys. The decision of
2026-12-12 above is otherwise unchanged.

**The key's shape after the 200LX's (2026-12-13).** From photographs of
the 200LX's key moulding from below: its stem touches the key top's rear
face, and two pillars at the rear corners stop the key just past the
click. The keypad does the same, so its key tops sit 0.5 mm further
towards the user over the switches. The key tops stay solid rather than
moulded cups, which a print's top surface would not take as well. The
board's parts moved out from under the moving parts: each key's LED and
resistor into the opening between its strips, where the backlight shines
up, and its diode under the frame's bar beside the key top, in a pocket
in the frame's underside (`hardware/keyboard_pcb/README.md`, "Keypad").

**Cover sheet and legends (2026-12-14).** A clear PET sheet (OHP film,
0.10 mm) lies on the keypad's frame under the top case's deck, with a
hole round each key top, and carries the labels round the keys on a black
ground as the 200LX does: Shift's characters and the Fn layer's names
behind the keys, HP Calc's functions in front of the Z row, panels behind
the F-key groups. It is laid on the keypad and printed with the key tops
in one UV inkjet job, so the ink registers to the keys. The legends come
from the keymap (`hardware/keyboard_pcb/legends.py`, and its README,
"Cover sheet and legends").

**Key tops out of the case (2026-12-14).** The owner asked for the top
case's opening to stand as far from the key tops as they stand from each
other (3.5 mm across, 5.3 mm front to back), and for the key tops to stand
out of the case's face. The deck is 0.8 mm over the sheet, and the key
tops' front edges are level with it, at the owner's choice: 0.9 to 1.4 mm
above the frame, 0.1 mm lower than the 200LX's, so the rear stands 0.5 mm
out; the lid's bezel has a rim that rests on the base, its face 0.5 mm
over the key tops. The six M2.5 screws go into heat-set inserts (M2.5 × 3)
in the top case's towers, which go down through notches in the board,
their feet just over the bottom case's bosses: the screws clamp the board,
the keypad's frame and the sheet between the bosses and the deck, and the
board also rests on a ledge under its edges and on ten posts between the
parts on its back, so that key presses do not bend it. The
board's rear runs 3.3 mm further back, under the hinge tube, so that the
rear towers stand behind the wider opening; round the front ones the deck
reaches into the opening, 3.0 mm from the key tops, which the owner
accepted there (`hardware/own_device/README.md`, "Case").

**Controller module considered on 2026-11-24 (Raytac MDBT50Q-1MV2; the
-P1MV2, PCB antenna, chosen on 2026-12-12).** An nRF52840 module (10.5 × 15.5 × 2.05 mm, 61 SMD pads,
chip antenna, 48 GPIOs, USB, NFC, certified in the main markets
including Japan) to replace the XIAO on the keyboard's own board. Its pins
are enough for a direct matrix with no expander:

| Use | Pins |
|---|---|
| Key matrix, 14 × 6 (a 15th column for the on/off key and spares) | 20-21 |
| I2C link to the ESP32-S3 and the interrupt line | 3 |
| Mode switch (I2C / Wireless) | 1-2 |
| Indicator LEDs on PWM (Fn, Shift, Caps, power), backlight through a MOSFET | 5 |
| Rotary encoder: A, B, push | 3 |
| TrackPoint: PS/2 clock and data, 5 V enable | 3 |
| Battery voltage (analog) and the divider's enable | 2 |
| Charger status | 1 |
| Optional: the ESP32-S3's RESET and G0 and a UART, as the bench XIAO has | 4 |
| Total | 38-40, 42-44 with the optional pins, of 48 |

USB, VBUS and SWD have pins of their own. Driving the LEDs from the
nRF52840's PWM drops the PCA9685, and with it a second I2C bus (the one
link to the ESP32-S3 is a target). To check before choosing it:

- Pins with limits (from the nRF52840's datasheet, to be confirmed against
  Raytac's spec): P0.00 and P0.01 go to a 32.768 kHz crystal if one is
  fitted (whether the module has one is not on its page; a crystal is
  better for BLE timing and sleep current); P0.09 and P0.10 are NFC and
  become GPIOs by a UICR setting, which ZMK supports; P0.18 stays the
  reset; a few pins near the radio are for low-frequency use only, which
  suits a matrix and LEDs; only eight pins (P0.02-P0.05, P0.28-P0.31) take
  analog input. That still leaves some 4-8 spare.
- The module's inner rows of pads may need finer design rules or four
  layers to reach every GPIO; Raytac's footprint and design guide say.
- Supply: LCSC lists the -1MV2 as C5118826 (about US$6.65, out of stock
  when looked up); JLCPCB's library had only the -U1MV2 (u.FL, C2688382)
  and the -P1MV2 (PCB antenna, C5119772). All are Extended parts. If the
  -1MV2 is not stocked, JLCPCB's parts sourcing or the -P1MV2.
- The antenna needs Raytac's copper-free keep-out at the board's edge,
  facing away from the metal plate that joins the keyboard to the
  CoreS3-SE, or the Wireless mode suffers.
- ZMK needs a board definition of the project's own (same chip as the
  XIAO, so the I2C output and the patches carry over).
