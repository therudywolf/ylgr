#!/usr/bin/env python3
"""
Демо-снимок экранов пейджера: docs/img/pager-screens.png. Данные в сценариях preview.cpp выдуманные.
Берёт настоящий код отрисовки из overlays/pager/ (клон MeshCore не нужен), собирает в Docker (g++)
и склеивает кадры в один лист.
  python tools/ui_preview/demo_sheet.py
Нужны: Docker, образ с g++ (UI_PREVIEW_IMAGE, по умолчанию gcc:13), Pillow.
"""
import os
import shutil
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
IMAGE = os.environ.get("UI_PREVIEW_IMAGE", "gcc:13")
OUT_PNG = os.path.join(ROOT, "docs", "img", "pager-screens.png")
SCALE = 5
PIX, BG = (190, 235, 255), (6, 8, 12)

FRAMES = [("03_home_idle", "home"), ("10_contacts", "contacts"), ("07_menu_mid", "menu"),
          ("17_archive", "message archive"), ("16_air", "air"), ("18_hub", "hub status"),
          ("11_sys_diag", "system diagnostics"), ("04_home_unread", "home, new message")]


def load(path):
    rows = [l.rstrip("\n") for l in open(path, encoding="utf-8")]
    img = Image.new("RGB", (128 * SCALE, 64 * SCALE), BG)
    dr = ImageDraw.Draw(img)
    for y, row in enumerate(rows[:64]):
        for x, c in enumerate(row[:128]):
            if c == "1":
                dr.rectangle([x * SCALE, y * SCALE, x * SCALE + SCALE - 2, y * SCALE + SCALE - 2], fill=PIX)
    return img


def main():
    with tempfile.TemporaryDirectory() as tmp:
        src = open(os.path.join(HERE, "preview.cpp"), encoding="utf-8").read()
        shutil.copytree(os.path.join(HERE, "stubs"), os.path.join(tmp, "stubs"))
        shutil.copy(os.path.join(HERE, "glcdfont.c"), tmp)
        open(os.path.join(tmp, "preview.cpp"), "w", encoding="utf-8").write(src)
        ov = os.path.join(ROOT, "overlays", "pager")
        os.makedirs(os.path.join(tmp, "out"))
        cmd = ("g++ -std=c++17 -O0 -Wno-unused-function -I /w/stubs -I /ov/src "
               "-I /ov/examples/companion_radio/ui-new -I /w /w/preview.cpp -o /tmp/preview && /tmp/preview /w/out")
        env = dict(os.environ, MSYS_NO_PATHCONV="1")
        r = subprocess.run(["docker", "run", "--rm", "-v", f"{tmp}:/w", "-v", f"{ov}:/ov:ro", "--entrypoint", "sh",
                            IMAGE, "-c", cmd], capture_output=True, text=True, env=env)
        if r.returncode:
            sys.stderr.write(r.stderr[-3000:])
            sys.exit(r.returncode)
        w, h = 128 * SCALE, 64 * SCALE
        pad, lab, cols = 8, 18, 2
        rows = (len(FRAMES) + cols - 1) // cols
        sheet = Image.new("RGB", (cols * (w + pad) + pad, rows * (h + pad + lab) + pad), (28, 30, 36))
        d = ImageDraw.Draw(sheet)
        for i, (n, label) in enumerate(FRAMES):
            x, y = pad + (i % cols) * (w + pad), pad + (i // cols) * (h + pad + lab)
            d.text((x, y), label, fill=(160, 170, 185))
            sheet.paste(load(os.path.join(tmp, "out", n + ".txt")), (x, y + lab))
        sheet = sheet.resize((1280, round(sheet.height * 1280 / sheet.width)), Image.LANCZOS)
        os.makedirs(os.path.dirname(OUT_PNG), exist_ok=True)
        sheet.convert("P", palette=Image.ADAPTIVE, colors=32).save(OUT_PNG, optimize=True)
        print(OUT_PNG, os.path.getsize(OUT_PNG))


if __name__ == "__main__":
    main()
