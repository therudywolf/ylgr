# Pager storage recovery · v9.0.4

Applies to the Heltec V4 companion build. Keep a separate offline copy of the complete device data partition and the previously working application. Preserve a new snapshot before attempting any repair. Treat snapshots, temporary files and reserve files as private.

## What changes during boot

The pager attempts to mount SPIFFS twice with formatting disabled. A mounted volume with existing files must supply a readable MeshCore identity and settings. The pager checks those files and validates contact and channel records before normal radio or Bluetooth startup. An unresolved failure stops startup. The firmware does not run an automatic filesystem repair.

| Display or USB status | What it means | Next step |
|---|---|---|
| SPIFFS | Mount or volume information failed | Check power, restart once, then inspect an offline snapshot if the error recurs. |
| KEY | No usable identity or two conflicting copies | Preserve the partition and check the matching identity backup. |
| PREFS | No complete supported settings | Check the current and previous generations offline. |
| CONTACTS / CHANNELS | Broken records or an incomplete load | Inspect saved generations. Do not initialize a new address book. |
| BACKUP | A reserve, interrupted transaction or legacy settings file was used | Verify the profile before changing settings. The previous generation may be older. |
| NO MIRROR | A verified reserve could not be established | Make a separate backup and inspect storage before importing another key. |
| WRITE | First setup could not finish | Preserve remaining files and inspect offline. |
| EMPTY | Mounted volume reports zero allocated data | Only on an intentionally empty device, release the button, hold PRG for five seconds and release to generate an identity. |

A failed mount never enters first setup. A completely unformatted chip requires separate preparation. If an existing device unexpectedly shows EMPTY, leave PRG alone and investigate the snapshot.

## Files and recovery limits

- The primary MeshCore identity keeps its original 96-byte stream layout. MeshCore validates the private key and regenerates the public half for comparison. A verified local reserve adds a checksum. The checksum detects accidental damage. It provides no authentication or encryption.
- The first healthy start attempts to create missing reserves for the identity and settings inside SPIFFS. These cannot help if the whole partition becomes unreadable. A reserve is selected in memory, without automatically overwriting a damaged primary. Imports are inhibited during fallback.
- Settings use a checked staging file and previous generation. A complete legacy binary record uses the 140-byte layout. Ambiguous shorter layouts require offline review. The settings reserve may contain an earlier profile.
- Contact and channel changes are written to staging files, read back and rotated. Completed saves remove obsolete generations. Preserve an external backup for accidental deletion or corruption after a completed save. Legacy records without checksums cannot detect every possible change.
- The rescue console blocks file dumps, deletion, erase and rebuild on this pager. Intentional factory reset from the companion app is still destructive during normal operation. It is unavailable on fallback. Early SDK initialization of NVS is outside the SPIFFS guard.
- Before a downgrade check the primary files. A previous firmware version may format the partition on mount failure or generate a new identity on read failure. Never downgrade to repair an unreadable volume.

## PC checks

Run `python3 -IB tools/release_check/pager_storage.py` from the repository root with a working or restored MeshCore tree and a Linux GCC toolchain. The suite uses generated records, a host filesystem double, actual preference serialization and the MeshCore identity codec. Physical power cuts, flash wear, wiring and display operation require separate hardware verification.
