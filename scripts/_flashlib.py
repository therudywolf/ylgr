"""
Общие помощники скриптов прошивки (flash_safe.py, flash_repeater_safe.py): выбор esptool, поиск порта,
проверка платы по серийнику/MAC и проверка образа перед записью. Сам ничего не пишет во флеш,
кроме явного reset_otadata() (только 0xe000..0xffff, и только после сверки таблицы разделов).

MAC своих плат и список чужих ESP32 этого ПК, в которые писать нельзя, берутся из ylgr.local.json
(scripts/_localcfg.py). Без MAC платы порт задаётся руками (--port), а проверяется только список чужих.
"""

import binascii
import os
import re
import struct
import subprocess
import sys
import tempfile

INSTALL_HINT = "python -m pip install esptool pyserial (в тот Python, которым запускаешь скрипты)"

try:
    import serial.tools.list_ports
except ImportError:
    sys.exit(f"[FATAL] нет модуля pyserial: {INSTALL_HINT}")

# esptool рисует полосу прогресса символами Unicode; в консоли cp1251/через пайп он падает с UnicodeEncodeError
# посреди записи. Дочерние процессы наследуют окружение.
os.environ["PYTHONUTF8"] = "1"
os.environ["PYTHONIOENCODING"] = "utf-8"

# Размер раздела app0 в default_16MB.csv (обе платы): 0x10000 + 0x640000. Больший образ не влезет.
APP_PARTITION_SIZE = 0x640000
# Образ приложения ESP-IDF: 24 байта заголовка + 8 байт заголовка первого сегмента, дальше esp_app_desc_t с magic
# 0xABCD5432. У загрузчика и склеенного образа (он начинается с загрузчика) по смещению 0x20 его нет.
APP_DESC_OFFSET = 0x20
APP_DESC_MAGIC = struct.pack("<I", 0xABCD5432)
OTADATA_ADDR = 0xE000
OTADATA_SIZE = 0x2000
PTABLE_ADDR = 0x8000
PTABLE_SIZE = 0x1000


