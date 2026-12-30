# Changelog

All notable changes to Ylgr are documented in this file. The pager and the hub have separate version numbers, so every section names its firmware. Pager tags use `pager-vX.Y.Z` and hub tags use `hub-vX.Y.Z`. Public hub application images start with v7.3.7.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## Repository — 2026-12-31

- Check commit messages, annotated tags and files before publication. Offer optional local Git hooks and keep device data, private builds and deployment notes outside the public tree.
- Link both released applications and checksums from the English and Russian guides. Refresh the pager previews, HTTPS setup, storage recovery and active-slot instructions.
- Firmware sources and published binaries are unchanged. Revert the repository maintenance commits to restore the previous guides and checks. Run the repository and release checks before the next publication.

## Hub v7.3.8 — 2026-12-31

- The Heltec V4.3 repeater mounts SPIFFS without formatting. A damaged or ambiguous installation stops with a USB diagnostic. Creating a new mesh identity on a mounted empty volume requires a button gesture.
- Validate the node identity, common settings, Wi-Fi, MQTT, web settings, access list and regions before migration. Keep a verified second copy of each committed record. Resume interrupted saves from a verified journal and block changes to a record running from one copy.
- Validate complete access lists and persist role changes before confirming them. Reject malformed permission values. Disable filesystem erase and raw identity import/export on this target.
- Add host checks for migration, power loss, malformed records, permission rollback and service settings. See [storage recovery](docs/HUB-STORAGE.md) for the limits and handover procedure.
- The neutral application contains no board-specific profile or embedded HTTPS private key. Keep a separate backup before upgrading. This release has been tested on the host only.

## Pager v9.0.4 — 2026-12-30

### Changed

- Retry a failed SPIFFS mount once with formatting disabled. Stop before normal radio, Bluetooth and background writes when storage cannot be trusted. The display and USB report which check failed.
- Check the original 96-byte MeshCore identity, derive and compare its public half, and keep a verified reserve inside the same partition. Stage and read back imports. A missing file on an existing volume never authorizes generating a replacement.
- Keep a previous settings generation, validate the full record before applying it, and verify contact and channel snapshots before switching files. Show recovery and incomplete backup warnings on the display.
- Require explicit button confirmation on a mounted empty volume. An unformatted partition needs separate preparation. The pager rescue console no longer accepts erase, rebuild, file dump or delete commands. Intentional factory reset remains destructive and is blocked on fallback.

### Validation and rollback

- Run `python3 -IB tools/release_check/pager_storage.py` against the working or restored source tree. See [storage recovery](docs/PAGER-STORAGE.md) for limitations.
- Keep a separate offline backup before updating. Roll back only with a healthy primary identity and settings. The previous firmware can format storage on a mount error.

## Pager v9.0.3 — 2026-12-30 (unreleased)

### Fixed

- Keep late STATUS and CLI replies associated with the previous repeater after switching pins. The last three requests retain their full peer identities for up to 60 seconds.
- Handle clock rollover in BLE notification spacing, advertising restart, the low-battery timer and the boot-only recovery window. Restore the selected display timeout after a coverage walk.
- Use the Bluetooth link for the BLE idle timer and respect the board sleep inhibit flag while Wi-Fi runs.
- Repeat the USB status line every 30 seconds when a host is present and the transmit buffer has room. This lets a late reader observe the running pager without a reboot.
- Align the interactive demo with the 6-second stop on a missing first response, the 30-minute coverage limit and the BLE idle boundary.

### Validation and rollback

