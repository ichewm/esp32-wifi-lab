# esp32-wifi-lab

A **WiFi experimentation platform on the classic ESP32 (WROOM-32)**: raw 802.11 frame crafting — beacon farms (synthetic SSIDs in every nearby scan list), and progressively, synthetic-client modes (probe/auth/association traffic toward a target AP).

> **Authorized-testing tool.** This project is for experimenting with **your own equipment, in your own RF space**. Broadcasting self-labeled SSIDs within power limits is legal; cloning other people's SSIDs, deauthenticating third parties, or interfering with anyone's network is not — and is out of scope by design. See [docs/DESIGN.md](docs/DESIGN.md#ethics--legal-policy).

## What runs today (v0: beacon farm)

- One ESP32 + this firmware = **38 synthetic SSIDs** appearing in every nearby device's scan list
- Raw frame injection via `esp_wifi_80211_tx()` — the Wi-Fi driver's AP mode is never used; a beacon is just a frame we name
- Per-SSID BSSIDs derived from the radio MAC (fleet looks like distinct networks)
- 1 Mbps basic rate (what every scanner listens on), channel 6, ~250 beacons/sec

```bash
pio run -e esp32dev -t upload && pio device monitor   # then look at a phone's wifi list
```

## Roadmap

- [x] v0 — beacon farm: fixed channel, hardcoded fleet, serial stats
- [x] v1 — **management console** (phone-friendly web UI on the board's own AP):
  fleet generation (prefix+number / prefix+random-tail / random word-like),
  live count control (1–200), daily schedule with per-day re-rolled ±jitter,
  browser-synced clock, live view of every active SSID
- [ ] v1.5 — channel hopping + SSID dictionaries
- [ ] v2 — fake-client probes: randomized-MAC probe requests toward a target
- [ ] v3 — association flood mode (auth/assoc frames; AP table pressure — own APs only)
- [ ] v4 — presets + measurement: which SSIDs got probe responses / who connected

See [docs/DESIGN.md](docs/DESIGN.md) for the full design context: the three-tier client taxonomy, band strategy (2.4G vs 5G), hardware rationale, and the tool landscape this project sits in.

## Hardware

Any classic **ESP32 DevKit (WROOM-32)** — the one board every raw-frame WiFi project targets first. Tested with a 39-pin Type-C CP2102 devkit. ESP32-C3/S3 work too (same API), C6 adds 5GHz. One radio = one channel at a time; see DESIGN.md for band strategy.

## License

MIT
