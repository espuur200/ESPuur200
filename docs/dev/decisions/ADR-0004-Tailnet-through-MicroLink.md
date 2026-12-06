# ADR-0004: The device joins the tailnet through MicroLink

Written for people working on ESPuur200's code or hardware.

- **Status:** accepted (spike 2026-11-20, integrated 2026-11-29).

## Decision

The device joins the tailnet itself, as a node, with MicroLink (a Tailscale
client for the ESP32, vendored in `third_party/microlink` with local
changes listed in its README). The terminal, Filer and the Hub are reached
over it. Tailscale Funnel with a token stays the fallback, for sync only.

## Context

A spike first answered whether MicroLink runs on the pinned ESP-IDF beside
everything else, what it costs and how it behaves on a relay and across
reconnects. It did, with two build settings, but could not open a relayed
connection to an idle peer, re-registered slowly after a rebind, and left
too little internal RAM for SSH. The integration fixed the relay and the
memory before the tailnet went into the usual build.

## Consequences

MicroLink is a copy with local changes, each marked "ESPuur200", to be
offered upstream; a change there needs every board's build. Its memory
and the relayed path are measured on the bench. Details and measurements:
[Networking and the tailnet](../software/Dev-Networking-and-Tailnet.md).
