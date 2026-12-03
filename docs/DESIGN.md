# esp32-wifi-lab — Design & Context

This document is the project's founding context: what we set out to build, the
decisions already made (with their reasoning), and the landscape the project
sits in. New contributors read this first — it replaces a long design
conversation.

## 1. Intent

A personal lab platform for **experimenting with the 802.11 air interface on
cheap ESP32 hardware**: making synthetic networks appear, making synthetic
clients knock on (our own) target APs, and measuring what happens. Two founding
features:

1. **Beacon farm** — hundreds of synthetic SSIDs appearing in nearby devices'
   scan lists, from a single ¥18 board.
2. **Synthetic clients** — traffic that looks like many stations requesting a
   target WiFi.

Both are frame-level: the Wi-Fi driver's AP/STA modes are bypassed; we craft
and inject raw 802.11 frames.

## 2. The three-tier taxonomy of "fake clients"

A key early decision: "many clients requesting a WiFi" means three very
different things, and hardware choice follows the tier:

| Tier | What it is | Hardware path | Limit |
|---|---|---|---|
| **T1 — frame-level** | probe-request / authentication / association frames with spoofed random MACs; AP's association table sees strangers knocking, no real connection follows | ESP32 raw tx (this project) | one radio, airtime-bound; WPA2 handshakes would need manual implementation in promiscuous mode |
| **T2 — real clients** | full association + DHCP + traffic; each chip is ONE real STA | fleet of ESP32s (¥18/client) | N boards = N clients |
| **T3 — full-stack virtual** | software radios running complete client protocol stacks | Linux + `mac80211_hwsim` | no RF at all — tests the AP software stack locally, cannot reach a real over-the-air AP |

esp32-wifi-lab is a **T1 platform** that can grow into a T2 fleet coordinator.
T3 stays on Linux (out of scope here).

## 3. Radio physics that shape every design

- **One radio = one channel at a time.** A fleet of SSIDs lives on one channel
  (or the board hops, trading beacon cadence for coverage). Simultaneous
  dual-band needs two radios (two boards, or board + Linux card).
- **Phones scan both bands.** A 2.4GHz-only farm IS visible to every dual-band
  phone. 5GHz becomes necessary only for: band-steering tests, 5G-preferred
  behavior, or simulating dense realistic environments.
- **5GHz DFS channels (52–144) are off-limits** — legitimate APs must run
  radar detection (CAC) there, and many scanners don't bother scanning them.
  The 5G playground is 36–48 (UNII-1) and 149–165.
- **Beacons travel at the 1 Mbps basic rate** — the one rate every scanner
  listens on. Configure `esp_wifi_config_80211_tx_rate(WIFI_PHY_RATE_1M)`.
- **ESP32 hard limits (verified against espressif/esp-idf)**: exactly one AP
  interface and one STA interface (a multi-softAP feature request was closed
  *Won't Do* — hardware resource limit); AP `max_connection` = 15; C3/S3 share
  the same constraints; C6 adds 5GHz but is still one radio. A different BSSID
  per SSID in injected beacons is free — real multi-interface is not.

## 4. Hardware decision

**Classic ESP32 DevKit (WROOM-32, 39-pin, Type-C, CP2102)** — because:

1. Every raw-frame WiFi project in the community targets it first; the most
   battle-tested path for `esp_wifi_80211_tx()` and promiscuous mode.
2. Dual-core — frame generation + future control UI without contention.
3. Same PlatformIO toolchain as our sibling project (espressif32@6.9.0, one
   cached toolchain for both).
4. 2.4GHz-only is fine for v0 (§3: phones see 2.4G farms anyway); add a C6
   later if 5G becomes a real requirement.

Not chosen: ESP8266 (weaker, aging), C6 now (5G not yet needed, younger
ecosystem), Linux+injection-cards (different tier — see §5, it's the
graduation path when rates matter).

## 5. Tool landscape (what exists, what this project takes from it)

- **Spacehuhn Deauther (ESP8266/ESP32)** — the canonical cheap-board WiFi
  experiment platform: beacon spam, probe flood, deauth. Proof that one board
  can host the whole feature set; our v0 borrows the beacon-crafting layout.
- **bettercap (Linux)** — `wifi.assoc` (association flood), active
  maintenance, the professional T1 tool. Graduation path when ESP32 airtime
  becomes the bottleneck.
- **mdk4 (Aircrack-ng)** — classic auth-DoS/beacon-flood tool, needs
  injection-capable cards (AR9271, RTL8812AU, MT7612).
- **mac80211_hwsim (Linux kernel)** — T3: unlimited full-stack virtual
  clients, no RF; the official hostapd/wpa_supplicant test infrastructure.
- **WiFi Pineapple (Hak5)** — commercial multi-radio rogue-AP box; reference
  for what a polished version of this looks like.

## 6. Ethics & legal policy

This is a dual-use class of tool. The project's stance, encoded in defaults:

- **Own equipment, own RF space only.** The firmware's default SSIDs are
  self-labeled (`wifi-lab-*`) so the lab is always identifiable as a lab.
- Broadcasting self-made SSIDs within regulatory power limits: legal.
- Cloning third-party SSIDs (evil twin), deauthenticating others, or
  interfering with any network you don't own: **illegal, out of scope, not
  implemented**. Deauth-style features will not be added to this project;
  association/probe modes exist for stress-testing *your own* APs.
- The repo documents this policy prominently (README + this file) — the same
  convention the Deauther family uses.

## 7. Sibling projects (context)

- [esp32-c3-adblock-cn](https://github.com/ichewm/esp32-c3-adblock-cn) — DNS
  sinkhole + graveyard/DoH firmware on an ESP32-C3. **Separate device,
  separate mission**: that board is deployed infrastructure (family DNS);
  this lab board is experimentation. Never reflash the deployed device for
  experiments.
- [cn-telemetry-collectors](https://github.com/ichewm/cn-telemetry-collectors)
  — evidence-verified telemetry endpoint list (its data plane).

## 8. Roadmap detail

- **v1 — hopping + dictionaries + console.** Channel hop every few seconds
  (fleet visibility across the band); SSID lists from a dictionary file
  (PROGMEM or LittleFS); live serial commands (`add`, `del`, `hop`, `ch N`).
- **v2 — probe farm (T1 clients).** Randomized-MAC probe requests, targeted
  (directed probes at a chosen AP) and broadcast; the target's probe-response
  load becomes measurable.
- **v3 — association pressure (own APs only).** Auth/assoc frame sequences;
  pressure-tests our own AP's table handling. Gated by §6 policy.
- **v4 — control UI.** Captive-portal-style web page on the board (the
  Deauther pattern), presets, live stats.
- **v5 — measurement.** Promiscuous RX: which SSIDs attract probe responses,
  which fake clients get answered — turns the farm into an instrument.

## 9. Verification conventions (inherited)

Every feature lands with an externally observable behavior and a check for
it — inherited from the sibling project's audit discipline:

- beacon farm → verified by scanning from the workstation (`airport -s`) or
  a phone's WiFi list
- each future mode gets the same black-box check before it counts as done
