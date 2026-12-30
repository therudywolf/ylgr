#!/usr/bin/env python3
"""Превью пейджера из CyberUI.h и макета SSD1306. Нужен Pillow.

  python tools/ui_preview/render.py                    # Docker (UI_PREVIEW_IMAGE, по умолчанию gcc:13)
  python tools/ui_preview/render.py --wsl              # Ubuntu с g++ в WSL
  python tools/ui_preview/render.py --from-frames [DIR] # сохранённые кадры или каталог с .txt

Галерея, GIF и листы экранов находятся в tools/ui_preview/out/eclipse/.
"""
import argparse
from base64 import b64encode
from io import BytesIO
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = HERE / "out" / "eclipse"
IMAGE = os.environ.get("UI_PREVIEW_IMAGE", "gcc:13")
BUILD = ["g++", "-std=c++17", "-O0", "-Wall", "-Wno-unused-function",
         "-I", "tools/ui_preview/stubs", "-I", "MeshCore/src",
         "-I", "MeshCore/examples/companion_radio/ui-new", "-I", "tools/ui_preview",
         "tools/ui_preview/preview.cpp", "-o"]
GROUPS = dict(enumerate(("Загрузка", "Дом", "Сообщения", "Контакты", "Эфир", "Хаб",
                         "Система", "Меню и режимы", "Подтверждения", "SOS", "Уведомления",
                         "Каналы", "Сервис и MOW"), 1))
LABELS = {
    1: ("Питание", "Появление волка", "Запуск радио", "Диагностика", "Готов к работе", "Профиль не совпадает",
        "Ошибка SPIFFS", "Ошибка ключа", "Резервная копия", "Неполный резерв", "Первый запуск"),
    2: ("Обзор эфира", "Время неизвестно", "Поиск телефона", "BLE выключен", "Сон BLE", "Окно подключения",
        "Питание от USB", "Зарядка", "Низкий заряд", "Личное сообщение", "Упоминание", "Несколько событий",
        "Ожидание ACK", "Повторная отправка", "ACK узла", "Нет подтверждения", "Новое сообщение",
        "Оповещение", "Волк моргает", "Возврат к обзору", "Длинное имя при получении", "Без закрепа",
        "Автономно", "Автономно · нет узлов", "Покрытие", "Покрытие · нет пакетов", "PA · НОРМАЛ", "PA · ТУРБО"),
    3: ("Нет сообщений", "Последнее сообщение", "Упоминание", "Архив", "Следующая страница",
        "Длинное имя", "Шаблоны · 1", "Шаблоны · 2", "Шаблоны · 3", "Шаблоны · 4", "Шаблоны · 5",
        "SOS только текстом", "Архив только в памяти", "Ответ недоступен"),
    4: ("Нет контактов", "Обзор", "Список", "Действия", "Назад", "Ожидание ответа", "Напрямую",
        "Через ретранслятор", "Маршрут найден", "Прямая связь", "Время вышло", "Ожидание ACK", "Пустой список"),
    5: ("Спектр", "Тишина", "Сканирование", "Ничего не найдено", "Результаты",
        "Нет пакетов", "Недавние пакеты", "Детали FLOOD", "Последняя страница", "Детали DIRECT"),
    6: ("Хаб не задан", "Готов", "Ожидание ответа", "Время вышло", "Статистика", "В движении",
        "Проверка покрытия", "Пульт · 1", "Пульт · 2", "Пульт · 3", "Команда отправлена",
        "Команда без ответа", "Ответ хаба", "Продолжение ответа", "Запрошен перезапуск",
        "Остановить тест", "Ожидание во время теста", "Итог теста", "Тест прерван", "Узел пропал",
        "Гостевой доступ", "Сводка для гостя", "Без пульта", "Ответ на пробу", "Меню проб", "Трасса гостя",
        "Закреплённый репитер", "Возврат к исходному", "Нет репитеров"),
    7: ("Диагностика", "Причина сброса", "Профиль МСК", "Профиль не совпадает", "Сон", "Прерывания",
        "О прошивке", "Батарея", "Замер расхода", "Малый расход", "Питание от USB", "Зарядка"),
    8: ("Обзор", "Маяк в сеть", "LED для ЛС", "Экран", "Выключить (сон)", "ТУРБО", "BLE выключен",
        "Окно BLE выключено", "Система", "Сценарий", "С телефоном", "Автономно", "Покрытие", "ЭКО", "НОРМАЛ"),
    9: ("Профиль МСК", "Перезапуск", "Сигнал SOS", "Выключение", "Отпусти кнопку", "Низкий заряд", "Экран погас"),
    10: ("В очереди", "Повторная попытка", "Канал", "Часть ответов", "Все подтвердили", "Нет подтверждения",
         "Ошибка отправки", "Занято", "Только личные", "Канал и повтор ЛС", "Не ушли ЛС", "Завершение", "Частичный итог"),
    11: ("Сообщение", "Упоминание", "Длинное имя", "Успех", "Ошибка", "Занято", "Изменение канала", "ACK узла",
         "Проверка адресата", "Вытеснение записи", "Сброс маршрута", "Ошибка трассы", "Без ACK",
         "Запрос недоступен", "Автостоп", "Профиль применён", "Гашение экрана", "Ночной режим", "Окно BLE", "ТУРБО",
         "ЭКО", "НОРМАЛ", "Ошибка режима PA"),
    12: ("Нет каналов", "Обзор каналов", "Выбор канала", "Пустой канал", "Сообщение", "Продолжение",
         "Свой ответ", "Канал изменён"),
    13: ("Обзор сервиса", "Профиль не совпадает", "Выбор репитера", "Остановка теста", "Недавние пакеты",
         "MeshCoreTel / MOW", "Параметры MOW", "Проверка профиля", "Маршруты и карта"),
}
STILL = re.compile(r"([0-9]{2})_([0-9]{2})_([a-z0-9_]+)\.txt")
ANIM = re.compile(r"anim_(home|boot)_([0-9]{5,})\.txt")


