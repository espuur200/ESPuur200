# MicroLink

The tailnet client the device joins the tailnet with (`tailnet.c` in
`port/components/e200port`; architecture.md, "The tailnet through
MicroLink"). This directory is an ESP-IDF component of its own: both board
projects list it in `EXTRA_COMPONENT_DIRS`, and it is named `microlink`.

## Which revision

MicroLink v2.3.0 (https://github.com/CamM2325/microlink, tag `v2.3.0`,
commit `b454b160c47c33d2c59f0230964bfbda0a409945`), the directory
`components/microlink` of that repository, which is also what the ESP
Component Registry ships as `camm2325/microlink` 2.3.0. The project took it
from the registry until step 12 needed changes to it; nothing on the
repository's main branch after the tag (to 2026-11-26) touches them. The
licence file at the top of the repository's tree for the X25519 code
(`x25519-license.txt`) is copied beside it.

## What is changed

Each change is marked "ESPuur200" in the source.

1. **A handshake when data finds no session.** Upstream, a packet from an
   ordinary lwIP socket to a peer that has no WireGuard session is dropped
   (`ERR_CONN` in `wireguardif_output_to_peer`), and MicroLink waits for the
   peer to start a handshake. Only its own `microlink_tcp_connect` and UDP
   API ask for one. An idle Tailscale peer starts none, so a relayed
   connection could not be opened from the device (seen in step 13i).
   wireguard-lwip now calls a callback for such a packet
   (`wireguardif_set_no_session_cb`, at most once per `REKEY_TIMEOUT` for a
   peer and not while it is already retrying), and `ml_wg_mgr.c` posts the
   same `ML_PEER_REQ_HANDSHAKE` that `microlink_tcp_connect` posts: a
   handshake through DERP, another to a direct path if DISCO has one, and
   CallMeMaybe. TCP's retransmission then carries the connection.
2. **The tunnel's link stays up.** wireguard-lwip marked the netif's link
   down while no peer had a session, and lwIP then routed the tailnet's
   addresses out of the default interface: an ordinary socket's first
   packets to a peer went out over Wi-Fi in clear (to the router, which
   drops them), and the connection kept the Wi-Fi address as its source,
   so it never worked once a session came up (`wireguardif_mark_link_down`
   now does nothing). With the link up those packets reach change 1.
3. **A reconnect asked for starts at once.** `microlink_rebind` queues
   `ML_CMD_FORCE_RECONNECT` for the coord task; when that came while the
   task was already backing off after the network had gone (up to 16 s),
   the command was taken and the backoff still ran, so the tailnet came
   back 20 s after Wi-Fi rather than 4-5 s (`ml_coord.c`). It now skips
   the wait and counts the attempts from the first again.
4. **Fewer log lines while the network is down**: "DERP output cb: not
   connected" once a minute with a count, not for every keepalive.
5. **Three task stacks in PSRAM** (`CONFIG_ML_NET_STACKS_IN_PSRAM`, off by
   default, on in both boards' `sdkconfig.defaults`). `ml_net_io` (8 KB),
   `ml_derp_tx` (14 KB) and `ml_coord` (12 KB) never touch flash, so their
   stacks may be in PSRAM; they are made with
   `xTaskCreatePinnedToCoreWithCaps` and leave through `vTaskDeleteWithCaps`.
   The keys are written by `microlink_init`, on the caller's task; the
   coordinator's only flash call, the OTA rollback confirmation, exists only
   with `CONFIG_ML_OTA_ROLLBACK`, which the option refuses. `ml_wg_mgr`
   writes peers to NVS and keeps an internal stack. `ml_coord` was moved
   for the Waveshare board (W6), where it left 12 KB more internal RAM.
6. **DERP only, for testing** (`microlink_set_relay_only`): WireGuard output
   always through DERP and direct DISCO and WireGuard packets dropped, so a
   relayed path can be checked on a network where a direct one would be
   found. `E200_TAILNET_TEST_RELAY=on` turns it on.

## Build settings

`-Wno-stringop-truncation` for this component (the board projects'
`CMakeLists.txt`) and `CONFIG_LWIP_PPP_SUPPORT=y` (`port/cores3/sdkconfig.defaults`) are
needed on ESP-IDF v6.1.1; both are explained where they are set.

## To update

Take `components/microlink` from the new tag, check for each change above
whether upstream has made it (best of all, upstream takes them), redo the
ones it has not, and change the revision above.

## Licence

MIT (`LICENSE`); the bundled wireguard-lwip in `components/wireguard_lwip`
is BSD 3-clause (its own `LICENSE`), and the X25519 code's terms are in
`x25519-license.txt`.
