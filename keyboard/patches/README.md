# Patches over the pinned ZMK

`tools/zmk.py setup` applies every `*.patch` here, in name order, with
`git am` over the ZMK commit pinned in `../config/west.yml`. Make them
with `git format-patch` in `keyboard/zmk` after committing a change there.
The plan has two (docs/architecture.md, "Keyboard firmware"): a third
output beside USB and BLE that hands each keyboard report to a hook, and a
hook that keeps BLE from starting. None is written yet.