- The [offline tests](https://github.com/therudywolf/ylgr/tree/main/tools/release_check) use simulated input. The update is pending hardware validation. No storage migration is required. Keep a backup of the current application and settings before considering any update. The previous stable release is [Pager v9.0.2](https://github.com/therudywolf/ylgr/releases/tag/pager-v9.0.2).

## Hub v7.3.7 — 2026-12-28

### Added

- First public application for the headless Heltec V4.3. The board generates a self-signed certificate and RSA-2048 key with Mbed TLS, verifies the NVS record after writing and reuses it on reboot. USB command `get web.fingerprint` reports the certificate SHA-256.
- Host checks cover first boot, persistence, invalid records, failed saves and a TLS connection. The release includes the application, library sources, rebuild instructions, notices and checksums.

### Changed

- Fresh installations have no factory login, Wi-Fi credentials or enabled MQTT brokers. Set the first administrator password over USB. The panel waits for credentials and a valid key pair. Valid existing settings can be reused. Password updates verify the saved record and the web console hides sensitive commands.
- Public builds ignore inherited PlatformIO options. The release check rejects local profiles, legacy key material and invalid application images.

### Upgrade and rollback

- After upgrading from a build with an embedded certificate, verify the new fingerprint over USB. See [first start](docs/HUB-SETUP.md). Keep a private backup and your former application for rollback. Hardware operation is outside the host tests.

## Pager v9.0.2 — 2026-12-28

### Added

- Heltec V4.2 pagers with the GC1109 can switch between Eco, Normal and Turbo. Hold the PA row in the menu to cycle through them. The home screen shows the saved mode. Previous Eco and Turbo selections keep their numeric values.
- Normal boosts only the selected outgoing text or command on retry or on a recently weak link. SOS can temporarily override all three modes without changing the saved selection.
- The [MOW profile](https://github.com/therudywolf/ylgr/blob/pager-v9.0.2/docs/integrations/meshcoretel_mow.json) provides the matching receive settings for Vitnir SDR.

### Fixed

- A queued retry can no longer boost an unrelated packet. Failed sends, timeouts and reused packet slots cannot leak a boost request.
- Reject invalid TX power and report failures when applying or saving changes. Preserve the previous settings file if a write fails.

The public build has no preset repeater. On a device with saved preferences, the existing choice is retained.

## Hub v7.3.6 — 2026-12-28 (source only)

### Fixed

- A failed TX power command on Heltec V4 now blocks further sends until the radio driver accepts the setting. The repeater keeps listening between retries. Check `get tx.state` on builds with the web panel.
- TX telemetry reports elapsed transmit time without copying signal measurements from a previous reception. A direct packet with no hops left keeps its direct route.
- The MQTT TX switch accepts only `on` or `off`. A failed save returns an error and leaves the running setting unchanged. Writes use a verified temporary file and a recovery copy. TX publication still defaults to off.

The hub release contains source only. Each installation builds its own firmware with a unique TLS key for the web panel.

## Pager v9.0.1 — 2026-12-28

This release contains the public Heltec V4 pager build. Hub v7.3.5 is available as source only. Both versions passed PC tests. Hardware validation is pending.

### Fixed

- A BLE activity timestamp of zero is valid at startup and when the 32-bit millisecond counter rolls over. The pager now enters automatic sleep after the same 15-minute idle period in both cases.
- A repeater login has a per-attempt identifier. Late replies to a superseded, cancelled or expired login cannot grant a role on a paired v7.3.5 hub. The app still receives the original server timestamp and role fields.
- With older hubs, allow a single unambiguous login. After an unanswered attempt, unmarked replies during a rapid retry are ignored. Wait at least 60 seconds after the last attempt and until its timeout has elapsed before retrying.

## Hub v7.3.5 — 2026-12-28 (unreleased)

### Fixed

- Echo the requested login identifier to Ylgr v9.0.1. Requests without the opt-in marker still get the original 13-byte reply. The access list and server-side authorization rules are unchanged.

2026-12-28 06:00 MSK | Paired login and BLE timer fixes | Both firmware series, host fixtures and release notes | Restore the previous paired series from 00fe762 | Validate on devices after separate approval.

## Unreleased

2026-12-28 06:26 MSK | Prepared the pager v9.0.1 release and source-only hub v7.3.5 | Release notes, both READMEs and regional documentation | The previous pager is tagged pager-v9.0.0 | Verify the published checksum and test on hardware separately.

2026-12-28 05:25 MSK | Extended offline power and paired device checks, verified local hook isolation and updated release instructions | tools/release_check, verify workflow, README and docs | Restore the previous release snapshot for source rollback | Validate the candidate on hardware before field release.

### Verification before the v9.0.1 and v7.3.5 fixes

- Compiled the pager power logic with a virtual clock. Covered a missed BLE advertising window, reconnection, manual radio shutdown, USB wake, simulated charger transitions and Light Sleep gates. An activity event at exactly tick zero delayed auto-sleep until the next event in v9.0.0.
- Exercised the hub status response and the pager parser together, including guest status, simultaneous phone queries, stale replies, CLI access and UTF-8. Overlapping logins to one peer were ambiguous before the paired update.

2026-12-28 04:22 MSK | Compared the pager and repeater with MeshCoreTel MOW and checked their wire formats | [Regional guide](docs/MESHCORETEL.md), [pair checks](tools/release_check/README.md), pager browser test | Revert the guide and test changes independently of firmware | Confirm the saved device profiles and observer activity during hardware acceptance.

### Added

- Documented the separate radio preset, path hash and observer region. Added offline checks for the STATUS layout, request matching, route limits and UTF-8 alerts. The browser test waits for the simulated button gesture to finish before checking navigation.

- 2026-12-27 02:32 MSK | MeshCore demo with phone, standalone and coverage modes, channel history, local repeater selection and MOW reference | [Demo and tests](tools/pager_demo/README.md) | Remove the standalone demo directory to roll back | Review all three workflows before firmware changes.
- 2026-12-27 02:07 MSK | Offline one-button pager prototype with animated notifications and simulated radio events | [Open the HTML locally](tools/pager_demo/index.html) | Remove `tools/pager_demo/` to roll back | Review the controls and display before any firmware work.

## Hub v7.3.4 — 2026-12-27 (unreleased)

2026-12-27 08:14 MSK | Local Heltec V4.3 image verified. ASan and UBSan passed 59 normal and 55 radio-disabled checks across 60 distinct scenarios | [Audit](docs/REPEATER-AUDIT.md), [bench](tools/repeater_bench/README.md), repeater patch series | Restore the previous repeater series for a source rollback | Hardware acceptance pending.

2026-12-27 06:57 MSK | Repeater audit, corrections and offline test bench | Repeater sources, patch series, overlays and tools/repeater_bench | Restore the v7.3.3 tree and its matching series | Verify the local image and recovery tests before hardware validation.

### Fixed

- Protect the active send and pending receive interrupt during radio maintenance. Keep the priority of a packet deferred by a late receive interrupt. Apply pending power and temporary radio settings before the next transmission.
- Keep separate 12-second repeats for boot, interference and Wi-Fi alarms. Reject partial frames and invalid route lengths before copying.
- Validate numeric radio parameters and serial command lengths. Limit stored SX1262 drive to the same range as the CLI.
- Retry Wi-Fi after a router restart and wait for address assignment. Retry MQTT sessions independently, including per-broker status timers. Remove the fallback that rewrote unrelated memory during teardown.
- Derive the panel version from the firmware. Retry incomplete web startup, validate health output and reject embedded NULs in text requests.

### Added

- [Offline repeater bench](tools/repeater_bench/README.md) with virtual clocks, a radio simulator and Wi-Fi, MQTT and web recovery scenarios.

## Pager v9.0.0 — 2026-12-27

Ylgr v9.0.0 brings one-button messaging, repeater selection and field diagnostics to the Heltec V4 OLED pager. It includes the changes from preview builds v8.4.6 and v8.4.7.

On the home screen, tap to move to the next page, hold to open an item and double-tap to go back. When the display is off, the first tap only wakes it. Choose a profile in **МЕНЮ → Сценарий**.

### Added

- The Eclipse OLED interface and an animated wolf for direct messages and mentions. An incoming message leaves a sleeping display off.
- Phone, standalone and coverage profiles with one-button navigation. The home shortcut gives unread messages priority. Changing profiles resets automatic BLE sleep and advertising timers.
- A 32-entry archive for direct messages and mentions, 64 recent channel messages shared in RAM, read markers and 15 quick replies. The new archive imports the previous format and leaves the original files intact for rollback.
- A repeater picker independent of SOS favourites. The remote control requires a confirmed administrator login for the selected repeater. A coverage test stops if the first probe times out or the test reaches 30 minutes.
- A passive view of 32 recent packets, route probes with tagged responses, a local MOW profile check and a versioned USB startup report.

### Fixed

- Quick replies and retries retain the original recipient. Acknowledgements for phone and pager messages are tracked separately.
- An active SOS session rejects duplicate starts, skips unconfigured channels and waits for queued traffic before restoring transmit power.
- A notification can no longer hide a button action. Trace retries keep the selected identity and an unrelated path update cannot complete a pending probe.
- A damaged archive cannot silently replace the stored history. Messages recovered without reliable bindings cannot be used to address a reply.

### Verification

All 101 native tests passed. The host preview covers 180 display states. A Heltec V4.2 running a local build from the same source confirmed navigation, channel and contact sync, BLE reconnection with the display off, the transition from USB to battery and reception of LoRa packets. SOS was tested in software only. The full BLE sleep cycle, battery endurance and over-the-air delivery remain unverified.

To roll back, make a backup and flash the previous pager application at `0x10000`. It reads the earlier archive. Messages received on v9 remain in a separate file.

<!-- 2026-12-27 06:14 MSK | Pager v9.0.0 release notes and installation guidance | CHANGELOG.md and release workflow | Restore the previous application as described above | Next check the BLE advertising window on battery. -->

## Pager v8.4.7 — 2026-12-27 (unreleased)

2026-12-27 04:21 MSK | Local build, 79 native tests and 132 OLED preview states verified | Pager patch series, overlays and UI preview tools | Revert the two Eclipse commits in the pager clone and re-export | Check contrast and timing on hardware after approval.

### Changed

- Ported the Eclipse display system to the seven existing pager pages, menus, alerts and startup sequence. The home screen shows recent packet activity, BLE state, battery level and message or delivery status.
- Added the C3/C4 wolf reaction for direct messages and personal mentions. It runs once on an already lit home screen and can be interrupted. Incoming messages leave a sleeping display off.
- Protected confirmation prompts from overlays and separated the displayed BLE link from other connected clients.
- Added host previews, a self-contained gallery and a pixel comparison against the offline mockup. Run `python tools/ui_preview/render.py` and `node tools/ui_preview/compare_demo.mjs`.

## Pager v8.4.6 — 2026-12-27 (unreleased)

2026-12-27 03:22 MSK | Local pager build and 72 native tests passed | `patches/pager`, `patches/sources.json`, `overlays/pager` | Revert the second pager patch in the clone and re-export | Hardware validation pending.

### Fixed

- Keep the selected destination through incoming messages and retries. Reject ambiguous contacts and replaced channels. Older archives stay readable, but channel entries without a verified binding are read-only.
- Separate phone and pager acknowledgements. Keep the first attempt valid during a retry and reject overlapping sends that would share an outstanding acknowledgement.
- Protect an active SOS from restarts. Distinguish a scheduled retry from a final failure, skip unconfigured channel slots and wait for queued transmissions before restoring power.
- Match status and CLI replies to their originating requests. Reject stale replies and failed coverage starts.

## Pager v8.4.5 — 2026-12-09

First public release.

### Changed

- The hub's public key prefix is a build setting, not part of the source: `hub_pubkey_prefix` in `ylgr.local.json`, passed by `scripts/build.py` as `-D YLGR_HUB_PREFIX`. Without it the hub page and the hub menu say that no hub is set.
- The hub's name on the screens comes from the contact list. If the hub is not a contact, the pager says so instead of sending commands into the void.
- Long empty-state texts are cut with an ellipsis instead of running off the screen.

## Hub v7.3.3 — 2026-12-09

### Changed

- `/api/health` and the one-shot radio profile are off by default. Turn them on with the build flags `WEB_PUBLIC_HEALTH=1` and `YLGR_HUB_PROFILE=1` (for example through `extra_defines` in `ylgr.local.json`).
- `set tx` accepts only -9..22 dBm; it used to store any number.
- RadioLib 7.8.1 and Crypto 0.4.0 are pinned.

### Fixed

- Auto-LNA no longer restarts reception while a packet is being sent, `resetAGC()` leaves the radio alone during TX, and the AGC reset after an LNA switch waits for an empty queue.
- The RX watchdog keeps the temporary `tempradio` settings when it restarts the radio.
- `erase` no longer trips the task watchdog while SPIFFS is formatted.
- The repeated admin alert (12 s after the first) is sent as a flood, so it arrives even when the direct path is dead.
- Wi-Fi: the first reconnect attempt after a drop no longer counts as a failure; `wifi.scan` turns Wi-Fi off again if it turned it on; Wi-Fi power saving stays at `none`.
- The stats reply uses the cached battery voltage instead of a fresh ADC read.

## Pager v8.4.4 — 2026-12-08

### Changed

- SOS is a session: a channel message and direct messages to up to 3 favourites with ACK tracking, up to 3 attempts 30 s apart (first direct, then flood), TURBO power for the session without touching the saved settings. The screen shows the progress: "SOS: ACK 1/2", "SOS: нет ACK", "SOS: ушло в канал".
- Auto power-off looks at the median battery voltage at rest and waits for 3 low readings in a row, so a voltage dip during TX no longer turns the pager off.
- Hub page: compact counters (`RX/TX` as `69.3k/20.4k`), uptime with days; the coverage test shows `--` until the first answer and stops by itself after 30 minutes.
- The font replaces typographic quotes, bullets and no-break spaces with ASCII and drops invisible characters.

### Fixed

- The contact list and counters skip the 8 reserved anonymous slots of `BaseChatMesh` (with a native test).
- BLE auto-sleep counts 15 minutes from boot, not from the first phone connection.
- A late ACK of an earlier attempt counts after a retry.
- The display watchdog really reinitialises the panel after an I2C bus recovery.
- A button stuck down for more than 3 s no longer keeps the pager out of light sleep.
- After 4 or more crash resets in a row, each within 30 s of boot, the diagnostics stop writing to flash.

## Hub v7.3.2 — 2026-12-05

### Changed

- Renamed to Ylgr: web panel header and titles, `FIRMWARE_VERSION` and `CLIENT_VERSION`.

## Pager v8.4.3 — 2026-12-05

### Changed

- Renamed to Ylgr: splash plate `Y  L  G  R`, a howling she-wolf with a crescent (`scripts/gen_wolf_splash.py`), 1 px cut corners, menu and system page texts, the model name shown in the phone app.

## Earlier versions

Before the public release the pager and the hub were one private project. Its builds, in short:

- **Pager v8.4.1-v8.4.2** (2026-12-05): the hub remote works: commands go out as `TXT_TYPE_CLI_DATA` like the phone app's, and the Wi-Fi status item asks `get wifi.status`.
- **Pager v8.4** (2026-12-04): measured battery discharge on the system page, charger detection without USB data, a BLE advertising window every 10 minutes after BLE auto-sleep, 7 fixes cherry-picked from MeshCore 1.19.0 (#3782, #3643, #3945, #3903, #3739, #3807, #3639).
- **Hub v7.3-v7.3.1** (2026-12-04/05): 3 fixes from MeshCore 1.19.0 (#3807, #3950, #3739), admin alerts sent twice, `get lna.state`, the `/api/health` page, sent in one write since v7.3.1.
- **Pager v8.3-v8.3.1, hub v7.2** (2026-11-27): own boot splash and version strings; no flash writes after a brownout on a low battery.
- **Pager v8.0-v8.2** (2026-11-26/27): light sleep inside a critical section (fixed a reboot loop caused by a level-triggered DIO1 interrupt), a boot log and reset history written only after crashes, fewer SPIFFS writes, a display watchdog with I2C bus recovery, USB resets decoded.
- **Pager v7.0-v7.1** (2026-11-26): USB detection for the V4, reset diagnostics, the seven-screen interface, the MOW profile check, SOS.
- **First pager and hub builds** (2026-11-24/27): the Cyrillic OLED font and pager UI, inbox archive, quick replies, pocket lock, RF spectrum, coverage walk, traceroute, light sleep, Smart Auto-PA; for the hub: headless mode, Wi-Fi power profiles and watchdogs, MeshCore v1.18.0 radio fixes, Auto-LNA, RX watchdog, heap guard, admin alerts.
