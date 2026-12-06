# ADR-0003: Three target boards

Written for people working on ESPuur200's code or hardware.

- **Status:** accepted (2026-12-05).

## Decision

Three builds: the CoreS3-SE (320×240
LCD) and the Tab5 (1280×720 LCD, drawn with doubled pixels), both
ready-made, and a device of the project's own around the 5.79" 792×272
e-paper strip, with the CrowPanel 5.79" as its test bed. The e-paper with
the project's own waveform types well enough (below), while a 5-inch-class
800×480 LCD without its own frame memory is tight on the ESP32-S3's
internal RAM; the Waveshare board's port keeps building but is no longer
developed.


## Context

Before that decision the candidate panels were a 640×480 reflective
memory-in-pixel LCD and the 792×272 e-paper strip, with a target of 640
pixels of width or more, so that a terminal could show 80 columns.

The first port goes to the CoreS3-SE, with a 2 inch 320×240 SPI LCD and
SD storage sharing the SPI bus (the `320x240` profile: 40 × 15 cells at 16
dots, 53 × 20 at 12). This establishes driver structure and storage
behavior, not final-display readability or battery life. The next board has
a 5 inch 800×480 colour LCD (the `800x480` profile: 100 × 30 cells at 16 dots,
133 × 40 at 12). It is backlit and is not the final panel; its driver will expand the 1-bit
framebuffer to black and white pixels. Validate its RGB scanout bandwidth and
memory needs separately from the CoreS3-SE. Another board carries the 792×272
e-paper panel, for trying how fast partial update can follow typing.


## Consequences

Why a panel without memory of its own is tight on the ESP32-S3, and what
that means for the own device, is in
[The project's own device](../../future/Future-Own-Device.md#choosing-the-panel).
The boards: [Port: CoreS3-SE](../hardware/Port-CoreS3-SE.md),
[Port: Tab5](../hardware/Port-Tab5.md),
[Port: CrowPanel 5.79](../hardware/Port-CrowPanel-579.md) and
[Port: Waveshare 5](../hardware/Port-Waveshare5.md).
