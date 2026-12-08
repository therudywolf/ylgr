#!/usr/bin/env python3
"""
Выгружает правки репитера-хаба из клона MeshCoreTel-firmware/ (только закоммиченные: сначала git commit в клоне):
  - серию коммитов base..HEAD в patches/repeater/ (из неё клон поднимается с нуля: python scripts/sources.py restore);
  - изменённые и добавленные файлы целиком в overlays/repeater/ (для чтения и ручного переноса).
То же самое: python scripts/sources.py save repeater
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sources  # noqa: E402


def main():
    ok = sources.export(["repeater"])
    return sources.overlays(["repeater"]) and ok


if __name__ == "__main__":
    sys.exit(0 if main() else 1)
