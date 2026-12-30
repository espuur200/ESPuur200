# Networking and the tailnet

Written for people working on ESPuur200's code or hardware.

## Wi-Fi and TLS on the device

The network (`hal_net.c`, `hal_tls.c`). At start-up, after the flash
partition is mounted, the port reads the settings file and, if it names a
network, starts the Wi-Fi station; with none it stays offline and starts
nothing. Up to four networks can be named, in order of preference
(`E200_WIFI_SSID` with `E200_WIFI_PASSWORD`, then `E200_WIFI_SSID_2` with
`E200_WIFI_PASSWORD_2`, and so on to `_4`; a password left out or empty
means an open network). With one, the driver joins it as
before (it scans every channel and takes the strongest access point). With
more, each join is a scan of the port's own, then the first network in the
settings' order that was heard, on its strongest access point by BSSID and
channel; if that join fails the next network heard in the same scan is
tried at once. A network joined is kept while a preferred one comes into
range; the next join picks again. The SSIDs and passwords go to the driver
with RAM storage, so they are not copied into NVS; with one network the
port's copies are wiped, with more they stay in RAM to be handed over at
each join. A lost link, or a join that failed on every network heard, is
tried again after 1 s, doubling to 30 s. Measured 2026-11-19 with two
networks: the scan takes 4.7 s and the join on a known channel 0.1 s, so
the network is up in 5.9-6.0 s as with one (whose 4.8 s "association" is
the driver's own scan); a wrong password fails in 75 ms (reason 14) and
the next network is joined. Shorter scan dwell times could save seconds
on every join; not tried. The log names a network by its number only. `e200_hal_net_state`
reports UP once DHCP has given an address, and the editor asks for nothing
until then. The `wifi` log tag is kept at warnings, because its info lines
name the network.

TLS is mbedTLS 4 (ESP-IDF 6.1, TLS 1.2, PSA crypto set up by ESP-IDF before
`app_main`) on the socket the core has connected: one shared configuration,
made on first use, with `MBEDTLS_SSL_VERIFY_REQUIRED` and ESP-IDF's full
certificate bundle; the session sends SNI and checks the name. The bundle's
own check looks only at the top certificate of the chain as sent, and
OpenRouter (Cloudflare) sends WE1, then GTS Root R4 cross-signed by
GlobalSign Root CA, which the bundle no longer has; with
`CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_CROSS_SIGNED_VERIFY` mbedTLS finds GTS
Root R4 in the bundle as the intermediate's issuer. Certificate dates are
not checked (`MBEDTLS_HAVE_TIME_DATE` is off), as the clock is not set
until SNTP has run (for the launcher), which is after the first
connections. The handshake waits with `poll` on the non-blocking socket within
the core's timeout, as the simulator's OpenSSL code does.

Memory: the completion worker is a pthread made by the core with default
attributes, so its stack is `CONFIG_PTHREAD_TASK_STACK_SIZE_DEFAULT`, 8 KB
(ESP-IDF's default of 3 KB is far too small for a handshake); the measured
peak is about 4.3 KB, logged with each handshake. mbedTLS allocates from
PSRAM (`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC`, about 20 KB per session), and
Wi-Fi and lwIP prefer PSRAM (`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`). Wi-Fi's
static buffers still take internal RAM, so they are cut to 6 receive and 6
transmit (from 16 each), and Wi-Fi's speed options that put its code in
internal RAM are off (`CONFIG_ESP_WIFI_IRAM_OPT`, `_RX_IRAM_OPT`, about
18 KB); completion moves a few KB per request. Internal heap free after the
first flush: 201,755 B offline (no network in the settings) and 158,943 B
with Wi-Fi and the completion client, minimum 118,460 B and largest block
79,872 B while requests run. The 13e firmware, measured the same day with
the completion client made, had 237,807 B: Wi-Fi, lwIP and mbedTLS take
about 31 KB of static internal RAM and the running station about 45 KB more.

## The tailnet through MicroLink

Built in two steps: a spike (13i), which answered whether MicroLink runs on
the pinned ESP-IDF beside everything else, what it costs, and how it
behaves on a relay and across reconnects; then the integration (step 12,
below the spike's account), which closed the gaps the spike found and put
the tailnet into the CoreS3-Lite's usual build.

**What the spike built.** MicroLink v2.3.0 (CamM2325/microlink, tag v2.3.0) and
cJSON 1.7.19~2 come from the ESP Component Registry, pinned exactly in
`port/components/e200port/idf_component.yml`. `e200port` always requires MicroLink (the
build system cannot make a requirement depend on Kconfig), but only
`tailnet.c`, built with `CONFIG_ESP200_TAILNET`, calls it, so without the
switch the linker leaves it out (the usual image grew 160 bytes, the
settings code). The overlay `sdkconfig.tailnet` turns the switch on for a
build of its own (the command is in the file; with `sdkconfig.bench_uart`
too for the measurement bench). Settings (core, `settings.h`):
`E200_TAILNET=on|off` (off by default), `E200_TAILNET_AUTH_KEY` (only to
join; without it MicroLink asks for an interactive login and `tailnet.c`
logs the URL), `E200_TAILNET_NAME` (default `esp200`) and
`E200_TAILNET_TEST=host:port`.

`tailnet.c` waits for Wi-Fi (`hal_net.c` stays in charge of it), then
starts MicroLink from a short-lived task whose stack is internal RAM:
`microlink_init` writes the node's keys to NVS the first time, and a task
with its stack in PSRAM must not write to flash (the first try did, and
ESP-IDF's `esp_task_stack_is_sane_cache_disabled` assert restarted the
board). MicroLink keeps its keys and the peers it has seen in NVS, beside
Wi-Fi's calibration and the BLE bonds, so erasing `nvs` also forgets the
node. Its tunnel is an lwIP netif for 100.64.0.0/10 with no default route:
plain lwIP sockets to a tailnet address go through it, everything else
(completion) goes out as before, so the core's own HTTP code can reach
tailnet hosts unchanged. To check that, the task fetches
`E200_TAILNET_TEST` over HTTP every 10 s with a plain socket and logs the
times, the path MicroLink reports (direct or relayed) and the internal
heap; `tools/tailnet_test.py serve` is the service on the dev machine,
`watch` reads the log and sums the fetches up by path. When Wi-Fi comes
back after a drop, the task calls `microlink_rebind`.

**Compatibility with v6.1.1** (MicroLink's maintainer tested on hardware
with 5.3; its CI only builds on 6.1):

- ESP-IDF's `-Werror` at this project's `-O2` stops on two deliberate
  `strncpy` truncations (`ml_peer_nvs.c`, `ml_wg_mgr.c`) that MicroLink's
  `-Os` builds do not flag. `port/cores3/CMakeLists.txt` turns
  `-Wstringop-truncation` off for MicroLink's library only.
- Bringing the tunnel up crashed (LoadProhibited in `netif_callback_fn`,
  `esp_netif_lwip.c`). ESP-IDF 6.1's esp_netif watches every lwIP netif's
  status and, unless `LWIP_ESP_NETIF_DATA` is on, takes `netif->state` for
  its own `esp_netif_t`; on MicroLink's WireGuard netif it is WireGuard's
  state. `LWIP_ESP_NETIF_DATA` has no option of its own; PPP or the bridge
  turns it on, so `sdkconfig.tailnet` sets `CONFIG_LWIP_PPP_SUPPORT=y`
  (26.5 KB of flash, 16 B of RAM; PPP is never started). MicroLink's
  cellular builds have PPP on, which is likely why it went unnoticed;
  worth reporting upstream.

No change to MicroLink's source was needed, and the pin stays.

**Measured** on the bench (2026-11-20; the bench UART build, source `any`
with the bonded ZMK keyboard in I2C mode, so BLE slow-scanning; Wi-Fi at
-54 dBm; the test peer the dev machine on the same LAN; home DERP region
set to 7, Tokyo, by `CONFIG_ML_DERP_REGION`, since MicroLink does not
measure the regions; the image 152 KB larger with MicroLink, and 26.5 KB
more for PPP, 2.49 MB in all):

- Joining: first registration with the auth key, connected 7.1 s after
  Wi-Fi was up; after a restart (keys in NVS) 6.8-7.2 s, of which the TLS
  handshake with the DERP server is 2.4-2.5 s and MicroLink waits for it
  before it says connected. The direct WireGuard session with the dev
  machine was up 2.4 s before that.
- Direct path, the dev machine's HTTP service: whole fetch 47-52 ms median,
  p90 74-81, worst 90 (connect about 22-31 ms median). The one fetch made
  0.5 s after the first registration, before the peer list arrived, timed
  out (15 s) though the session was up 3 s later; MicroLink's own
  `microlink_tcp_connect` retries once for this reason. Integration should
  wait for the peer's session, or retry.
- Relayed path (UDP port 51820 dropped on the dev machine): no connection
  at all from the board, 7 fetches out of 7 timed out. MicroLink adds peers
  passively ("waiting for peer-initiated handshake"): it starts a WireGuard
  handshake itself only once DISCO finds a direct path, and its transmit
  path drops a packet for a peer without a session (`ERR_CONN` in
  `wireguardif.c`). An idle Tailscale peer starts none either. Once the
  dev machine sent the board a packet (a ping), the dev machine started
  the handshake over DERP and the fetches worked: 248 ms median, p90 257
  (connect 118 ms median). For the device this is the case that matters,
  since the server is idle until the device calls it: step 12 needs
  MicroLink to start a handshake through DERP when an outgoing packet finds
  no session, best fixed upstream.
- Wi-Fi off in short idle and back after a key: Wi-Fi up 6.0 s after the
  key, `rebind` ESP_OK; DERP again after 3.8 s, the direct session after
  5.2 s, but MicroLink went through registering again (17.5 s) and said
  connected 21.6 s after Wi-Fi, three times a fresh start. The first of
  two such drops recovered too, without a restart.
- Memory (internal heap): 98.5 KB free before MicroLink, 40.4 KB when it
  had started (its four task stacks are 42 KB of internal RAM, and its
  static RAM 7.2 KB), 44-45 KB while connected, 34.4 KB at the lowest over
  every run, with completion's TLS handshakes (mbedTLS's buffers are in
  PSRAM, so a handshake took 0.4 KB more at the low point), Japanese
  conversion and BLE scanning; largest free block 23.5 KB. PSRAM about
  130 KB more. The 108,987 B this bench build had after the first flush
  before (K6) is lower than 13h's 138,339 B, not yet looked into.
- Completion with the tailnet up: TLS handshake 1,532 ms, a suggestion 3.1 s
  on a new connection and 0.94 s on the kept one (13h: 2.98 s and
  1.29-1.58 s). Japanese input and conversion worked on the screen meanwhile.
- Current (PPK2 at 5 V, 1 s means): short idle with Wi-Fi and the tailnet up
  (and a fetch every 10 s) 44.7 mA, against 28.1 mA without the tailnet
  (K6); 16.8 mA once short idle had turned Wi-Fi off. MicroLink sends a
  DISCO heartbeat every 3 s and STUN every 23 s.

**What it decides.** Keep the ESP-IDF pin and MicroLink for step 12,
with the two build settings above. Before integration: the relayed
connection to an idle peer (a MicroLink change), the slow re-registration
after `rebind`, and memory. 34 KB of internal heap at worst leaves no room
for SSH; the first candidates are MicroLink's net_io and derp_tx stacks
(22 KB) in PSRAM if they never write to flash, the 30 KB gap between this
build and 13h's figures, and leaving BLE out where the I2C keyboard is used.
Funnel stays the fallback for sync only.

**Step 12, the integration** (2026-11-29). MicroLink is now a copy in
`third_party/microlink` (v2.3.0, the registry's package; nothing upstream
after the tag touches the changes), an ESP-IDF component of its own that
both board projects list in `EXTRA_COMPONENT_DIRS`; cJSON still comes from
the registry. Its README lists six local changes, each marked "ESPuur200" in
the source, to be offered upstream:

1. A handshake when data finds no session. A packet from an ordinary lwIP
   socket to a peer without a WireGuard session was dropped, and MicroLink
   waited for the peer to start one; only its own `microlink_tcp_connect`
   asked for a handshake. wireguard-lwip now calls back for such a packet
   (once per 5 s for a peer, not while it already retries), and wg_mgr
   posts the same request `microlink_tcp_connect` does: a handshake through
   DERP, another to a direct path if DISCO has one, and CallMeMaybe. TCP's
   retransmission then carries the connection, so the terminal, Filer and
   the core's HTTP code reach an idle peer unchanged.
2. The tunnel's link stays up. wireguard-lwip marked it down while no peer
   had a session, and lwIP then routed 100.64.0.0/10 out of Wi-Fi: the
   first packets to a peer went to the router in clear, and the
   connection kept the Wi-Fi address as its source, so it never worked
   once the session came up. This, as much as the missing handshake, was
   why the spike's relayed fetches all timed out.
3. A reconnect asked for starts at once. `microlink_rebind` queues a
   reconnect for the coord task; while the task was backing off after the
   network went (up to 16 s by then), the command was taken and the
   backoff still ran in full. That was the spike's 21.6 s; the reconnect
   itself (DNS, TCP, Noise, register, map) takes about 4 s.
4. "DERP output cb: not connected" once a minute, not for every keepalive
   (two lines a second while the network was down).
5. `CONFIG_ML_NET_STACKS_IN_PSRAM`: `ml_net_io` (8 KB) and `ml_derp_tx`
   (14 KB) never write to flash, so their stacks go to PSRAM; coord and
   wg_mgr write keys and peers to NVS and keep theirs internal.
6. `microlink_set_relay_only`, a test aid: DERP only, direct DISCO and
   WireGuard packets dropped, so peers must relay too. The setting
   `E200_TAILNET_TEST_RELAY=on` turns it on, which checks the relayed path
   without touching the dev machine's firewall; `E200_TAILNET_TEST_EVERY`
   sets the probe's interval.

Three of MicroLink's larger tables (`pending_probes`, the DISCO shared-key
cache and the packet filter's flows, 5.9 KB) are marked
`EXT_RAM_BSS_ATTR`, and `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY` is on
for the CoreS3-Lite, which also puts the static data of lwIP, Wi-Fi and
Bluetooth in PSRAM: static internal RAM fell from 196.5 KB to 175.3 KB.
`sdkconfig.tailnet` is gone: `CONFIG_ESP200_TAILNET`, PPP for esp_netif,
the DERP region and the PSRAM stacks are in `port/cores3/sdkconfig.defaults`,
so the usual and the bench builds have the tailnet, joining only with
`E200_TAILNET=on`. The image is 2.79 MB, 180 KB more than without it. The
Waveshare project has the same settings since its W6 (2026-12-04), with
`ml_coord`'s stack in PSRAM as well (on both boards).

Measured on the PPK2 bench (bench UART build, Wi-Fi at -59 to -65 dBm,
the dev machine as the peer on the same LAN, region 7 for DERP):

- Relayed, with `E200_TAILNET_TEST_RELAY=on`: the first fetch after
  joining worked every time, the board starting the handshake itself:
  connect 0.6-1.0 s, including the handshake through Tokyo's DERP.
  Before change 2, the first fetch still timed out (its SYN had left over
  Wi-Fi). After the board had been off for 10 minutes, so that the dev
  machine's tailscaled had dropped it, the first connect took 717 ms.
  Later fetches: connect 50-150 ms, a small page 130-330 ms whole; 1 MB
  in 25.7-27.5 s (about 40 KB/s) with an SSH session running `top` over
  the same path.
- Direct: 1 MB in 6.7-7.3 s (about 150 KB/s), the same with the two
  stacks internal or the static data internal (built and measured both
  ways), and whether the CPU was at 240 or 80 MHz: lwIP's 5,760-byte TCP
  window over the tunnel's round trip is the limit, as 19f found for
  SFTP. (19f's 220-300 KB/s for the same probe was not reproduced.)
- MicroLink's 25 s keepalive keeps a session with every peer it has
  talked to, and the peer renews the keys over it, so a peer is cold only
  after the board has been away for some minutes.
- Wi-Fi off for 25-40 s and back (bench commands `n`, `N`): the tailnet
  connected 4.3-4.6 s after Wi-Fi (21.6 s in the spike; DERP itself
  2.5-2.9 s), the first fetch after it worked, and an SSH session running
  `top` across the drop carried on.
- The control server closed the long-poll once, about 60 s after joining;
  MicroLink registered again within 5 s, the WireGuard sessions staying
  up (upstream behaviour, not changed).
- Internal RAM with the keyboard source `any` (BLE scanning) and the
  tailnet: 59 KB free once joined, largest block 31.7 KB, 42.9 KB at the
  lowest (19f: 22-27 KB and 11 KB, too little for SSH). With the terminal
  logged in to the test sshd over the relay and running `top`: 41.6 KB
  free, 25.8 KB at the lowest, largest block 15 KB, against the step 13
  limits of 16 KB and 8 KB. Each change's part, measured the same way:
  the PSRAM stacks 22.5 KB, the PSRAM static data 21.2 KB. With the source
  `i2c`, before the static data moved: 107 KB free before MicroLink
  started, 72 KB after (the spike: 98.5 and 40.4 KB), 76 KB once joined.
- SSH over the relay with BLE scanning: handshake 1,029 ms, key login
  373 ms. MicroLink's stack margins: net_io 5.2 KB, derp_tx 9.8 KB, coord
  5.3 KB, wg_mgr 5.4 KB (of 8, 14, 12 and 8).

Not checked here: a BLE keyboard typing with the static data in PSRAM (BLE
started and scanned, but the bench's XIAO ran the I2C bridge), and the
combined-load script (`tools/load_bench.py`), which types over the
console and needs the latency-trace build; the console over the bench's
bridge drops keys.
