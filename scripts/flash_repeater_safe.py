#!/usr/bin/env python3
"""
Безопасная прошивка кастомного билда Ylgr в стационарный репитер-хаб (Heltec V4.3, усилитель KCT8103L).
ВАЖНО (ЗАЩИТА ВЫХОДНОГО КАСКАДА PA 28 dBm):
- По умолчанию ВСЕГДА использует --after no_reset, чтобы плата оставалась в ROM Bootloader (RF = ВЫКЛ)
  и НЕ выходила в эфир без подключенной 868 МГц антенны за компьютером!
- Находит плату по MAC из ylgr.local.json (hub_mac) и не пишет в пейджер (pager_mac) и другие ESP32
  (never_touch_macs). Без hub_mac порт задаётся руками: --port COMx.
- При флаге --backup сливает бэкап NVS + SPIFFS в backups/hub/snap_<время>/.
- Пишет ТОЛЬКО раздел приложения 0x10000 и сверяет MD5 через verify_flash (ключи, Wi-Fi, MQTT, пароли сохраняются).

Запуск (без антенны, в режиме загрузчика — безопасно!):
  python scripts/flash_repeater_safe.py
  python scripts/flash_repeater_safe.py --backup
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
    ROOT, "MeshCoreTel-firmware", ".pio", "build", "heltec_v4_repeater_mqtt", "firmware.bin"
)
PAGER_MAC, HUB_MAC, NEVER_TOUCH = _localcfg.board_macs()
NEVER_TOUCH_MACS = NEVER_TOUCH | ({PAGER_MAC} if PAGER_MAC else set())   # чужие ESP32 и свой пейджер
FW_MARKER = b"Ylgr-RudyWolf/"                       # CLIENT_VERSION хаба
FOREIGN_MARKERS = (b"Ylgr by RudyWolf (Heltec V4)",)   # модель пейджера для BLE: такой образ в хаб не пишем


def find_repeater_port():
    return fl.find_port(HUB_MAC, NEVER_TOUCH_MACS)


def main():
    ap = argparse.ArgumentParser(description="Safe Heltec V4.3 Repeater updater (RF-safe --after no_reset)")
    ap.add_argument("--port", help="Явный COM-порт (по умолчанию ищется по hub_mac из ylgr.local.json)")
    ap.add_argument("--bin", default=DEFAULT_BIN, help="Путь к firmware.bin")
    ap.add_argument("--backup", action="store_true", help="Сделать свежий бэкап NVS + SPIFFS перед записью")
    ap.add_argument(
        "--boot-with-antenna",
        action="store_true",
        help="Перезагрузить в рабочую прошивку после записи (ТОЛЬКО если накручена антенна 868 МГц!)",
    )
    ap.add_argument("--force", action="store_true",
                    help="Обойти проверки серийника/MAC (для --port) и образа (0xE9, размер, маркер). На свой риск")
    ap.add_argument("--yes", action="store_true",
                    help="Не спрашивать подтверждение, если hub_mac не задан в ylgr.local.json")
    ap.add_argument("--reset-otadata", action="store_true",
                    help="После записи стереть только otadata (0xe000..0xffff), если загрузчик уходит в OTA-слот app1")
    args = ap.parse_args()
    ESPTOOL = fl.pick_esptool()

    if not os.path.exists(args.bin):
        print(f"[ERR] Не найден файл прошивки: {args.bin}")
        print("Сначала собери проект: python scripts\\build.py repeater")
        sys.exit(1)

    fl.check_image(args.bin, FW_MARKER, args.force, FOREIGN_MARKERS)

    if args.port:
        port = args.port
        fl.check_explicit_port(port, HUB_MAC, NEVER_TOUCH_MACS, args.force)
    else:
        port = find_repeater_port()
    if not port:
        if HUB_MAC:
            print(f"[ERR] Репитер-хаб ({HUB_MAC}) не найден среди USB-портов!")
        else:
            print("[ERR] hub_mac не задан в ylgr.local.json: укажи порт хаба, --port COMx")
        fl.list_ports_hint()
        sys.exit(1)
    # MAC по данным самого esptool (--after no_reset: плата остаётся в загрузчике), до любых записей
    fl.check_board_mac(ESPTOOL, port, HUB_MAC, NEVER_TOUCH_MACS, args.force, key="hub_mac",
                       assume_yes=args.yes)

    after_mode = "hard_reset" if args.boot_with_antenna else "no_reset"
    print(f"[OK] Найден репитер Heltec V4.3 на порту {port}")
    print(f"[OK] Файл прошивки: {args.bin} ({os.path.getsize(args.bin)} байт)")
    print(f"[RF-SAFE] Режим после прошивки: --after {after_mode} ({'ЗАПУСК С АНТЕННОЙ' if args.boot_with_antenna else 'ОСТАЁТСЯ В BOOTLOADER, ПЕРЕДАТЧИК ВЫКЛЮЧЕН'})")

    try:
        if args.backup:
            ts = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
            bdir = os.path.join(ROOT, "backups", "hub", f"snap_{ts}")
            os.makedirs(bdir, exist_ok=True)
            for fname, addr, length in [("boot_nvs_ota.bin", "0x0", "0x10000"), ("spiffs.bin", "0xc90000", "0x360000")]:
                out_file = os.path.join(bdir, fname)
                print(f"[BACKUP] Читаю {fname} ({addr}, {length})...")
                subprocess.run(
                    # --chip обязателен: без него esptool 5.x не поднимает stub и читает флеш в ~16 раз медленнее
                    [*ESPTOOL, "--chip", "esp32s3", "--port", port, "--baud", "921600", "--before", "default_reset", "--after", "no_reset", "read_flash", addr, length, out_file],
                    check=True,
                )
            print(f"[OK] Бэкап сохранён в {bdir}")

        print("[FLASH] Записываю приложение по адресу 0x10000 (ключи, Wi-Fi и MQTT в SPIFFS не затрагиваются)...")
        subprocess.run(
            [
                *ESPTOOL, "--chip", "esp32s3",
                "--port", port, "--baud", "921600",
                "--before", "default_reset", "--after", "no_reset",
                "write_flash", "-z",
                "--flash_mode", "keep", "--flash_freq", "keep", "--flash_size", "keep",
                "0x10000", args.bin,
            ],
            check=True,
        )

        print("[VERIFY] Проверяю контрольную сумму записанной прошивки (плата остаётся в Bootloader)...")
        subprocess.run(
            [
                *ESPTOOL, "--chip", "esp32s3",
                "--port", port, "--baud", "921600",
                "--before", "default_reset", "--after", "no_reset",
                "verify_flash", "0x10000", args.bin,
            ],
            check=True,
        )

        # otadata смотрим до возможного перезапуска (плата остаётся в загрузчике, радио выключено)
        otadata_ok = fl.check_otadata(ESPTOOL, port)
        if args.reset_otadata:
            if fl.reset_otadata(ESPTOOL, port):
                otadata_ok = True
            else:
                print("[WARN] otadata не стёрта")
        elif not otadata_ok:
            print("[WARN] Без --reset-otadata плата может загрузить старый OTA-слот")
        reset_ok = True
        if args.boot_with_antenna:
            reset_ok = fl.hard_reset(ESPTOOL, port)
            if not reset_ok:
                print("[WARN] Не удалось перезапустить плату командой: нажми RST (антенна должна быть накручена)")
    except subprocess.CalledProcessError as e:
        print(f"[FAIL] esptool завершился с кодом {e.returncode}: плата осталась в ROM-загрузчике, радио выключено; запусти скрипт ещё раз")
        sys.exit(1)

    if args.boot_with_antenna:
        if reset_ok and otadata_ok:
            print("[DONE] Прошивка проверена и запущена!")
        else:
            print("[DONE] Прошивка записана и проверена, но запуск новой версии не подтверждён (см. предупреждения выше)")
    else:
        print("[DONE] Прошивка успешно записана и проверена! Плата заблокирована в ROM Bootloader (RF = 0 мВт).")
        print("       Теперь можно безопасно отключить USB, прикрутить антенну 868 МГц и подать питание!")


if __name__ == "__main__":
    main()
