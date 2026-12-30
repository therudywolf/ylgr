# Ylgr

**English** · [Русский](README.ru.md) · [Boards](#choose-your-board) · [Build](#build-one-image) · [Credit](#licence)

<p align="center">
  <img src="https://raw.githubusercontent.com/therudywolf/ylgr/main/docs/readme/cover.en.png" width="720" alt="Ylgr · a pager and a repeater on the MeshCore network">
</p>

[![License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/license-PolyForm%20Noncommercial%201.0.0-orange)](LICENSE)
[![verify](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml/badge.svg)](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml)
[**Pager v9.0.4**](https://github.com/therudywolf/ylgr/releases/tag/pager-v9.0.4) · [**Hub v7.3.8**](https://github.com/therudywolf/ylgr/releases/tag/hub-v7.3.8)

The **pager** shows direct messages and mentions on a pocket OLED and connects to the MeshCore phone app over Bluetooth. The **repeater** relays LoRa packets and can report reception and transmission to MeshCoreTel over Wi-Fi. Each board works independently.

Both releases keep automatic formatting disabled if SPIFFS fails to mount. Read the recovery guide for your board before upgrading an existing node.

## Choose your board

| Heltec WiFi LoRa 32 | Pager | Repeater hub |
|---|---|---|
| Hardware | V4.2 with OLED and GC1109 | V4.3 without a screen, KCT8103L |
| Application | [v9.0.4 · download](https://github.com/therudywolf/ylgr/releases/download/pager-v9.0.4/ylgr-pager-heltec-v4-v9.0.4.bin) | [v7.3.8 · download](https://github.com/therudywolf/ylgr/releases/download/hub-v7.3.8/ylgr-hub-v7.3.8-heltec-v4.3.bin) |
| Checksums | [Pager SHA256SUMS](https://github.com/therudywolf/ylgr/releases/download/pager-v9.0.4/SHA256SUMS) | [Hub SHA256SUMS](https://github.com/therudywolf/ylgr/releases/download/hub-v7.3.8/SHA256SUMS) |
| Guides | [Storage recovery](docs/PAGER-STORAGE.md) · [Pager demo](tools/pager_demo/README.md) | [First start](docs/HUB-SETUP.md) · [Storage recovery](docs/HUB-STORAGE.md) |
| Build target | `pager` | `repeater` |
| PlatformIO environment | `heltec_v4_companion_radio_ble` | `heltec_v4_repeater_mqtt` |

**Check the board revision and amplifier. Attach an 868 MHz antenna before the radio starts.** Each download contains an application for an existing compatible partition layout. Keep the two images separate.

## On the pager

<p align="center">
  <img src="https://raw.githubusercontent.com/therudywolf/ylgr/main/docs/img/pager-boot.gif" width="46%" alt="Startup on the pager OLED">
  <img src="https://raw.githubusercontent.com/therudywolf/ylgr/main/docs/img/pager-home.gif" width="46%" alt="Home and incoming message, C3 to C4 and back">
</p>

The previews use the [OLED drawing code](tools/ui_preview/) with sample data. The seven tabs cover Home, DMs, Channels, Nodes, Radio, Service and Menu. A short press advances, a hold selects and a double press goes back.

- Keep up to 32 direct messages and mentions in flash, 64 recent channel messages in RAM and 15 quick replies.
- Choose Eco, Normal or Turbo. On battery, the ESP32-S3 can sleep between packets. Optional Bluetooth advertising windows last 30 seconds every 10 minutes after automatic BLE sleep.
- Pin a repeater from contacts under **Service → Select repeater**. The public image has no preset node. A status request requires at least guest access. Commands require administrator rights.
- SOS can send a channel message and contact up to three favourites. Direct messages use acknowledgements and up to three attempts. Treat SOS as a real transmission.

## On the repeater

The hub uses [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware) with Wi-Fi recovery, separate MQTT reconnection, receive watchdogs and automatic LNA control. The local HTTPS panel works independently of the broker. Admin alerts can report a reboot or a prolonged Wi-Fi outage over LoRa.

A new hub generates its own HTTPS key and certificate. Set up the administrator account and network over USB and verify the certificate fingerprint before signing in. The neutral image has no shared login or preselected broker. The optional [read-only health endpoint](docs/HUB-HEALTH.md) requires `WEB_PUBLIC_HEALTH=1` at build time.

### Network profile

[MeshCoreTel MOW](docs/MESHCORETEL.md) uses 868.731 MHz, 62.5 kHz bandwidth, SF7, CR 4/7 and two-byte path hashes (`path.hash.mode 1`). Configure each device separately. On the hub, the MQTT observer region has its own setting.

```mermaid
flowchart TB
    Up["Upstream<br/>MeshCore, MeshCoreTel-firmware"] --> Patch["patches/ + overlays/"]
    Patch -->|"build.py pager"| Pager["Pager<br/>Heltec V4.2 OLED"]
    Patch -->|"build.py repeater"| Hub["Repeater hub<br/>Heltec V4.3, headless"]
    Phone["Phone<br/>MeshCore app"] <-->|BLE| Pager
    Pager <-->|"LoRa 868.731 MHz<br/>BW 62.5, SF7, CR 4/7"| Net(("MOW mesh"))
    Net <-->|LoRa| Hub
    Hub -.->|"admin alerts over LoRa"| Pager
    Hub -->|"Wi-Fi 2.4 GHz"| Web["Web panel"]
    Hub -->|"Wi-Fi 2.4 GHz"| MQTT["MQTT broker"]
```

## Build one image

Use Python 3.10+, Git and [PlatformIO](https://platformio.org/) (`python -m pip install platformio`). In a fresh checkout, restore the selected upstream tree from its patches. Continue only if it matches [sources.json](patches/sources.json). These commands use `~/.platformio-ylgr` for PlatformIO packages and require no board.

### V4.2 · Pager

```sh
python scripts/sources.py restore pager
python scripts/build.py pager --public
```

Output is `MeshCore/.pio/build/heltec_v4_companion_radio_ble/firmware.bin`.

### V4.3 · Repeater hub

```sh
python scripts/sources.py restore repeater
python scripts/build.py repeater --public
```

Output is `MeshCoreTel-firmware/.pio/build/heltec_v4_repeater_mqtt/firmware.bin`.

For a **private build**, copy [ylgr.example.json](ylgr.example.json) to `ylgr.local.json` and omit `--public`. The optional `hub_pubkey_prefix` uses the first six bytes of a public key (12 hex digits). Set custom build flags under `extra_defines` for the appropriate target. Keep device settings and private images outside Git.

### Before updating a board

1. Check the image checksum, board identity and active slot. Keep a verified offline copy of boot selection, NVS, SPIFFS and the previous application. A reserve on the same flash cannot recover a lost partition.
2. Install [esptool](https://github.com/espressif/esptool) and pyserial separately (`python -m pip install esptool pyserial`). Use [flash_safe.py](scripts/flash_safe.py) for the pager or [flash_repeater_safe.py](scripts/flash_repeater_safe.py) for the hub. Configure `pager_mac` or `hub_mac` for automatic identification. With `--port`, check the displayed MAC. Use `--bin` for a downloaded application.
3. **The `--backup` option saves data and immediately proceeds to write the application at `0x10000`.** If the second slot is active after OTA, writing the first alone leaves the other application selected. Stop and verify the boot selection. Never erase flash or use merged images.
4. The pager script attempts a reset. The hub script leaves the board in the ROM bootloader by default. Check the antenna before reset and verify the version, identity and stored configuration after boot. See the [update reference](docs/REFERENCE.md).

## Repository layout

- [`patches/`](patches/) stores the patch series for each board. [`overlays/`](overlays/) contains the changed files in full for review.
- [`scripts/`](scripts/) handles source restoration, builds, updates, checks and font and icon generation. [`tools/ui_preview/`](tools/ui_preview/) renders the pager screens on a PC from `CyberUI.h` using Docker, g++ and Pillow.
- [Reference](docs/REFERENCE.md) · [Hub health](docs/HUB-HEALTH.md) · [Roadmap](docs/ROADMAP.md) (Russian).

After committing changes in the upstream clone, run `python scripts/sources.py save pager` or `python scripts/sources.py save repeater` to refresh that board’s patch, overlays and manifest entry.

## Checks

```sh
python scripts/check.py
python -IB tools/release_check/verify_pair.py
node tools/pager_demo/test.mjs
```

[Pair checks](tools/release_check/README.md) cover power, BLE, message flow and storage recovery. The [repeater bench](tools/repeater_bench/README.md) exercises the hub on a PC. With the pager clone restored and no build running in that clone, run `PLATFORMIO_CORE_DIR=~/.platformio-ylgr pio test -d MeshCore -e native` on Linux or WSL.

Use `python scripts/install_hooks.py` for optional local message and push checks after restoring the clones. Remove them with `python scripts/install_hooks.py --remove`. [Secret scan](.github/workflows/secret-scan.yml) checks pushes and pull requests. [Verify](.github/workflows/verify.yml) also restores the trees, runs the tests and builds both applications for non-documentation changes to main and pull requests.

## Disclaimer

Use at your own risk. The hub firmware drives a ~28 dBm amplifier, and the opt-in radio profile raises the TX power above the upstream default: check what your local rules allow on 868 MHz. Ylgr is an independent project, not affiliated with or endorsed by MeshCore, Ripple Radios, MeshCoreTel or Heltec.

## Credits

[MeshCore](https://github.com/meshcore-dev/MeshCore) by Scott Powell / rippleradios.com and contributors. [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware) by Valentin V. Bartenev, a fork of MeshCore-EastMesh by Jared Dohrman. Third-party libraries: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Changelog

[CHANGELOG.md](CHANGELOG.md).

## Licence

The files and changes that [Rudy Wolf](https://github.com/therudywolf) created for Ylgr are source-available under [PolyForm Noncommercial 1.0.0](LICENSE). You may study, run, modify and share the code for noncommercial purposes. Commercial use requires separate permission from the rights holder.

**When sharing any part of the software**, including a modified version, give each recipient the licence text or [its URL](https://polyformproject.org/licenses/noncommercial/1.0.0) and keep both lines from [NOTICE](NOTICE) intact.

```text
Required Notice: Copyright (c) 2026 Rudy Wolf (https://github.com/therudywolf)
Required Notice: Original project: https://github.com/therudywolf/ylgr
```

If you use this code in your project, please credit [Rudy Wolf](https://github.com/therudywolf) and link to [the original repository](https://github.com/therudywolf/ylgr) in your README.

Upstream code in patches and overlays stays under its MIT licences ([MeshCore](LICENSES/MIT-MeshCore.txt), [MeshCoreTel-firmware](LICENSES/MIT-MeshCoreTel-firmware.txt)), and the third-party libraries in the release image keep their own ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), [LICENSES/](LICENSES/)). Contributions: [CONTRIBUTING.md](CONTRIBUTING.md).

## Security

See [SECURITY.md](SECURITY.md).
