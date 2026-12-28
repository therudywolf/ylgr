#!/usr/bin/env python3
"""
Сборка прошивок ylgr в своей папке PlatformIO.

    python scripts/build.py pager            # MeshCore, env heltec_v4_companion_radio_ble
    python scripts/build.py repeater         # MeshCoreTel-firmware, env heltec_v4_repeater_mqtt
    python scripts/build.py pager --public   # сборка для выпуска: без ylgr.local.json и без путей этого ПК
    python scripts/build.py pager -- -t clean   # всё после -- уходит в pio run как есть

Зачем своя папка: ~/.platformio может быть общей с другими проектами на ПК (например, ESP32-C6 на pioarduino).
Пакеты там одни на всех, и сборка одного проекта переустанавливает тулчейны другого (toolchain-riscv32-esp,
tool-esptoolpy). Здесь PlatformIO живёт в ~/.platformio-ylgr (PLATFORMIO_CORE_DIR) и чужие пакеты не трогает.
Папку можно удалить: при следующей сборке PlatformIO скачает всё заново.

Флаги, которые скрипт добавляет к PLATFORMIO_BUILD_FLAGS (уже заданное не затирается, например -DLORA_RF_KILL=1):
  -D FIRMWARE_BUILD_DATE='"DD Mon YYYY"'  сегодняшняя дата, английские месяцы, <= 11 символов. Обе прошивки берут
                                          макрос под #ifndef. Смена даты меняет флаги, так что раз в сутки
                                          пересобирается всё целиком (~минуты).
  -D YLGR_HUB_PREFIX=0x..,...             только пейджер: 6 байт ключа своего хаба из ylgr.local.json
                                          (scripts/_localcfg.py). Без него пейджер собирается без хаба.
  -D NAME[=VALUE]                         макросы из extra_defines в ylgr.local.json (например, для хаба
                                          WEB_PUBLIC_HEALTH=1 и YLGR_HUB_PROFILE=1).
  -ffile-prefix-map=...                   только с --public: пути этого ПК (папка PlatformIO и репо) в строках
                                          __FILE__ из ядра Arduino заменяются на нейтральные.
"""
import argparse
import datetime
import importlib.util
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _localcfg  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CORE_DIR = os.path.join(os.path.expanduser("~"), ".platformio-ylgr")

TARGETS = {
    "pager": ("MeshCore", "heltec_v4_companion_radio_ble"),
    "repeater": ("MeshCoreTel-firmware", "heltec_v4_repeater_mqtt"),
}

MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"]


def build_date():
    d = datetime.date.today()
    return f"{d.day:02d} {MONTHS[d.month - 1]} {d.year}"


def prefix_map_flags():
    """-ffile-prefix-map для папки PlatformIO и репо в обоих написаниях слешей (PlatformIO на Windows отдаёт
    компилятору пути с прямыми слешами, но на всякий случай закрыт и обратный вариант)."""
    flags = []
    for path, new in ((CORE_DIR, "pio"), (ROOT, "ylgr")):
        for p in {path, path.replace("\\", "/")}:
            if " " in p:
                print(f"[WARN] путь с пробелом не передаю в -ffile-prefix-map: {p}")
                continue
            flags.append(f"-ffile-prefix-map={p}={new}")
    return flags


def pio_command():
    """pio из PATH, иначе модуль platformio того же Python, которым запущен скрипт."""
    exe = shutil.which("pio") or shutil.which("platformio")
    if exe:
        return [exe]
    if importlib.util.find_spec("platformio"):
        return [sys.executable, "-m", "platformio"]
    sys.exit("[FATAL] PlatformIO не найден: python -m pip install platformio (или добавь pio в PATH)")


def main():
    ap = argparse.ArgumentParser(description="Сборка прошивок ylgr в отдельной папке PlatformIO")
    ap.add_argument("target", choices=sorted(TARGETS), help="что собирать")
    ap.add_argument("--public", action="store_true",
                    help="сборка для выпуска: ylgr.local.json не читается, пути этого ПК в бинарник не попадают")
    ap.add_argument("pio_args", nargs="*", help="аргументы для pio run после --, например: -- -t clean")
    args = ap.parse_args()

    project, env_name = TARGETS[args.target]
    if not os.path.isdir(os.path.join(ROOT, project)):
        sys.exit(f"[FATAL] нет папки {project}/: сначала python scripts/sources.py restore")
    if args.public:
        # Never pass local defines, private include paths or custom hooks to a release.
        if os.path.exists(os.path.join(ROOT, project, "platformio.local.ini")):
            sys.exit("[FATAL] --public requires a tree without platformio.local.ini")
        if args.pio_args:
            sys.exit("[FATAL] --public does not accept additional PlatformIO arguments")
        env = {k: v for k, v in os.environ.items()
               if not k.upper().startswith("PLATFORMIO_") and
               k.upper() not in ("CPPFLAGS", "CFLAGS", "CXXFLAGS", "LDFLAGS", "CPATH", "PYTHONPATH")}
        env["PLATFORMIO_CORE_DIR"] = CORE_DIR
    else:
        env = dict(os.environ, PLATFORMIO_CORE_DIR=CORE_DIR)
    flags = [f"-D FIRMWARE_BUILD_DATE='\"{build_date()}\"'"]
    if args.target == "pager" and not args.public:
        prefix = _localcfg.hub_prefix()
        if prefix:
            flags.append("-D YLGR_HUB_PREFIX=" + ",".join(f"0x{b:02X}" for b in prefix))
        else:
            print("[INFO] hub_pubkey_prefix не задан в ylgr.local.json: пейджер собирается без хаба")
    if not args.public:
        flags += ["-D " + d for d in _localcfg.extra_defines(args.target)]
    if args.public:
        flags += prefix_map_flags()
    env["PLATFORMIO_BUILD_FLAGS"] = " ".join([env.get("PLATFORMIO_BUILD_FLAGS", "")] + flags).strip()
    cmd = [*pio_command(), "run", "-d", os.path.join(ROOT, project), "-e", env_name, *args.pio_args]
    print(f"[BUILD] PLATFORMIO_CORE_DIR={CORE_DIR}")
    print(f"[BUILD] PLATFORMIO_BUILD_FLAGS={env['PLATFORMIO_BUILD_FLAGS']}")
    print("[BUILD] " + " ".join(cmd))
    rc = subprocess.run(cmd, env=env).returncode
    if rc == 0:
        print(f"[OK] {os.path.join(project, '.pio', 'build', env_name, 'firmware.bin')}")
    sys.exit(rc)


if __name__ == "__main__":
    main()
