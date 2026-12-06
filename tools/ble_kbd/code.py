# A scripted Bluetooth LE keyboard for testing the device's keyboard host
# (step 13h). CircuitPython on a Seeed XIAO nRF52840, with adafruit_ble in
# lib/. tools/ble_keyboard.py copies this file and boot.py to the board and
# drives it.
#
# It takes lines on the second USB serial port (usb_cdc.data):
#
#   r HEX16    send this 8-byte boot report (modifiers, 0, six key codes)
#   adv 1|0    advertise while not connected (1, the default), or not (0)
#   drop       end the connection (advertising goes on if it is on)
#   forget     drop and erase the bonds
#   reset      restart, as a keyboard switched off and on (the USB ports go
#              away for a few seconds)
#   st         say how things are
#
# and answers each with one line starting with "ok" or "err". Lines it sends
# by itself: "conn", "paired", "disc", "adv". Times are time.monotonic_ns()
# in microseconds. A report can only be sent while connected and paired.
import time

import _bleio
import adafruit_ble
import microcontroller
import usb_cdc
from adafruit_ble.advertising import Advertisement
from adafruit_ble.advertising.standard import ProvideServicesAdvertisement
from adafruit_ble.services.standard.device_info import DeviceInfoService
from adafruit_ble.services.standard.hid import HIDService

NAME = "E200 test keyboard"

# A keyboard only, report ID 1, key codes 0-255 (the default descriptor
# stops at 0x89 and so leaves out LANG1-LANG5).
KEYBOARD = bytes((
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08, 0x81, 0x02,             # modifiers
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,             # reserved
    0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05,
    0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x01,  # LEDs
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x26, 0xFF, 0x00,
    0x05, 0x07, 0x19, 0x00, 0x29, 0xFF, 0x81, 0x00,  # keys
    0xC0,
))

hid = HIDService(KEYBOARD)
info = DeviceInfoService(manufacturer="ESPuur200", model_number="test keyboard")
kbd = [d for d in hid.devices if d.usage_page == 0x01 and d.usage == 0x06][0]
adv = ProvideServicesAdvertisement(hid)
adv.appearance = 961  # keyboard
resp = Advertisement()
resp.complete_name = NAME

ble = adafruit_ble.BLERadio()
ble.name = NAME
if ble.advertising:  # left over from before a soft reload
    ble.stop_advertising()
serial = usb_cdc.data
want_adv = True


def us():
    return time.monotonic_ns() // 1000


def say(text):
    serial.write((text + "\n").encode())


def connection():
    conns = ble.connections
    return conns[0] if conns else None


def drop():
    for c in ble.connections:
        c.disconnect()


def command(line):
    global want_adv, advertising
    parts = line.split()
    if not parts:
        return
    cmd = parts[0]
    c = connection()
    if cmd == "r" and len(parts) == 2 and len(parts[1]) == 16:
        if not c or not c.paired:
            say("err not connected")
            return
        t0 = us()
        kbd.send_report(bytes.fromhex(parts[1]))
        say("ok %d %d" % (t0, us()))
    elif cmd == "adv" and len(parts) == 2:
        want_adv = parts[1] == "1"
        if not want_adv and ble.advertising:
            ble.stop_advertising()
            advertising = False
        say("ok")
    elif cmd == "drop":
        drop()
        say("ok")
    elif cmd == "forget":
        drop()
        if ble.advertising:
            ble.stop_advertising()
            advertising = False
        _bleio.adapter.erase_bonding()
        say("ok")
    elif cmd == "reset":
        say("ok")
        time.sleep(0.1)
        microcontroller.reset()
    elif cmd == "st":
        say("ok %s %s adv=%d want=%d %s" % (
            "conn" if c else "none", "paired" if c and c.paired else "-",
            advertising, want_adv, ble.address_bytes))
    else:
        say("err " + line)


was_conn = was_paired = advertising = False
buf = b""
if serial is None:
    print("no data port: boot.py has not run (reset the board)")
while True:
    c = connection()
    if c and not was_conn:
        say("conn %d" % us())
    if c and c.paired and not was_paired:
        say("paired %d" % us())
    if not c and was_conn:
        say("disc %d" % us())
    was_conn = c is not None
    was_paired = bool(c and c.paired)
    if c:
        advertising = False  # a connection ends connectable advertising
    if not c and want_adv and not advertising:
        # ble.advertising can stay True after the advertisement turned into
        # a connection, and then nothing would go out: stop it either way.
        if ble.advertising:
            ble.stop_advertising()
        ble.start_advertising(adv, resp)
        advertising = True
        say("adv %d" % us())

    if serial is None:
        time.sleep(1)
        continue
    n = serial.in_waiting
    if n:
        buf += serial.read(n)
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            try:
                command(line.decode().strip())
            except Exception as e:  # keep running; say what went wrong
                say("err %r" % e)
    else:
        time.sleep(0.001)
