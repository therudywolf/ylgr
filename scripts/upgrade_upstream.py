#!/usr/bin/env python3
"""
Перенос правок пейджера Ylgr на новый релиз официального MeshCore.

Пример, когда выйдет условный companion-v1.19.0:
  python scripts/upgrade_upstream.py companion-v1.19.0

Что делает: берёт все наши правки ветки из patches/sources.json одним диффом (git diff base..HEAD в клоне MeshCore/),
создаёт ветку ylgr-pager-<тег> от нового тега и накатывает дифф с 3-way merge. Если всё легло, перегенерирует шрифт.
Коммитить, собирать и править patches/sources.json (base = коммит тега, branch = новая ветка) — руками, см. вывод.
"""

import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MC_DIR = os.path.join(ROOT, "MeshCore")
MANIFEST = os.path.join(ROOT, "patches", "sources.json")
FONT_GEN = os.path.join(ROOT, "scripts", "gen_cyrillic_font.py")


def run(cmd, check=True):
    print(">", " ".join(cmd))
    return subprocess.run(cmd, check=check)


def main():
    if len(sys.argv) < 2:
        print("Использование: python scripts/upgrade_upstream.py <новый-тег-meshcore>")
        print("Например:      python scripts/upgrade_upstream.py companion-v1.19.0")
        sys.exit(1)

    tag = sys.argv[1]
    branch_name = f"ylgr-pager-{tag}"
    with open(MANIFEST, encoding="utf-8") as f:
        fw = json.load(f)["pager"]

    dirty = subprocess.run(["git", "-C", MC_DIR, "status", "--porcelain", "--untracked-files=no"],
                           capture_output=True, text=True, check=True).stdout.strip()
    if dirty:
        sys.exit(f"[ERR] В MeshCore/ есть незакоммиченные правки, сначала закоммить их:\n{dirty}")

    print(f"=== 1. Наши правки: git diff {fw['base'][:9]}..{fw['branch']} ===")
    diff = subprocess.run(["git", "-C", MC_DIR, "diff", "--binary", fw["base"], fw["branch"]],
                          capture_output=True, check=True).stdout
    fd, patch_file = tempfile.mkstemp(suffix=".patch")
    with os.fdopen(fd, "wb") as f:
        f.write(diff)
    print(f"    {len(diff)} байт")

    try:
        print(f"=== 2. Скачиваю тег {tag} из официального репозитория MeshCore ===")
        run(["git", "-C", MC_DIR, "fetch", "origin", "tag", tag])

        print(f"=== 3. Создаю ветку {branch_name} от {tag} ===")
        run(["git", "-C", MC_DIR, "checkout", "-B", branch_name, f"tags/{tag}"])

        print("=== 4. Накатываю правки (3-way merge) ===")
        res = run(["git", "-C", MC_DIR, "apply", "--3way", patch_file], check=False)
    finally:
        os.remove(patch_file)

    if res.returncode == 0:
        # Генератор шрифта запускаем только на чисто лёгший дифф: при конфликтах он перезаписал бы файл поверх них
        run([sys.executable, FONT_GEN], check=True)
    else:
        print("\n[ВНИМАНИЕ] Часть файлов в новом релизе изменилась рядом с нашими правками.")
        print("Проверь конфликты: git -C MeshCore status")
        print("Наша прошлая версия этих файлов целиком лежит в overlays/pager/ для сверки.")
        sys.exit(2)

    print(f"\n[OK] Правки легли поверх {tag} (ветка {branch_name}, изменения пока не закоммичены).")
    print("Дальше:")
    print("  1. поправь FIRMWARE_VERSION в MeshCore/variants/heltec_v4/platformio.ini;")
    print("  2. python scripts/build.py pager, затем python scripts/flash_safe.py --backup;")
    print(f"  3. git -C MeshCore commit -am \"Ylgr vX.Y: MeshCore {tag}\";")
    print(f"  4. в patches/sources.json: base = коммит тега {tag}, branch = {branch_name};")
    print("  5. python scripts/sources.py save pager")


if __name__ == "__main__":
    main()
