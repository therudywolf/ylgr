#!/usr/bin/env python3
"""
Безопасная прошивка кастомного билда Ylgr в пейджер Heltec V4 без потери данных.
- Находит плату по MAC из ylgr.local.json (pager_mac) и не пишет в хаб (hub_mac) и другие ESP32 (never_touch_macs).
  Без pager_mac порт задаётся руками: --port COMx.
- При флаге --backup предварительно сливает свежий бэкап NVS + SPIFFS в backups/pager/snap_<время>/.
- Пишет ТОЛЬКО раздел приложения 0x10000 (ключи, контакты, каналы и настройки остаются нетронутыми).

Запуск:
  python scripts/flash_safe.py
  python scripts/flash_safe.py --backup
  python scripts/flash_safe.py --port COM5 --backup
"""

import argparse
import datetime
import os
import subprocess
import sys

import _flashlib as fl
import _localcfg

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_BIN = os.path.join(
    ROOT, "MeshCore", ".pio", "build", "heltec_v4_companion_radio_ble", "firmware.bin"
)
PAGER_MAC, HUB_MAC, NEVER_TOUCH = _localcfg.board_macs()
NEVER_TOUCH_MACS = NEVER_TOUCH | ({HUB_MAC} if HUB_MAC else set())   # чужие ESP32 и свой хаб
FW_MARKER = b"Ylgr by RudyWolf (Heltec V4)"   # модель для приложения по BLE: есть только в прошивке пейджера
FOREIGN_MARKERS = (b"Ylgr-RudyWolf/",)       # CLIENT_VERSION хаба: такой образ в пейджер не пишем


def find_pager_port():
    return fl.find_port(PAGER_MAC, NEVER_TOUCH_MACS)


def main():
    ap = argparse.ArgumentParser(description="Safe Heltec V4 Pager updater (0x10000 only)")
    ap.add_argument("--port", help="Явный COM-порт (по умолчанию ищется по pager_mac из ylgr.local.json)")
    ap.add_argument("--bin", default=DEFAULT_BIN, help="Путь к firmware.bin")
    ap.add_argument("--backup", action="store_true", help="Сделать свежий бэкап NVS + SPIFFS перед записью")
    ap.add_argument("--force", action="store_true",
                    help="Обойти проверки серийника/MAC (для --port) и образа (0xE9, размер, маркер). На свой риск")
    ap.add_argument("--yes", action="store_true",
                    help="Не спрашивать подтверждение, если pager_mac не задан в ylgr.local.json")
    ap.add_argument("--reset-otadata", action="store_true",
                    help="После записи стереть только otadata (0xe000..0xffff), если загрузчик уходит в OTA-слот app1")
    args = ap.parse_args()
    ESPTOOL = fl.pick_esptool()

    if not os.path.exists(args.bin):
        print(f"[ERR] Не найден файл прошивки: {args.bin}")
        print("Сначала собери проект: python scripts\\build.py pager")
        sys.exit(1)

    fl.check_image(args.bin, FW_MARKER, args.force, FOREIGN_MARKERS)

    if args.port:
        port = args.port
        fl.check_explicit_port(port, PAGER_MAC, NEVER_TOUCH_MACS, args.force)
    else:
        port = find_pager_port()
    if not port:
        if PAGER_MAC:
            print(f"[ERR] Пейджер Heltec V4 ({PAGER_MAC}) не найден среди USB-портов!")
        else:
            print("[ERR] pager_mac не задан в ylgr.local.json: укажи порт пейджера, --port COMx")
        fl.list_ports_hint()
        sys.exit(1)
    # MAC по данным самого esptool, до любых записей
    fl.check_board_mac(ESPTOOL, port, PAGER_MAC, NEVER_TOUCH_MACS, args.force, key="pager_mac",
                       assume_yes=args.yes)

    print(f"[OK] Найден пейджер Heltec V4 на порту {port}")
    print(f"[OK] Файл прошивки: {args.bin} ({os.path.getsize(args.bin)} байт)")

    if args.backup:
        ts = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
        bdir = os.path.join(ROOT, "backups", "pager", f"snap_{ts}")
        os.makedirs(bdir, exist_ok=True)
        for fname, addr, length in [("boot_nvs_ota.bin", "0x0", "0x10000"), ("spiffs.bin", "0xc90000", "0x360000")]:
            out_file = os.path.join(bdir, fname)
            print(f"[BACKUP] Читаю {fname} ({addr}, {length})...")
            subprocess.run(
                # --chip обязателен: без него esptool 5.x не поднимает stub и читает флеш в ~16 раз медленнее (3.4 МБ ≈ 13 мин)
                [*ESPTOOL, "--chip", "esp32s3", "--port", port, "--baud", "921600", "--after", "no_reset", "read_flash", addr, length, out_file],
                check=True,
            )
        print(f"[OK] Бэкап сохранён в {bdir}")

    def write_app(extra, note):
        print(f"[FLASH] Записываю приложение по адресу 0x10000 ({note}; NVS и SPIFFS не затрагиваются)...")
        return subprocess.run(
            [
                *ESPTOOL,
                "--chip", "esp32s3",
                "--port", port,
                *extra,
                "--before", "default_reset", "--after", "no_reset",
                "write_flash",
                "--flash_mode", "keep", "--flash_freq", "keep", "--flash_size", "keep",
                "0x10000", args.bin,
            ]
        ).returncode == 0

    # Сначала быстрый путь со stub (~12 с, так же шьётся репитер). Если он не прошёл — проверенный медленный через ROM
    # (--no-stub, ~110 с). Недописанный раздел приложения не страшен: вторая попытка перезаписывает его целиком,
    # а esptool после записи сверяет хеш.
    if not write_app(["--baud", "921600"], "stub, быстрая запись"):
        print("[WARN] Быстрая запись не прошла, повторяю через ROM USB-JTAG (--no-stub)")
        if not write_app(["--no-stub"], "ROM USB-JTAG, --no-stub"):
            sys.exit("[FAIL] Прошивка не записана: плата осталась в загрузчике, повторите запуск скрипта")
    # Плату перезапускаем только после проверки otadata (см. _flashlib.check_otadata)
    otadata_ok = fl.check_otadata(ESPTOOL, port)
    if args.reset_otadata:
        if not fl.reset_otadata(ESPTOOL, port):
            print("[WARN] otadata не стёрта, плата перезапускается как есть")
        else:
            otadata_ok = True
    elif not otadata_ok:
        print("[WARN] Плата перезапускается как есть (без --reset-otadata)")
    reset_ok = fl.hard_reset(ESPTOOL, port)
    if not reset_ok:
        print("[WARN] Не удалось перезапустить плату командой: нажми RST или переткни USB")
    if reset_ok and otadata_ok:
        print("[DONE] Кастомная прошивка успешно записана, проверена и запущена!")
    else:
        print("[DONE] Прошивка записана и проверена, но запуск новой версии не подтверждён (см. предупреждения выше)")


if __name__ == "__main__":
    main()
