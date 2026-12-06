# ADR-0001: ESP-IDF in C, pinned at v6.1.1

Written for people working on ESPuur200's code or hardware.

- **Status:** accepted (2026-11-14); version pin moved to v6.1.1 on 2026-11-16.

## Decision

The firmware uses ESP-IDF in C with its integrated FreeRTOS and no Arduino
layer. The portable core is an ESP-IDF component that takes its source list
and font generation from the same file as the desktop build
(`cmake/e200core.cmake`). ESP-IDF is pinned at v6.1.1.

## Context

ESP-IDF supplies what the core expects of a platform: a file system,
sockets, pthreads and mbedTLS. An Arduino layer would add nothing the core
uses. v6.1's NimBLE HID host skips the HID service's characteristics, so no
BLE keyboard worked on it; v6.1.1 fixes that
([Keyboard sources](../hardware/Dev-Keyboard-Sources.md)).

## Alternatives considered

- **v5.5.6:** a fallback, needing its own check of every component and API.
- **Zephyr:** worth revisiting if other microcontroller families become a
  real requirement.
- **Standalone FreeRTOS:** platform integration work with no current
  benefit.

## Consequences

Some headers the desktop has are missing (`<sys/poll.h>`, not `<poll.h>`),
and the core builds with ESP-IDF's `-Werror`. Vendored components
(MicroLink, libssh2) are checked against the pinned version before each
upgrade. Details: [Port layer](../hardware/Dev-Port-Layer.md).
