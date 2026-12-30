# Ylgr

**English** · [Русский](README.ru.md)

[Pager v9.0.2](https://github.com/therudywolf/ylgr/releases/tag/pager-v9.0.2) · [Hub v7.3.8 · firmware](https://github.com/therudywolf/ylgr/releases/tag/hub-v7.3.8)

[![License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/license-PolyForm%20Noncommercial%201.0.0-orange)](LICENSE)
[![verify](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml/badge.svg)](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml)
[![release](https://img.shields.io/github/v/release/therudywolf/ylgr)](https://github.com/therudywolf/ylgr/releases)

[MeshCore](https://github.com/meshcore-dev/MeshCore) firmware for two Heltec V4 boards. Pager v9.0.2 adds Eco, Normal and Turbo controls on Heltec V4.2. The previous [pager v9.0.1](https://github.com/therudywolf/ylgr/releases/tag/pager-v9.0.1) fixes BLE auto-sleep and pairs login replies with individual requests on hub v7.3.5 or later. Hub v7.3.8 [protects SPIFFS records](docs/HUB-STORAGE.md) without automatic formatting. Each device generates its own HTTPS key and certificate. [Set up the hub over USB](docs/HUB-SETUP.md) before signing into the panel. Configure the [MOW profile](docs/MESHCORETEL.md) separately on each node.

*Ylgr* is Old Norse for "she-wolf". The project was called MeshWolf before.

[Pager demo](tools/pager_demo/README.md) · [Pair checks](tools/release_check/README.md) · [Repeater bench](tools/repeater_bench/README.md)

```mermaid
flowchart TB
    Up["Upstream<br/>MeshCore, MeshCoreTel-firmware"] --> Patch["patches/ + overlays/"]
    Patch -->|"build.py, flash_safe.py"| Pager["Pager<br/>Heltec V4.2 OLED"]
    Patch -->|"build.py, flash_repeater_safe.py"| Hub["Repeater hub<br/>Heltec V4.3, headless"]
    Phone["Phone<br/>MeshCore app"] <-->|BLE| Pager
    Pager <-->|"LoRa 868.731 MHz<br/>BW 62.5, SF7, CR7"| Net(("MOW mesh"))
    Net <-->|LoRa| Hub
    Hub -.->|"admin alerts over LoRa"| Pager
    Hub -->|"Wi-Fi 2.4 GHz"| Web["Web panel"]
    Hub -->|"Wi-Fi 2.4 GHz"| MQTT["MQTT broker"]
```

## What it does

Pager, Heltec V4.2 with OLED, on MeshCore v1.18.0:

- Cyrillic OLED interface, three profiles and seven tabs. The repeater controls live under Tools and diagnostics under Menu.
- Up to 32 direct messages and mentions in flash, 64 recent channel messages shared in RAM and 15 quick replies.
- ESP32-S3 light sleep between packets on battery, with wake-up on a LoRa packet (DIO1) or the button
- battery: LiPo curve, measured discharge on the system page, charger detection without USB data, power-off on a low median voltage
- SOS session: a channel message plus direct messages to up to 3 favourites with delivery ACK and up to 3 attempts
- Choose a repeater from the contact list on the device. Status requires at least guest access. Remote commands require administrator privileges.
- reset diagnostics (`/wolf_rst.bin`, `/wolf_boot.txt`), a display watchdog with I2C bus recovery, fewer SPIFFS writes
- 7 fixes cherry-picked from MeshCore 1.19.0

Hub, Heltec V4.3 without a screen (KCT8103L amplifier), on [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware) v1.2.0 (commit `9aec474`: the release plus two later upstream commits, CAD support among them):

- Wi-Fi retries account for DHCP. MQTT reconnects independently of the local web panel. Hardware recovery tests are pending.
- radio fixes from MeshCore v1.18.0 (LBT on preamble detection, randomised direct ACK retransmit) and 3 fixes from 1.19.0
- Auto-LNA: bypasses the KCT8103L receive amplifier when the noise floor stays above -82 dBm for 4 minutes, and turns it back on 5 minutes later
- a 20-minute RX watchdog that restarts the radio without a reboot, a task watchdog and a heap guard
- short encrypted alerts to the admins over LoRa: reboot with its reason, Wi-Fi down for 30 minutes, LNA bypass
- opt-in at build time: a read-only `/api/health` page for monitoring ([docs/HUB-HEALTH.md](docs/HUB-HEALTH.md)) and a one-shot radio profile

Every feature with its file names: [docs/REFERENCE.md](docs/REFERENCE.md) (in Russian).

## Hardware

| | Pager | Hub |
|---|---|---|
| Board | Heltec WiFi LoRa 32 V4.2 with OLED, GC1109 amplifier | Heltec WiFi LoRa 32 V4.3 without a screen, KCT8103L amplifier (~28 dBm) |
| PlatformIO env | `heltec_v4_companion_radio_ble` | `heltec_v4_repeater_mqtt` |
| Talks to | the MeshCore phone app over BLE | Wi-Fi router, MQTT broker, web browser |

The two images are not interchangeable: the flash scripts check a marker inside the image and refuse the other board's firmware.

Never power a board with its radio running and no 868 MHz antenna attached: the reflected power kills the amplifier. `flash_repeater_safe.py` leaves the hub in the ROM bootloader after writing, so the radio does not start; screw the antenna on before you reset it.

## Network profile

[MeshCoreTel MOW](docs/MESHCORETEL.md) uses 868.731 MHz, 62.5 kHz bandwidth, SF7, CR 4/7 and two-byte path hashes. Clean installs start with different settings. On the hub, configure the radio, hash mode and observer region separately.

## Quick start

You need Python 3.10+ and git, plus [PlatformIO](https://platformio.org/), [esptool](https://github.com/espressif/esptool) and pyserial: `python -m pip install platformio esptool pyserial` (esptool is GPL-2.0-or-later and is not part of this repo).

```powershell
python scripts/sources.py restore           # clone MeshCore and MeshCoreTel-firmware, apply patches/, check the trees
python scripts/build.py pager               # or: repeater
```

The build uses `~/.platformio-ylgr` and does not access the board. Before installation, confirm the board role and identity, image checksum and active slot. Fit an 868 MHz antenna before starting the radio.

Use `scripts/flash_safe.py` for the pager or `scripts/flash_repeater_safe.py` for the hub. Choose only the matching script. **With `--backup`, the script saves NVS and SPIFFS and immediately writes the application to `0x10000`.** Keep a copy of the previous application separately. Do not erase flash or use merged images. See the [update guide](docs/REFERENCE.md).

Keep board settings in the ignored file `ylgr.local.json`. A build-time hub prefix is optional. Select a repeater from contacts using the pager menu. WEB_PUBLIC_HEALTH=1 enables local HTTP monitoring when the web service runs.

[Releases](https://github.com/therudywolf/ylgr/releases) include separate applications for the two boards and SHA-256 checksums. Build the public hub with `python scripts/build.py repeater --public` from clean sources. A fresh hub has no shared login or Wi-Fi credentials and no MQTT broker selected.

## What is not here

- the upstream clones `MeshCore/` and `MeshCoreTel-firmware/`: `sources.py restore` rebuilds them from `patches/`
- flash dumps (`boot_nvs_ota.bin`, `spiffs*.bin`, `backups/`): they hold node keys, contacts, Wi-Fi and MQTT settings
- device backups, private builds and legacy generated web panel keys
- `ylgr.local.json` with your key prefix and MAC addresses
- Wi-Fi and MQTT credentials, BLE PINs, admin passwords: they are set on the device, not at build time

## Repository layout

```text
patches/pager/, patches/repeater/   7 pager and 6 repeater patches, bases and trees in sources.json
overlays/pager/, overlays/repeater/ the changed files as they are after the patch, for reading and diffing
scripts/                            build.py, sources.py, flash_safe.py, flash_repeater_safe.py, check.py, font and icon generators
tools/ui_preview/                   host preview of the OLED rendering code
tools/release_check/                pair compatibility, simulated sleep and power
tools/repeater_bench/               offline repeater bench
docs/                               REFERENCE.md, MESHCORETEL.md, REPEATER-AUDIT.md, HUB-HEALTH.md, ROADMAP.md
```

After committing in the clone, use `python scripts/sources.py save pager` or `python scripts/sources.py save repeater` for the changed role to refresh its patches, overlays and tree.

## Checks

Run the following from the source ZIP or a Git checkout on Linux or Ubuntu WSL with Python 3 and g++.

```sh
python3 -IB tools/release_check/verify_pair.py
python3 -IB tools/release_check/pager_power.py
python3 -IB tools/release_check/pair_flow.py
```

After restoring the clones to the project root, run the [repeater bench](tools/repeater_bench/README.md) and the pager tests. The v9.0.2 `native` profile has 112 active tests.

```sh
python3 -IB tools/repeater_bench/run.py --sanitize --with-rf-kill
PLATFORMIO_CORE_DIR=~/.platformio-ylgr pio test -d MeshCore -e native
```

In a Git checkout, also run `python scripts/check.py` for the file, link, font and version checks.

CI runs `check.py` and gitleaks. Code changes on the main branch and pull requests also run the offline scenarios, check the restored sources, test the pager and build both targets.

## Disclaimer

Use at your own risk. The hub firmware drives a ~28 dBm amplifier, and the opt-in radio profile raises the TX power above the upstream default: check what your local rules allow on 868 MHz. Ylgr is an independent project, not affiliated with or endorsed by MeshCore, Ripple Radios, MeshCoreTel or Heltec.

## Credits

[MeshCore](https://github.com/meshcore-dev/MeshCore) by Scott Powell / rippleradios.com and contributors. [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware) by Valentin V. Bartenev, a fork of MeshCore-EastMesh by Jared Dohrman. Third-party libraries: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Changelog

[CHANGELOG.md](CHANGELOG.md).

## Licence

Our changes are under [PolyForm Noncommercial 1.0.0](LICENSE): source-available, not open source in the OSI sense. You may use, change and share them for any non-commercial purpose, forks included, as long as everyone who gets a copy from you also gets the licence terms (a copy or their URL) and the `Required Notice` line from [NOTICE](NOTICE). The upstream code inside the patches stays under its MIT licences ([MeshCore](LICENSES/MIT-MeshCore.txt), [MeshCoreTel-firmware](LICENSES/MIT-MeshCoreTel-firmware.txt)), and the third-party libraries in the release image keep their own ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), [LICENSES/](LICENSES/)). Contributions: [CONTRIBUTING.md](CONTRIBUTING.md).

## Security

See [SECURITY.md](SECURITY.md).
