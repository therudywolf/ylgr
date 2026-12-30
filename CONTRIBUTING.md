# Contributing

Issues and pull requests are welcome. For a bug, give the firmware (pager or hub) and its version (pager: menu or system page; hub: `ver`), the board revision (V4.2 or V4.3), what you did and what you saw. A photo of the screen or the serial output helps. Do not attach flash dumps (`boot_nvs_ota.bin`, `spiffs*.bin`) or `prefs` files: they hold your node's private key, contacts and Wi-Fi password.

## Development

```powershell
python -m pip install pre-commit platformio esptool pyserial
pre-commit install                        # before each commit: gitleaks, private-key, large-file and JSON checks, scripts/check.py
python scripts/sources.py restore         # MeshCore/ and MeshCoreTel-firmware/ from patches/
python scripts/install_hooks.py           # commit messages here and in the clones, all checks before a push
python scripts/build.py pager             # or: repeater
```

`pre-commit install` refuses to work while `core.hooksPath` is set; `install_hooks.py` works with it on git 2.54 or newer, and on an older git it says how to call `scripts/check.py` from hooks of your own. `git revert -e`, `git cherry-pick -e` and `git am` commit without the commit-msg hook; the pre-push hook and CI still check those messages.

Change the firmware in the clone, commit there, then run `python scripts/sources.py save`: it rewrites the patch in `patches/<name>/`, the files in `overlays/<name>/` and the tree in `patches/sources.json`. Pager screens can be checked on a PC before flashing: `python tools/ui_preview/render.py` (Docker with g++, and Pillow on the host). `python scripts/check.py` must pass: it checks the files and the commit messages. CI runs it and a gitleaks scan on every push; pushes to `main` and pull requests that change more than documentation also restore the clones from the patches, run the native tests and build both firmwares.

Rules:

- The flash scripts write only the application at `0x10000`. Keep it that way: NVS and SPIFFS hold the node's keys and settings.
- No secrets and no personal values in the source or in default build flags. Wi-Fi, MQTT, BLE PIN and admin passwords are set on the device; a hub key prefix, MAC addresses and private build flags go into the git-ignored `ylgr.local.json`.
- The Cyrillic font header is generated: edit `scripts/gen_cyrillic_font.py` and regenerate it.
- A fix that is not specific to Ylgr is better sent upstream, to [MeshCore](https://github.com/meshcore-dev/MeshCore) or [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware), under their MIT licence.

Commits: `type(scope): summary` (conventional commits), imperative mood, one line up to 72 characters, in English. One author per commit: no `Co-authored-by` or similar trailers, the hooks and CI reject them (when squash-merging on GitHub, delete the ones it adds). CI checks every commit message in the history, so a bad one that reaches `main` keeps CI red until the history is rewritten.

## Licence

By contributing you license your work under the PolyForm Noncommercial License 1.0.0, like the rest of the project's own code (see [LICENSE](LICENSE) and [NOTICE](NOTICE)). If you want a fix to reach upstream under MIT as well, say so in the pull request.
