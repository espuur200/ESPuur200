# A second USB serial port for tools/ble_keyboard.py; the first stays the
# REPL, where errors from code.py appear. CircuitPython's own BLE workflow
# (file transfer) is switched off: it holds the only advertising set, and
# code.py's advertisement would never go out. Takes effect after a reset.
import supervisor
import usb_cdc

usb_cdc.enable(console=True, data=True)
supervisor.disable_ble_workflow()
