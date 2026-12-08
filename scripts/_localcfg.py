"""
Локальные настройки своих плат: ylgr.local.json в корне репо. В git он не попадает (.gitignore),
шаблон со всеми ключами — ylgr.example.json. Нет файла или ключа — соответствующая функция выключена:

  hub_pubkey_prefix  первые 6 байт (12 hex-цифр) публичного ключа своего хаба: страница ХАБ и пульт хаба
                     в пейджере (scripts/build.py передаёт их флагом -D YLGR_HUB_PREFIX). Пусто — пейджер
                     собирается без хаба и пишет «Хаб не задан».
  pager_mac, hub_mac MAC плат (esptool read-mac, он же серийник USB-порта ESP32-S3): скрипты прошивки
                     находят порт по нему и отказываются писать в другую плату. Пусто — нужен --port,
                     проверяется только, что плата не из never_touch_macs.
  never_touch_macs   другие ESP32 на этом ПК: в них скрипты не пишут никогда, даже с --force.
  extra_defines      доп. макросы своих сборок: {"pager": [...], "repeater": [...]}, элементы NAME или NAME=VALUE.
                     Например, для хаба WEB_PUBLIC_HEALTH=1 (страница /api/health, docs/HUB-HEALTH.md) и
                     YLGR_HUB_PROFILE=1 (разовая настройка радио на первой загрузке). В сборку --public не идут.
  private_words      слова, которых не должно быть в файлах репо (имена, места, адреса): их ищет scripts/check.py.
  private_paths      свои файлы и папки рядом с репо, которым не место в git (заметки, черновики): шаблоны
                     вида "NOTES.md", "drafts/" (папка целиком), "docs/*.local.md". scripts/check.py падает,
                     если такой файл попал в индекс или виден git как новый.
"""

import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PATH = os.path.join(ROOT, "ylgr.local.json")

_MAC_RE = re.compile(r"^(?:[0-9A-F]{2}:){5}[0-9A-F]{2}$")
_DEFINE_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*(?:=[A-Za-z0-9_.]+)?$")


def load():
    """Содержимое ylgr.local.json или {} без файла. Битый JSON — выход с понятной ошибкой."""
    try:
        with open(PATH, encoding="utf-8") as f:
            data = json.load(f)
    except FileNotFoundError:
        return {}
    except (OSError, ValueError) as e:
        sys.exit(f"[FATAL] {PATH}: {e}")
    if not isinstance(data, dict):
        sys.exit(f"[FATAL] {PATH}: ожидается JSON-объект")
    return data


def _mac(value, key):
    if not value:
        return None
    mac = str(value).strip().upper().replace("-", ":")
    if not _MAC_RE.match(mac):
        sys.exit(f"[FATAL] {PATH}: {key} = {value!r} не похож на MAC вида AA:BB:CC:DD:EE:FF")
    return mac


def board_macs(cfg=None):
    """(pager_mac, hub_mac, never_touch) из конфига: MAC в верхнем регистре или None, never_touch — множество."""
    cfg = load() if cfg is None else cfg
    never = cfg.get("never_touch_macs") or []
    if isinstance(never, str):
        never = [never]
    return (_mac(cfg.get("pager_mac"), "pager_mac"), _mac(cfg.get("hub_mac"), "hub_mac"),
            {_mac(m, "never_touch_macs") for m in never if m})


def hub_prefix(cfg=None):
    """6 байт префикса ключа хаба (bytes) или None. Принимает «A1B2C3D4E5F6», «A1 B2 C3 ...», «A1:B2:C3:...»."""
    cfg = load() if cfg is None else cfg
    raw = cfg.get("hub_pubkey_prefix")
    if not raw:
        return None
    digits = re.sub(r"[\s:,-]", "", str(raw))
    if len(digits) < 12 or not re.fullmatch(r"[0-9A-Fa-f]+", digits):
        sys.exit(f"[FATAL] {PATH}: hub_pubkey_prefix = {raw!r}: нужно не меньше 12 hex-цифр (6 байт ключа хаба)")
    return bytes.fromhex(digits[:12])

def extra_defines(target, cfg=None):
    """Доп. макросы сборки target ("pager" или "repeater") из extra_defines: список строк NAME или NAME=VALUE."""
    cfg = load() if cfg is None else cfg
    table = cfg.get("extra_defines") or {}
    if not isinstance(table, dict):
        sys.exit(f"[FATAL] {PATH}: extra_defines должен быть объектом вида {{\"repeater\": [\"NAME=1\"]}}")
    items = table.get(target) or []
    if isinstance(items, str):
        items = [items]
    out = []
    for item in items:
        text = str(item).strip()
        if not _DEFINE_RE.match(text):
            sys.exit(f"[FATAL] {PATH}: extra_defines.{target}: {item!r}: нужен NAME или NAME=VALUE (буквы, цифры, _ и .)")
        out.append(text)
    return out
