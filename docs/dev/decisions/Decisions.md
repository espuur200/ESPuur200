# Decisions

Written for people working on ESPuur200's code or hardware.

Architecture decision records: what was decided, why, what else was
considered, and when to revisit. A record is not rewritten when things
change; a new one supersedes it.

| Record | Decision |
|---|---|
| [ADR-0001](ADR-0001-ESP-IDF-in-C.md) | ESP-IDF in C, pinned at v6.1.1 |
| [ADR-0002](ADR-0002-Keyboard-Controller-on-I2C.md) | The keyboard has its own controller on I2C |
| [ADR-0003](ADR-0003-Three-Target-Boards.md) | Three target boards |
| [ADR-0004](ADR-0004-Tailnet-through-MicroLink.md) | The device joins the tailnet through MicroLink |
| [ADR-0005](ADR-0005-Decimal-Math-Engine.md) | Calc's own 12-digit decimal engine |
| [ADR-0006](ADR-0006-Grey-in-the-Core.md) | A 2-bit framebuffer of four shades, full colour as an LCD build option; the e-paper engine after a bench experiment |
| [ADR-0007](ADR-0007-Smoothed-Fonts.md) | Smoothed glyphs of 16 dots and up from Noto Sans Mono CJK JP, made on the desktop into a flash partition |
| [ADR-0008](ADR-0008-Names.md) | Names: the Palmtop, the Folio, and the two firmwares |

Smaller decisions are recorded where they apply, in the developer pages.