def capture(tmp, wsl):
    """Каждый запуск получает чистую папку. В Docker исходники только для чтения."""
    if not wsl:
        frames = tmp / "docker"
        frames.mkdir()
        cmd = ["docker", "run", "--rm", "-v", f"{ROOT}:/w:ro", "-v", f"{frames}:/out",
               "-w", "/w", "--entrypoint", "sh", IMAGE, "-c",
               " ".join(BUILD) + " /tmp/preview && /tmp/preview /out"]
        try:
            subprocess.run(cmd, check=True, env=dict(os.environ, MSYS_NO_PATHCONV="1"))
            return frames
        except (FileNotFoundError, subprocess.CalledProcessError):
            if sys.platform != "win32":
                raise
            print("Docker failed, trying WSL Ubuntu", file=sys.stderr)
    frames = tmp / "wsl"
    frames.mkdir()
    prefix = ["wsl", "-d", "Ubuntu", "--cd", str(ROOT), "--exec"]
    binary = (tmp / "preview").relative_to(ROOT).as_posix()
    subprocess.run([*prefix, *BUILD, binary], check=True)
    subprocess.run([*prefix, binary, frames.relative_to(ROOT).as_posix()], check=True)
    return frames


def load(path):
    rows = path.read_bytes().replace(b"\r\n", b"\n").removesuffix(b"\n").split(b"\n")
    if len(rows) != 64 or any(len(row) != 128 or row.strip(b"01") for row in rows):
        raise ValueError(f"{path}: expected 64 rows of 128 binary pixels")
    bits = b"".join(rows).translate(bytes.maketrans(b"01", b"\x00\x01"))
    frame = Image.frombytes("P", (128, 64), bits)
    frame.putpalette([2, 5, 9, 190, 235, 255])
    return frame.convert("RGB").resize((512, 256), Image.Resampling.NEAREST)


