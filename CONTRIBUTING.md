# Contributing

Issues and pull requests are welcome. For a bug, give the firmware (pager or hub) and its version (pager: menu or system page; hub: `ver`), the board revision (V4.2 or V4.3), what you did and what you saw. A photo of the screen or the serial output helps. Do not attach flash dumps (`boot_nvs_ota.bin`, `spiffs*.bin`) or `prefs` files: they hold your node's private key, contacts and Wi-Fi password.

## Development

```powershell
python -m pip install pre-commit platformio esptool pyserial
pre-commit install                        # gitleaks, private-key, large-file and JSON checks, scripts/check.py
python scripts/sources.py restore         # MeshCore/ and MeshCoreTel-firmware/ from patches/
python scripts/build.py pager             # or: repeater
```

Change the firmware in the clone, commit there, then run `python scripts/sources.py save`: it rewrites the patch in `patches/<name>/`, the files in `overlays/<name>/` and the tree in `patches/sources.json`. Pager screens can be checked on a PC before flashing: `python tools/ui_preview/render.py` (Docker with g++, and Pillow on the host). `python scripts/check.py` must pass. CI runs it and a gitleaks scan on every push; pushes to `main` and pull requests that change more than documentation also restore the clones from the patches, run the native tests and build both firmwares.

Rules:

- The flash scripts write only the application at `0x10000`. Keep it that way: NVS and SPIFFS hold the node's keys and settings.
- No secrets and no personal values in the source or in default build flags. Wi-Fi, MQTT, BLE PIN and admin passwords are set on the device; a hub key prefix, MAC addresses and private build flags go into the git-ignored `ylgr.local.json`.
- The Cyrillic font header is generated: edit `scripts/gen_cyrillic_font.py` and regenerate it.
- A fix that is not specific to Ylgr is better sent upstream, to [MeshCore](https://github.com/meshcore-dev/MeshCore) or [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware), under their MIT licence.

Commits: `type(scope): summary` (conventional commits), imperative mood, one line up to 72 characters, in English.

## Licence

By contributing you license your work under the PolyForm Noncommercial License 1.0.0, like the rest of the project's own code (see [LICENSE](LICENSE) and [NOTICE](NOTICE)). If you want a fix to reach upstream under MIT as well, say so in the pull request.
