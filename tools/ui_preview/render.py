#!/usr/bin/env python3
"""
Превью экранов пейджера на ПК: настоящий код отрисовки (CyberUI.h) + мок SSD1306 в Docker (g++).
  python tools/ui_preview/render.py            # собрать, прогнать, склеить листы в tools/ui_preview/out/
Нужны: Docker и образ с g++ (UI_PREVIEW_IMAGE, по умолчанию gcc:13), Pillow на хосте.
"""
import glob
import os
import subprocess
import sys

from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "tools", "ui_preview", "out")
IMAGE = os.environ.get("UI_PREVIEW_IMAGE", "gcc:13")
SCALE = 3
PIX = (190, 235, 255)      # холодный белый «OLED»
BG = (6, 8, 12)


def run_docker():
    os.makedirs(OUT, exist_ok=True)
    for f in glob.glob(os.path.join(OUT, "*")):
        os.remove(f)
    cmd = (
        "g++ -std=c++17 -O0 -Wall -Wno-unused-function "
        "-I tools/ui_preview/stubs -I MeshCore/src -I MeshCore/examples/companion_radio/ui-new "
        "-I tools/ui_preview tools/ui_preview/preview.cpp -o /tmp/preview && /tmp/preview tools/ui_preview/out"
    )
    env = dict(os.environ, MSYS_NO_PATHCONV="1")
    r = subprocess.run(
        ["docker", "run", "--rm", "-v", f"{ROOT}:/w", "-w", "/w", "--entrypoint", "sh", IMAGE, "-c", cmd],
        capture_output=True, text=True, env=env,
    )
    if r.returncode != 0 and sys.platform == "win32":
        drv, tail = os.path.splitdrive(ROOT)
        wsl_root = "/mnt/" + drv[0].lower() + tail.replace("\\", "/")
        r_wsl = subprocess.run(
            ["wsl", "bash", "-lc", f"cd '{wsl_root}' && {cmd}"],
            capture_output=True, text=True,
        )
        if r_wsl.returncode == 0:
            sys.stdout.write(r_wsl.stdout)
            return
        sys.stderr.write(r_wsl.stderr[-3000:])
    sys.stdout.write(r.stdout)
    sys.stderr.write(r.stderr[-3000:])
    if r.returncode != 0:
        sys.exit(r.returncode)


def load(path):
    rows = [l.rstrip("\n") for l in open(path)]
    img = Image.new("RGB", (128 * SCALE, 64 * SCALE), BG)
    dr = ImageDraw.Draw(img)
    for y, row in enumerate(rows[:64]):
        for x, c in enumerate(row[:128]):
            if c == "1":
                dr.rectangle([x * SCALE, y * SCALE, x * SCALE + SCALE - 2, y * SCALE + SCALE - 2], fill=PIX)
    return img


def sheet(names, out, cols=2):
    frames = [load(os.path.join(OUT, n + ".txt")) for n in names]
    pad, lab = 6, 12
    w, h = frames[0].size
    rows = (len(frames) + cols - 1) // cols
    sh = Image.new("RGB", (cols * (w + pad) + pad, rows * (h + pad + lab) + pad), (28, 30, 36))
    d = ImageDraw.Draw(sh)
    for i, (n, fr) in enumerate(zip(names, frames)):
        x = pad + (i % cols) * (w + pad)
        y = pad + (i // cols) * (h + pad + lab)
        d.text((x, y), n, fill=(160, 170, 185))
        sh.paste(fr, (x, y + lab))
    sh.save(os.path.join(OUT, out))
    print("sheet", out, len(names))


def main():
    run_docker()
    names = sorted(os.path.splitext(os.path.basename(p))[0] for p in glob.glob(os.path.join(OUT, "*.txt")))
    groups = {
        "sheet_boot.png": [n for n in names if n[:2] in ("01", "02")],
        "sheet_home.png": [n for n in names if n[:2] in ("03", "04", "05", "06")],
        "sheet_lists.png": [n for n in names if n[:2] in ("07", "08", "09", "10")],
        "sheet_sys.png": [n for n in names if n[:2] in ("11", "12", "13", "14", "15", "19", "20", "21", "22", "23")],
        "sheet_pages.png": [n for n in names if n[:2] in ("16", "17", "18")],
    }
    for out, ns in groups.items():
        if ns:
            sheet(ns, out)


if __name__ == "__main__":
    main()
