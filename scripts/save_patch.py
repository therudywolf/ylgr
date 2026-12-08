#!/usr/bin/env python3
"""
Выгружает правки пейджера из клона MeshCore/ (только закоммиченные: сначала git commit в клоне):
  - серию коммитов base..HEAD в patches/pager/ (из неё клон поднимается с нуля: python scripts/sources.py restore);
  - изменённые и добавленные файлы целиком в overlays/pager/ (для чтения и ручного переноса).
То же самое: python scripts/sources.py save pager
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sources  # noqa: E402


def main():
    ok = sources.export(["pager"])
    return sources.overlays(["pager"]) and ok


if __name__ == "__main__":
    sys.exit(0 if main() else 1)