def animation(samples):
    # GIF хранит сотые доли секунды. Округление абсолютных отметок не накапливает ошибку.
    samples.sort()
    times = [(ms + 5) // 10 for ms, path in samples]
    delays = [(b - a) * 10 for a, b in zip(times, times[1:])] + [1400]
    if len(samples) < 2 or not all(0 < delay <= 655350 for delay in delays):
        raise ValueError("expected multiple frames with distinct GIF timestamps")
    frames = [load(path) for ms, path in samples]
    buf = BytesIO()
    frames[0].save(buf, "GIF", append_images=frames[1:], save_all=True, duration=delays, loop=0)
    return buf.getvalue()


def sheet(number, cards):
    pad, w, h = 24, 512, 256
    result = Image.new("RGB", (pad + 3 * (w + pad), 80 + (h + 68) * ((len(cards) + 2) // 3)), "#0d1521")
    draw = ImageDraw.Draw(result)
    for name in ("segoeui.ttf", "DejaVuSans.ttf", "Arial.ttf"):
        try:
            font = ImageFont.truetype(name, 22)
            break
        except OSError:
            pass
    else:
        font = None
    draw.text((pad, 18), f"YLGR   /   {number:02}   {GROUPS[number] if font else ''}", "#91e7e4", font)
    for i, (code, slug, label, image) in enumerate(cards):
        x = pad + i % 3 * (w + pad)
        y = 80 + i // 3 * (h + 68)
        result.paste(image, (x, y))
        draw.text((x, y + h + 8), f"{code}   {label if font else slug}", "#d7e5f7", font)
    return result


def data_url(fmt, data):
    return f"data:image/{fmt};base64," + b64encode(data).decode("ascii")


def gallery(groups, gifs):
    parts = [HEADER]
    for key, title in (("home", "Личное сообщение · C3 → C4 → C3"), ("boot", "Включение пейджера")):
        parts.append(f'<figure><img alt="{title}" src="{data_url("gif", gifs[key])}">'
                     f'<figcaption>{title}</figcaption></figure>')
    parts.append('</div><nav aria-label="Разделы">')
    for num, title in GROUPS.items():
        parts.append(f'<a href="#g{num}">{title}</a>')
    parts.append('</nav><main>')
    for num, title in GROUPS.items():
        parts.append(f'<section id="g{num}"><h2><i>{num:02}</i>{title}<a href="#top">Наверх ↑</a></h2><div>')
        for code, slug, label, image in groups[num]:
            buf = BytesIO()
            image.save(buf, "PNG")
            parts.append(f'<figure><img alt="{label}" src="{data_url("png", buf.getvalue())}">'
                         f'<figcaption><i>{code}</i>{label}</figcaption></figure>')
        parts.append('</div></section>')
    parts.append('</main></body></html>')
    return "\n".join(parts)


HEADER = """<!doctype html>
<html lang="ru"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'unsafe-inline'; img-src data:">
<title>YLGR · Затмение · Экраны пейджера</title>
<style>
*{box-sizing:border-box}
:root{color-scheme:dark;--ice:#91e7e4;--dim:#a3b2c7;--line:1px solid #ffffff24}
body{margin:auto;padding:0 clamp(16px,4vw,60px) 60px;max-width:1450px;color:#eff5ff;
font:16px/1.45 'Segoe UI',system-ui,sans-serif;background:radial-gradient(ellipse at 68% 0,#173648,transparent 640px) #080e17}
header,h2{display:flex;align-items:center;gap:16px}
header{margin:28px 0;border-bottom:var(--line);padding-bottom:22px;justify-content:space-between}
strong,i,small{font:14px Consolas,monospace;color:var(--ice)}
strong{font-size:23px;letter-spacing:.18em;font-weight:bold}
h1,h2{font-weight:600;line-height:1.15}
h1{font-size:clamp(28px,4vw,50px);margin:0;letter-spacing:-.03em}
p{margin:12px 0 32px;color:var(--dim)}
div{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:22px}
.hero{grid-template-columns:repeat(2,minmax(0,1fr));max-width:1140px;margin:auto}
figure{margin:0;border:var(--line);border-radius:16px;padding:4%;background:linear-gradient(145deg,#172535,#0c131e)}
.hero figure{border-color:#91e7e447;background:linear-gradient(140deg,#2c3949,#111821 70%)}
img{display:block;width:100%;aspect-ratio:2;image-rendering:pixelated;box-shadow:0 0 0 5px #03070b,0 1px 0 6px #ffffff18}
figcaption{margin-top:18px;color:#d9e3f0}
figcaption i{margin-right:12px}
nav{display:flex;gap:4px 20px;flex-wrap:wrap;margin:30px 0}
a{color:var(--ice);text-decoration:none;padding:6px 0}
a:hover,a:focus-visible{text-decoration:underline}
section{padding-top:18px;margin-bottom:32px}
h2{border-top:var(--line);font-size:24px;padding-top:24px;margin:0 0 22px}
h2 a{margin-left:auto;color:var(--dim);font:14px 'Segoe UI',sans-serif;white-space:nowrap}
@media(max-width:1020px){div{grid-template-columns:repeat(2,minmax(0,1fr))}}
@media(max-width:680px){div,.hero{grid-template-columns:1fr}h2{gap:9px;font-size:19px}small{font-size:12px}}
</style></head>
<body id="top">
<header><strong>YLGR</strong><small>ПЕЙДЖЕР &nbsp; / &nbsp; 128 × 64</small></header>
<h1>Затмение</h1>
<p>Экраны пейджера из CyberUI.h и AirView.h · Тестовые данные</p>
<div class="hero">"""


def render(paths, dest):
    groups = {num: [] for num in GROUPS}
    animations = {"home": [], "boot": []}
    used = []
    seen = set()
    for path in sorted(paths):
        if match := STILL.fullmatch(path.name):
            num, idx, slug = match.groups()
            code = f"{num}.{idx}"
            if int(num) not in GROUPS or idx == "00" or code in seen:
                raise ValueError(f"{path}: invalid or duplicate screen ID")
            seen.add(code)
            labels = LABELS[int(num)]
            label = labels[int(idx) - 1] if int(idx) <= len(labels) else slug.replace("_", " ")
            groups[int(num)].append((code, slug, label, load(path)))
        elif match := ANIM.fullmatch(path.name):
            key, ms = match.groups()
            animations[key].append((int(ms), path))
        else:
            continue  # Старые имена для demo_sheet.py.
        used.append(path)
    expected = {f"{num:02}.{idx:02}" for num, labels in LABELS.items() for idx in range(1, len(labels) + 1)}
    if expected - seen:
        raise ValueError("missing screens: " + ", ".join(sorted(expected - seen)))
    for key, samples in animations.items():
        if len(samples) < 2:
            raise ValueError(f"missing animation frames: {key}")
    gifs = {name: animation(samples) for name, samples in animations.items()}
    for key, data in gifs.items():
        (dest / f"{key}.gif").write_bytes(data)
    for num, cards in groups.items():
        sheet(num, cards).save(dest / f"sheet_{num:02}.png")
    (dest / "gallery.html").write_text(gallery(groups, gifs), encoding="utf-8")
    return used


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--wsl", action="store_true", help="Ubuntu WSL + g++")
    source.add_argument("--from-frames", type=Path, nargs="?", const=OUT / "frames", metavar="DIR",
                        help="read saved .txt frames, no compilation")
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=OUT) as work:
        tmp = Path(work)
        frames = args.from_frames or capture(tmp, args.wsl)
        cache = OUT / "frames"
        cached = frames.resolve() == cache.resolve()
        if cached:
            # Учитываем только кадры последнего запуска, не удаляя посторонние файлы.
            names = (cache / "index.txt").read_text(encoding="utf-8").splitlines()
            paths = [cache / name for name in names if Path(name).name == name]
        else:
            paths = frames.glob("*.txt")
        dest = tmp / "result"
        dest.mkdir()
        used = render(paths, dest)
        if not cached:
            cache.mkdir(exist_ok=True)
            for path in used:
                shutil.copyfile(path, cache / path.name)
            (cache / "index.txt").write_text("".join(p.name + "\n" for p in used), encoding="utf-8")
        for path in dest.iterdir():
            path.replace(OUT / path.name)
        count = sum(bool(STILL.fullmatch(p.name)) for p in used)
        print(f"{count} screens + {len(used) - count} animation frames | {OUT / 'gallery.html'}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
