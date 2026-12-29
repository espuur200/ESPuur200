# Installing the firmware

Written for people putting ESPuur200 on a board, or bringing one up to date.

The firmware comes ready-made for three boards. You need the board, a USB
cable that carries data, and a computer: either Chrome or Edge on it, with
nothing to install, or the `esptool` command.

## Which file

The files are those of the
[latest release](https://github.com/espuur200/ESPuur200/releases/latest);
older ones are under [all releases](https://github.com/espuur200/ESPuur200/releases).

| Board | First time | Update |
|---|---|---|
| [M5Stack CoreS3-SE](devices/Device-CoreS3-SE.md) | [cores3-full](https://github.com/espuur200/ESPuur200/releases/latest/download/espuur200-cores3-full.bin) | [cores3-update](https://github.com/espuur200/ESPuur200/releases/latest/download/espuur200-cores3-update.bin) |
| [M5Stack Tab5](devices/Device-Tab5.md) | [tab5-full](https://github.com/espuur200/ESPuur200/releases/latest/download/espuur200-tab5-full.bin) | [tab5-update](https://github.com/espuur200/ESPuur200/releases/latest/download/espuur200-tab5-update.bin) |
| [CrowPanel 5.79" e-paper](devices/Device-CrowPanel-579.md) | [crowpanel579-full](https://github.com/espuur200/ESPuur200/releases/latest/download/espuur200-crowpanel579-full.bin) | [crowpanel579-update](https://github.com/espuur200/ESPuur200/releases/latest/download/espuur200-crowpanel579-update.bin) |
| **Address to write it at** | **`0x0`** | **`0x10000`** |

- **Full** is for a board that does not run ESPuur200 yet. It has everything,
  the smoothed fonts included. It replaces the firmware the board came with
  and **erases what ESPuur200 keeps in the board**: the settings, with their
  passwords and keys, and the paired keyboard. On the CoreS3-SE and the
  CrowPanel that includes text not saved yet and what Japanese input has
  learned, which the Tab5 keeps on its SD card. A keyboard paired before has
  to be [paired again](#pairing-a-keyboard-again).
- **Update** is for a board that already runs it. It replaces the program
  only, and the settings, the paired keyboard and the fonts stay. If a
  release's notes ask for the full file, use that.

Neither touches the SD card, where the notes are. Save the open note before
writing either.

The address matters: a file written at the other one's address leaves a board
that does not start until the right one is written. Take the file for your
own board, too; another board's does not work.

To go back to the maker's firmware later, save it before the first install
([below](#saving-the-makers-firmware)).

## From the browser

Chrome or Edge on a computer can write to the board with Espressif's own
page; Safari and phones cannot.

1. Connect the board to the computer with the USB cable.
2. Open [ESP Tool](https://espressif.github.io/esptool-js/) and press
   **Connect**. In the list, choose the board: "USB JTAG/serial debug unit"
   for the M5Stack boards, "USB Serial" or "CH340" for the CrowPanel.
3. Set **Flash Address** to the file's address from the table: `0x0` for a
   full file, `0x10000` for an update. The page suggests `0x1000`, which is
   right for neither.
4. Choose the file you downloaded and press **Program**. Leave **Erase all**
   unticked for an update. A full file takes a minute or two.
5. When it says it is done, press **Disconnect** and restart the board with
   its reset button, or by turning it off and on.

The file goes from your computer to the board; the page does not upload it.

## With esptool

[esptool](https://docs.espressif.com/projects/esptool/) is Espressif's
command for this, version 5 or newer. With Python on the computer:

```sh
pip install esptool
```

There are also [ready-made programs](https://github.com/espressif/esptool/releases)
that need no Python. With the board connected, and no other ESP32 board, in
the folder with the file:

```sh
esptool -b 460800 write-flash 0x0 espuur200-cores3-full.bin          # the first time
esptool -b 460800 write-flash 0x10000 espuur200-cores3-update.bin    # an update
```

It finds the board by itself; `-p PORT` names one (`COM5`, `/dev/ttyACM0`,
`/dev/cu.usbmodem101`).

### Saving the maker's firmware

Before the first install, this reads the whole flash into a file, which takes
some minutes; writing that file at `0x0` puts the board back as it was:

```sh
esptool -b 460800 read-flash 0 ALL factory.bin
```

## Which version is on the board

[Setup](User-Getting-Started.md#setup) shows it at the end of its list (End
goes there), under Firmware: Version, such as `v0.1.0`, which is the
release's name, and Built, the day it was made. Compare it with the
[latest release](https://github.com/espuur200/ESPuur200/releases/latest).

v0.1.0 itself does not have this part yet. For it, or for a board without a
keyboard, connect the board and read the version from it; this restarts the
board, so save your note first:

```sh
esptool -b 460800 read-flash 0x10030 32 version.bin
```

The file holds the version as plain text, with empty bytes after it.

## If it does not work

- **The board is not in the list.** Try another cable: many carry power only.
  On Windows and macOS the CrowPanel may need the driver for its CH340 chip.
  On Linux your user must be allowed to use serial ports
  (`sudo usermod -aG dialout $USER`, then log in again).
- **It does not connect.** Close any other program that uses the port. Then
  put the board in download mode and try again. On the CoreS3-SE, hold the
  reset button for about two seconds until the green LED lights. On the Tab5,
  hold the power button until the green LED blinks fast. After writing,
  restart the board yourself.
- **The board does not start.** Check the file is your board's and the
  address is the table's, then write the full file at `0x0`, which mends
  anything but erases the settings.
- **The Tab5 stays dark.** Two kinds are not supported yet: those with the
  first production run's ILI9881C display, and those whose ESP32-P4 chip is
  revision 3 or newer. Both ways of writing show the chip's revision when they
  connect ("ESP32-P4 (revision v1.3)"); it must be below 3.

`SHA256SUMS` in each release has the files' checksums.

## After the first install

1. **Pair a keyboard.** Put a Bluetooth LE keyboard in pairing mode within two
   minutes of the board starting ([Keyboards](User-Getting-Started.md#keyboards)
   has the others). One that was paired with this board before needs
   [a step more](#pairing-a-keyboard-again).
2. **Put in an SD card** for the notes, formatted as FAT32 (cards larger than
   32 GB are sold as exFAT, which the board does not read, until formatted again).
3. **Add the dictionary** for Japanese input, below.
4. **Set it up** in the [Setup](User-Getting-Started.md#setup) app: the time
   zone, Wi-Fi, the keyboard's layout, all on the board itself. Ctrl+Q closes
   the note and shows the apps, where S opens Setup and Enter opens the one
   chosen (a keyboard with the ESPuur200's Fn keys has Fn+8 for the apps).

### Pairing a keyboard again

A full file erases the board's side of a Bluetooth pairing, but the keyboard
keeps its own. It goes on trying to connect as before, and the board refuses
it each time, so the keyboard seems dead. Clear the pairing on the keyboard
(its manual says how; many have a key for each paired device, which starts a
new pairing when held), then put it in pairing mode.

An update does not touch the pairing.

## The Japanese dictionary

Without it, Japanese input gives kana only. It goes on the SD card, as
`.esp200/dict.bin`. Files whose names start with a dot are hidden on macOS and
Linux, so there it is easiest from a terminal. With the card in the computer,
and its own name in place of `CARD`:

```sh
curl -LO https://github.com/espuur200/ESPuur200/releases/latest/download/espuur200-dictionary.zip
unzip -o espuur200-dictionary.zip -d /Volumes/CARD          # macOS
unzip -o espuur200-dictionary.zip -d /media/$USER/CARD      # Linux
```

On Windows, download
[espuur200-dictionary.zip](https://github.com/espuur200/ESPuur200/releases/latest/download/espuur200-dictionary.zip),
choose **Extract All** and give the card's drive as the folder, such as `E:\`.

Put the card back and restart the board. The dictionary changes rarely, so an
update of the firmware does not need it again.

## Licences

`espuur200-licences.txt` in each release has the licences of the software and
fonts in the firmware; the dictionary's are in its zip, beside it.

## Building it yourself

The firmware can also be built from the source, for these boards and with
your own changes: [Building and testing](../dev/Dev-Building-and-Testing.md#the-firmware).
