# ADR-0002: The keyboard has its own controller on I2C

Written for people working on ESPuur200's code or hardware.

- **Status:** accepted (2026-11-17); the I2C source and the ZMK firmware's
  I2C output are built.

## Decision

The finished device's keyboard gets its own microcontroller, which scans
the keys and sends HID boot-format reports to the ESP32-S3 over I2C with an
interrupt line. The controller is an nRF52840 (prototype board: Seeed XIAO
nRF52840) with ZMK as its firmware and an I2C output added to it.

## Context

- Memory. A BLE keyboard costs the main chip about 57 KB of internal RAM,
  more than half of what is left for MicroLink and SSH. I2C costs
  almost nothing: the driver is already there for the power chips. A USB
  host has not been measured (an estimate is 10-20 KB) and takes the
  ESP32-S3's only USB port.
- Wake-up. The interrupt line can wake the main chip from sleep; a BLE
  radio that is off cannot.
- The keyboard can become its own project: I2C inside this device, BLE and
  a USB cable to any other computer.

## Alternatives considered

For the controller: the nRF54L15 (no USB), the ESP32-C3, C6 and H2 (their
USB port is serial/JTAG only and cannot be a keyboard), and any ESP32, for
the current it draws while holding a BLE connection.

## Consequences

On the main chip every source (I2C and BLE now, a USB host perhaps later)
posts boot reports into the queue in `hal_keys.c`, and `e200_hidkbd`
decodes them all; the settings choose which run. The register frame, the
stand-ins used on the bench and the firmware are in
[Keyboard sources](../hardware/Dev-Keyboard-Sources.md) and
[Keyboard firmware](../hardware/Dev-Keyboard-Firmware.md).
