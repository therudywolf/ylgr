# Ylgr

**English** · [Русский](README.ru.md)

<p align="center">
  <img src="docs/readme/cover.en.png" width="720" alt="Ylgr · a pager and a repeater on the MeshCore network">
</p>

[![License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/license-PolyForm%20Noncommercial%201.0.0-orange)](LICENSE)
[![verify](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml/badge.svg)](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml)
[![release](https://img.shields.io/github/v/release/therudywolf/ylgr)](https://github.com/therudywolf/ylgr/releases)

Custom [MeshCore](https://github.com/meshcore-dev/MeshCore) firmware for two Heltec V4 boards: a pocket pager with an OLED screen and a Cyrillic interface, and a headless repeater hub with Wi-Fi and MQTT. Both are tuned for the Moscow MeshCore network MOW ([meshcoretel.ru](https://meshcoretel.ru/)), and the repo keeps them as patch series on top of the upstream projects.

*Ylgr* is Old Norse for "she-wolf". The project was called MeshWolf before.

![Pager screens rendered on a PC from the real drawing code, with invented names](docs/img/pager-screens.png)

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

- Russian text on the 128x64 screen: a generated 5x7 Cyrillic font (`scripts/gen_cyrillic_font.py`) and seven screens: home, inbox, contacts, air, hub, system, menu
- only direct messages and `@mentions` of the node reach the screen and the LED; channel chatter still goes to the phone over BLE. The inbox keeps 16 messages in flash across reboots
- ESP32-S3 light sleep between packets on battery, with wake-up on a LoRa packet (DIO1) or the button
- battery: LiPo curve, measured discharge on the system page, charger detection without USB data, power-off on a low median voltage
- SOS session: a channel message plus direct messages to up to 3 favourites with delivery ACK and up to 3 attempts
- hub page and LoRa remote for one repeater of yours: ping, coverage test, trace, Wi-Fi status, LNA on or off, reboot
- reset diagnostics (`/wolf_rst.bin`, `/wolf_boot.txt`), a display watchdog with I2C bus recovery, fewer SPIFFS writes
- 7 fixes cherry-picked from MeshCore 1.19.0

Hub, Heltec V4.3 without a screen (KCT8103L amplifier), on [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware) v1.2.0 (commit `9aec474`: the release plus two later upstream commits, CAD support among them):

- Wi-Fi 2.4 GHz with four TX power profiles, WPA2 minimum with PMF, reconnect backoff and a watchdog for "connected but dead" links; web panel and MQTT uplink from upstream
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

MOW: 868.731 MHz, bandwidth 62.5 kHz, SF7, CR 4/7, 2-byte path hash (`path.hash.mode 1`). The pager's system page checks these values and offers to apply them.

## Quick start

You need Python 3.10+ and git, plus [PlatformIO](https://platformio.org/), [esptool](https://github.com/espressif/esptool) and pyserial: `python -m pip install platformio esptool pyserial` (esptool is GPL-2.0-or-later and is not part of this repo). A hub build also needs `openssl` to make its web panel certificate; on Windows the one that comes with Git will do.

```powershell
python scripts/sources.py restore           # clone MeshCore and MeshCoreTel-firmware, apply patches/, check the trees
python scripts/build.py pager               # or: repeater
python scripts/flash_safe.py --port COM5 --backup             # pager; on Linux e.g. --port /dev/ttyACM0
python scripts/flash_repeater_safe.py --port COM6 --backup    # hub: stays in the ROM bootloader, radio off
```

`build.py` builds in its own PlatformIO folder `~/.platformio-ylgr`, so the toolchains of your other PlatformIO projects stay as they are. The flash scripts write only the application at `0x10000`: the bootloader, NVS (node keys) and SPIFFS (contacts, channels, settings) stay untouched, and `--backup` saves NVS and SPIFFS first. Never run `esptool erase_flash` and never write a merged image (`*_merged.bin`) at `0x0`: both wipe the node's keys, contacts and settings.

Your own boards and hub go into `ylgr.local.json` (copy `ylgr.example.json`; the file is git-ignored): the hub's public key prefix for the pager's hub page, the boards' MAC addresses so the scripts find the right port and refuse other ESP32s, and extra build flags such as `WEB_PUBLIC_HEALTH=1` for the hub.

Prebuilt pager images are on the [releases page](https://github.com/therudywolf/ylgr/releases), built by CI with `build.py pager --public`. There are no hub images: every hub build embeds the private key of its web panel's TLS certificate.

## What is not here

- the upstream clones `MeshCore/` and `MeshCoreTel-firmware/`: `sources.py restore` rebuilds them from `patches/`
- flash dumps (`boot_nvs_ota.bin`, `spiffs*.bin`, `backups/`): they hold node keys, contacts, Wi-Fi and MQTT settings
- hub binaries and `src/helpers/mqtt/generated/WebPanelCert.h` (TLS private key)
- `ylgr.local.json` with your key prefix and MAC addresses
- Wi-Fi and MQTT credentials, BLE PINs, admin passwords: they are set on the device, not at build time

## Repository layout

```text
patches/pager/, patches/repeater/   one patch each on top of the upstream base; sources.json pins base, branch and tree
overlays/pager/, overlays/repeater/ the changed files as they are after the patch, for reading and diffing
scripts/                            build.py, sources.py, flash_safe.py, flash_repeater_safe.py, check.py, font and icon generators
tools/ui_preview/                   pager screens rendered on a PC from the real CyberUI.h (Docker with g++, Pillow)
docs/                               REFERENCE.md, HUB-HEALTH.md, ROADMAP.md (Russian)
```

After a change in a clone: commit there, then `python scripts/sources.py save` writes the patch and the overlays and updates `sources.json`.

## Checks

```sh
python scripts/check.py                               # links, control characters, font, changelog, forbidden files
python scripts/sources.py restore --dest ../ylgr-test # patches apply to upstream and give the pinned trees
PLATFORMIO_CORE_DIR=~/.platformio-ylgr pio test -d MeshCore -e native
```

The last line runs 51 native tests (MeshCore's own suite plus ours) on the restored pager clone. They need g++ on the host; on Windows run them in WSL or Docker.

CI runs `check.py` and a gitleaks scan of the full history on every push. Pushes to `main` and pull requests that change more than documentation also restore the clones from the patches, run the native tests and build both firmwares.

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