def _esptool_ok(cmd, env=None):
    try:
        return subprocess.run(cmd + ["version"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                              timeout=60).returncode == 0
    except (OSError, subprocess.SubprocessError):
        return False


def _esptool_major(cmd, env=None):
    """Старшая цифра версии esptool (`esptool version`) или None, если он не запускается."""
    try:
        res = subprocess.run(cmd + ["version"], env=env, capture_output=True, text=True, encoding="utf-8",
                             errors="replace", timeout=60)
    except (OSError, subprocess.SubprocessError):
        return None
    if res.returncode != 0:
        return None
    m = re.search(r"\bv?(\d+)\.\d+", res.stdout)
    return int(m.group(1)) if m else 0


def pick_esptool():
    """Какой esptool запускать (по убыванию предпочтения):
    1) ~/.platformio/tools/esptool-venv — свой venv со свежим esptool 5.x и своим click: не зависит ни от системного
       Python, ни от `pio run`, который откатывает packages/tool-esptoolpy на 4.5.1 (по USB-JTAG ~26 кбит/с);
    2) ~/.platformio/tools/tool-esptoolpy (5.0.1) через PYTHONPATH — падает на click >= 8.2;
    3) штатный `python -m esptool` (сейчас 4.5.1: запись нормальная, бэкап SPIFFS ~18 мин)."""
    tools = os.path.join(os.path.expanduser("~"), ".platformio", "tools")
    venv_py = os.path.join(tools, "esptool-venv", "Scripts" if os.name == "nt" else "bin",
                           "python.exe" if os.name == "nt" else "python")
    clean_env = {k: v for k, v in os.environ.items() if k != "PYTHONPATH"}
    if os.path.isfile(venv_py) and _esptool_ok([venv_py, "-m", "esptool"], clean_env):
        os.environ.pop("PYTHONPATH", None)          # иначе venv подхватит старый esptool из PYTHONPATH
        return [venv_py, "-m", "esptool"]
    esp5 = os.path.join(tools, "tool-esptoolpy")
    if os.path.isdir(esp5):
        pp = esp5 + os.pathsep + os.environ.get("PYTHONPATH", "")
        if _esptool_ok([sys.executable, "-m", "esptool"], dict(os.environ, PYTHONPATH=pp)):
            os.environ["PYTHONPATH"] = pp
            return [sys.executable, "-m", "esptool"]
    fallback = [sys.executable, "-m", "esptool"]
    major = _esptool_major(fallback)
    if major is None:
        sys.exit(f"[FATAL] esptool не найден: {INSTALL_HINT}")
    if major < 5:
        print(f"[WARN] esptool {major}.x: запись нормальная, но бэкап SPIFFS займёт около 18 минут "
              f"(с esptool 5.x около 30 с: python -m pip install \"esptool>=5.1\")")
    return fallback


def _ids(p):
    """Строка серийника + hwid порта в верхнем регистре (ESP32-S3 USB-JTAG отдаёт MAC как серийник)."""
    return ((p.serial_number or "") + " " + (p.hwid or "")).upper()


def find_port(expected, never):
    """Порт платы с серийником expected; порты с серийниками из never пропускаются. Без expected — None."""
    if not expected:
        return None
    for p in serial.tools.list_ports.comports():
        ids = _ids(p)
        if any(bad in ids for bad in never):
            continue
        if expected in ids:
            return p.device
    return None


def list_ports_hint():
    for p in serial.tools.list_ports.comports():
        print("  Вижу порт:", p.device, p.hwid)


def check_explicit_port(port, expected, never, force):
    """--port задан руками: серийник порта обязан совпасть с ожидаемой платой, иначе exit 2 (без --force).
    Порты из never запрещены всегда, --force их не пускает. Без expected (MAC не задан) — только проверка never."""
    never = set(never)
    match = [p for p in serial.tools.list_ports.comports() if p.device.upper() == port.upper()]
    for p in match:
        if any(bad in _ids(p) for bad in never):
            print(f"[FATAL] Порт {port} принадлежит другому устройству ({p.hwid})! Отмена.")
            sys.exit(2)
    if not expected:
        print(f"[WARN] MAC платы не задан в ylgr.local.json: порт {port} проверен только по never_touch_macs")
        return
    if match and any(expected in _ids(p) for p in match):
        return
    if not match:
        why = f"порт {port} не найден среди USB-портов, серийник проверить нельзя"
    else:
        why = f"серийник порта {port} ({match[0].serial_number or match[0].hwid}) не равен ожидаемому {expected}"
    if force:
        print(f"[WARN] {why}; продолжаю из-за --force")
        return
    print(f"[FATAL] {why}. Отмена (обойти: --force, на свой риск).")
    list_ports_hint()
    sys.exit(2)


def read_board_mac(esptool, port, after="no_reset"):
    """MAC платы по данным самого esptool (все найденные MAC в верхнем регистре) или None."""
    res = subprocess.run([*esptool, "--chip", "esp32s3", "--port", port, "--before", "default_reset",
                          "--after", after, "read_mac"], capture_output=True, text=True, encoding="utf-8",
                         errors="replace")
    if res.returncode != 0:
        for line in (res.stderr or res.stdout or "").strip().splitlines()[-3:]:
            print(f"  esptool: {line}")
        return None
    macs = {m.upper() for m in re.findall(r"MAC:\s*((?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2})", res.stdout)}
    return macs or None


def confirm(question, assume_yes=False):
    """Да/нет у человека за консолью. --yes отвечает «да» сам; без консоли (пайп, CI) ответ — «нет»."""
    if assume_yes:
        return True
    if not sys.stdin or not sys.stdin.isatty():
        print(f"[ERR] {question} Подтвердить некому (нет консоли): запусти в терминале или добавь --yes")
        return False
    try:
        answer = input(f"{question} [y/N]: ")
    except EOFError:
        return False
    return answer.strip().lower() in ("y", "yes", "д", "да")


def check_board_mac(esptool, port, expected, never, force, key="pager_mac", assume_yes=False):
    """Читает MAC esptool'ом перед первой записью. Плата из never — exit 2 всегда, несовпадение с expected —
    exit 2 без --force. Без expected (MAC не задан в ylgr.local.json, ключ key) плату узнать не по чему:
    скрипт показывает её MAC и спрашивает подтверждение (--yes отвечает за человека)."""
    never = set(never)
    macs = read_board_mac(esptool, port)
    if macs is None:
        print(f"[FATAL] Не удалось прочитать MAC платы на {port} (плата в режиме загрузчика? порт занят?). Отмена.")
        sys.exit(2)
    print(f"[OK] MAC платы по esptool: {', '.join(sorted(macs))}")
    if macs & never:
        print(f"[FATAL] На порту {port} другое устройство ({', '.join(sorted(macs & never))})! Отмена.")
        sys.exit(2)
    if not expected:
        print(f"[INFO] {key} не задан в ylgr.local.json, поэтому скрипт не знает, та ли это плата. Впиши этот MAC "
              f"в {key}: тогда он сам найдёт плату и откажется писать в другую")
        if not confirm(f"Писать в плату {', '.join(sorted(macs))} на порту {port}?", assume_yes):
            print("[FATAL] Отмена: запись не подтверждена.")
            sys.exit(2)
        return
    if expected not in macs:
        if force:
            print(f"[WARN] MAC платы не равен ожидаемому {expected}; продолжаю из-за --force")
        else:
            print(f"[FATAL] MAC платы не равен ожидаемому {expected}. Отмена (обойти: --force, на свой риск).")
            sys.exit(2)


def hard_reset(esptool, port):
    """Перезапуск платы в прошивку (read_mac с --after hard_reset). True, если esptool отработал без ошибки."""
    res = subprocess.run([*esptool, "--chip", "esp32s3", "--port", port, "--before", "default_reset",
                          "--after", "hard_reset", "read_mac"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return res.returncode == 0


def check_image(path, marker, force, foreign=()):
    """Проверка образа перед записью в 0x10000: байт 0xE9, описатель приложения на 0x20 (склеенный образ и
    загрузчик его не имеют, как их ни назови), размер, имя без 'merged', наш маркер и отсутствие маркеров другой
    платы (foreign): прошивка хаба в пейджер и наоборот не пройдёт."""
    problems = []
    with open(path, "rb") as f:
        data = f.read()
    if not data or data[0] != 0xE9:
        problems.append("первый байт не 0xE9: это не образ приложения ESP32")
    elif data[APP_DESC_OFFSET:APP_DESC_OFFSET + 4] != APP_DESC_MAGIC:
        problems.append("на 0x20 нет описателя приложения (esp_app_desc_t): это загрузчик или склеенный образ "
                        "с 0x0, он затрёт NVS/SPIFFS")
    if len(data) > APP_PARTITION_SIZE:
        problems.append(f"размер {len(data)} Б больше раздела приложения ({APP_PARTITION_SIZE:#x} Б)")
    if "merged" in os.path.basename(path).lower():
        problems.append("имя файла содержит 'merged': склеенный образ с 0x0 затрёт NVS/SPIFFS")
    if marker not in data:
        problems.append(f"в бинарнике нет маркера прошивки {marker.decode()!r} (чужая или стоковая сборка?)")
    for fm in foreign:
        if fm in data:
            problems.append(f"в бинарнике маркер другой платы {fm.decode()!r}: это прошивка не для этого устройства")
    if not problems:
        return
    for pr in problems:
        print(f"[ERR] Образ {path}: {pr}")
    if force:
        print("[WARN] Продолжаю из-за --force")
        return
    print("[FATAL] Образ не прошёл проверку. Отмена (обойти: --force, на свой риск).")
    sys.exit(2)


def _read_flash(esptool, port, addr, size, after="no_reset"):
    """Читает кусок флеша во временный файл, возвращает bytes или None."""
    fd, tmp = tempfile.mkstemp(suffix=".bin")
    os.close(fd)
    try:
        res = subprocess.run([*esptool, "--chip", "esp32s3", "--port", port, "--before", "default_reset",
                              "--after", after, "read_flash", hex(addr), hex(size), tmp],
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if res.returncode != 0:
            return None
        with open(tmp, "rb") as f:
            return f.read()
    finally:
        try:
            os.remove(tmp)
        except OSError:
            pass


def ota_selected_slot(data):
    """Какой OTA-слот выберет загрузчик ESP-IDF по otadata (0x2000 байт с 0xe000): 0 = app0, 1 = app1,
    None = записей нет (загрузчик берёт app0). Как в otatool.py из ESP-IDF: две копии esp_ota_select_entry_t
    (ota_seq, seq_label[20], ota_state, crc) в начале каждого сектора 0x1000; запись верна, если ota_seq не 0xFFFFFFFF
    и crc == crc32(ota_seq) с начальным 0xFFFFFFFF; из верных берётся больший ota_seq, слот = (ota_seq - 1) % 2
    (у обеих плат два OTA-раздела, app0 и app1)."""
    seqs = []
    for off in (0, 0x1000):
        entry = data[off:off + 32]
        if len(entry) < 32:
            continue
        seq, = struct.unpack_from("<I", entry, 0)
        crc, = struct.unpack_from("<I", entry, 28)
        if seq != 0xFFFFFFFF and crc == (binascii.crc32(struct.pack("<I", seq), 0xFFFFFFFF) & 0xFFFFFFFF):
            seqs.append(seq)
    if not seqs:
        return None
    return (max(seqs) - 1) % 2


def check_otadata(esptool, port):
    """После записи app0: загрузчик должен выбрать app0. Если otadata указывает на app1 (так бывает после OTA через
    веб-панель), свежая запись в 0x10000 не запустится. Возвращает True, если выбран app0 или прочитать не удалось
    (тогда только предупреждение)."""
    data = _read_flash(esptool, port, OTADATA_ADDR, OTADATA_SIZE)
    if data is None:
        print("[WARN] Не удалось прочитать otadata (0xe000): выбор OTA-слота не проверен")
        return True
    slot = ota_selected_slot(data)
    if slot is None:
        print("[OK] otadata без записей: загрузчик запустит app0 (0x10000)")
        return True
    if slot == 0:
        print("[OK] otadata указывает на app0 (0x10000): запустится только что записанная прошивка")
        return True
    print("=" * 72)
    print("[WARN] otadata указывает на OTA-слот app1: загрузчик запустит его, а не только что записанный app0")
    print("       (так бывает после OTA через веб-панель). Запусти скрипт ещё раз с --reset-otadata")
    print("       (сотрёт только 0xe000..0xffff, после этого загрузчик возьмёт app0).")
    print("=" * 72)
    return False


def _otadata_in_ptable(table):
    """True, если в таблице разделов есть otadata (data/ota) ровно на 0xe000 размером 0x2000."""
    for i in range(0, len(table) - 31, 32):
        entry = table[i:i + 32]
        if entry[0:2] != b"\xaa\x50":
            break                                        # 0xEB 0xEB (MD5) или пустая запись: таблица кончилась
        ptype, subtype, offset, size = struct.unpack_from("<BBII", entry, 2)
        if ptype == 1 and subtype == 0 and offset == OTADATA_ADDR and size == OTADATA_SIZE:
            return True
    return False


def reset_otadata(esptool, port):
    """Стирает только 0xe000..0xffff, предварительно сверив таблицу разделов (0x8000). Возвращает True при успехе."""
    table = _read_flash(esptool, port, PTABLE_ADDR, PTABLE_SIZE)
    if table is None:
        print("[ERR] Не удалось прочитать таблицу разделов (0x8000): otadata не трогаю")
        return False
    if not _otadata_in_ptable(table):
        print("[ERR] В таблице разделов нет otadata на 0xe000 размером 0x2000: стирание отменено")
        return False
    print("[OTADATA] Таблица разделов подтверждает otadata 0xe000/0x2000; стираю только её (NVS и SPIFFS не трогаю)...")
    res = subprocess.run([*esptool, "--chip", "esp32s3", "--port", port, "--before", "default_reset",
                          "--after", "no_reset", "erase_region", hex(OTADATA_ADDR), hex(OTADATA_SIZE)])
    return res.returncode == 0
