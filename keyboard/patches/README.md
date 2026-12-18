# Patches over the pinned ZMK

`tools/zmk.py setup` applies every `*.patch` here, in name order, with
`git am` over the ZMK commit pinned in `../config/west.yml`. Make them
with `git format-patch` in `keyboard/zmk` after committing a change there.
There are four (docs/dev/hardware/Dev-Keyboard-Firmware.md, "Keyboard firmware"): a third
output beside USB and BLE that hands each keyboard report to a hook, a
hook that keeps BLE from advertising, a fresh start of advertising
while no host is connected, and a save of pending settings at soft off.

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
- `0003-ble-adv-refresh.patch`: `CONFIG_ZMK_BLE_ADV_REFRESH` (seconds,
  10 by default, 0 for never). While the active profile has no host
  connected, `ble.c` stops advertising and decides afresh every so many
  seconds, as it does after a disconnection. On the nRF52840, interrupts
  held off for 200 us or more just as ZMK starts advertising leave
  Zephyr's controller silent while the host believes it is advertising,
  and a disconnection that never completes leaves ZMK believing a host is
  still there; either way no host could connect again until a restart.
  It also adds `zmk_ble_adv_restart()`, which the module's `bt adv`
  command calls.
- `0004-fix-pm-save-pending-settings-before-soft-off.patch` (the ON key):
  ZMK saves a change of output or BLE profile
  `CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE` later (a minute), so soft off within
  that time lost it. `zmk_pm_soft_off()` now saves both first, through
  `zmk_endpoint_save_pending()` and `zmk_ble_save_pending()`, which call
  the save directly rather than flush the work, as the caller may be on
  the system work queue where the save runs.

## Over ZMK's Zephyr

`tools/zmk.py setup` applies `zephyr/*.patch` the same way over the Zephyr
checkout (its pin is a branch, kept by west as `manifest-rev`). Make them
with `git format-patch` in `keyboard/zephyr`.

- `zephyr/0001-drivers-i2c-twis-pass-the-device-when-suspending.patch`:
  the nRF TWIS driver's suspend called `shim_nrf_twis_disable()` without
  the device, so it did not build with `CONFIG_PM_DEVICE`, which ZMK's
  soft off selects (the ON key's behaviour beside the I2C link).
