# Patches over the pinned ZMK

`tools/zmk.py setup` applies every `*.patch` here, in name order, with
`git am` over the ZMK commit pinned in `../config/west.yml`. Make them
with `git format-patch` in `keyboard/zmk` after committing a change there.
The plan has two (docs/dev/hardware/Dev-Keyboard-Firmware.md, "Keyboard firmware"): a third
output beside USB and BLE that hands each keyboard report to a hook, and a
hook that keeps BLE from advertising.

- `0001-endpoints-external-output.patch` (K2): `CONFIG_ZMK_ENDPOINT_EXTERNAL`.
  While the module's `zmk_endpoint_external_active()` returns true,
  `endpoints.c` hands keyboard and consumer reports to the module's
  `zmk_endpoint_external_send_keyboard()` and `_consumer()` instead of USB
  or BLE, and drops mouse reports; a change of the selected endpoint (a
  USB cable, a BLE connection) then leaves the reports alone instead of
  clearing them. ZMK's selected endpoint is left as it
  is (USB, BLE or none), so its indicators and Studio still show that.
- `0002-ble-hold-off.patch` (K3): `CONFIG_ZMK_BLE_HOLD_OFF`. While the
  module's `zmk_ble_hold_off()` returns true, `update_advertising()` does
  not advertise, so no host connects. Bluetooth stays enabled: Zephyr's
  `bt/` settings handlers must run after `bt_enable()`, and ZMK loads
  every setting at start-up (skipping `bt_enable()` halted the chip).
