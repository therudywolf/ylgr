#!/usr/bin/env python3
"""
Исходники прошивок Ylgr <-> серии патчей в patches/<имя>/ и копии изменённых файлов в overlays/<имя>/.

Клоны MeshCore/ и MeshCoreTel-firmware/ в git-репо ylgr не лежат (это чужие upstream-репо, в .gitignore).
Наши коммиты поверх upstream хранятся сериями `git format-patch` в patches/pager/ и patches/repeater/,
точка отсчёта (upstream, base-коммит, ветка) и контрольное дерево — в patches/sources.json.
overlays/<имя>/ — те же изменённые и добавленные файлы целиком, как они лежат в HEAD клона: их удобно читать
на GitHub и переносить руками. Восстанавливается проект из серии, overlays — только для чтения.

  python scripts/sources.py status            # что в клонах не закоммичено / не выгружено в patches/
  python scripts/sources.py save              # export + overlays (после git commit в клоне)
  python scripts/sources.py export            # только серия коммитов base..HEAD -> patches/<имя>/
  python scripts/sources.py restore           # восстановить отсутствующие клоны: clone upstream -> base -> git am
  python scripts/sources.py restore --dest D  # восстановить в другую папку (проверка, что бэкап живой)

После перехода на новый upstream-релиз (scripts/upgrade_upstream.py) поправь base и branch в patches/sources.json.
"""

import argparse
import glob
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PATCHES = os.path.join(ROOT, "patches")
OVERLAYS = os.path.join(ROOT, "overlays")
MANIFEST = os.path.join(PATCHES, "sources.json")


def git(repo, *args, check=True):
    res = subprocess.run(
        ["git", "-C", repo, *args], capture_output=True, text=True, encoding="utf-8", errors="replace"
    )
    if check and res.returncode != 0:
        raise RuntimeError(f"git {' '.join(args)}: {res.stderr.strip()}")
    return res.stdout.strip()


def load():
    with open(MANIFEST, encoding="utf-8") as f:
        return json.load(f)


def save(manifest):
    with open(MANIFEST, "w", encoding="utf-8", newline="\n") as f:
        json.dump(manifest, f, ensure_ascii=False, indent=2)
        f.write("\n")


def _rmtree(path):
    """rmtree, который на Windows снимает read-only с файлов .git (иначе PermissionError)."""
    def onerror(func, p, _exc):
        os.chmod(p, stat.S_IWRITE)
        func(p)
    shutil.rmtree(path, onerror=onerror)


def series(name):
    return sorted(glob.glob(os.path.join(PATCHES, name, "*.patch")))


def check_clone(name, fw):
    """Возвращает (repo, текст проблемы или None)."""
    repo = os.path.join(ROOT, fw["dir"])
    if not os.path.isdir(os.path.join(repo, ".git")):
        return repo, f"нет клона {fw['dir']}/ (восстанови: python scripts/sources.py restore)"
    branch = git(repo, "rev-parse", "--abbrev-ref", "HEAD")
    if branch != fw["branch"]:
        return repo, (f"в {fw['dir']} активна ветка {branch}, а в patches/sources.json — {fw['branch']}. "
                      f"Сменил ветку (например, upgrade_upstream.py) — поправь branch и base в sources.json")
    if subprocess.run(["git", "-C", repo, "merge-base", "--is-ancestor", fw["base"], "HEAD"],
                      capture_output=True).returncode != 0:
        return repo, f"base {fw['base'][:9]} не предок HEAD в {fw['dir']} — поправь base в patches/sources.json"
    return repo, None


def export(names=None):
    """Выгружает коммиты base..HEAD каждой прошивки в patches/<имя>/. Возвращает True, если всё ок."""
    manifest = load()
    ok = True
    for name, fw in manifest.items():
        if names and name not in names:
            continue
        repo, problem = check_clone(name, fw)
        if problem:
            print(f"[SKIP] {name}: {problem}")
            ok = False
            continue
        dirty = git(repo, "status", "--porcelain", "--untracked-files=no")
        if dirty:
            print(f"[WARN] {name}: в {fw['dir']} есть незакоммиченные правки — в серию идут только коммиты:\n{dirty}")
        out = os.path.join(PATCHES, name)
        os.makedirs(out, exist_ok=True)
        # Сначала во временную папку внутри patches/: если format-patch упадёт, старая серия остаётся целой
        tmp = tempfile.mkdtemp(prefix=".export-", dir=PATCHES)
        try:
            # --zero-commit, --no-signature и --no-numbered (без [PATCH N/M] в теме): файлы старых коммитов
            # не меняются, пока не изменилось их содержимое, даже когда в серию добавился новый коммит
            files = git(repo, "format-patch", "--zero-commit", "--no-signature", "--no-numbered", "-o", tmp, f"{fw['base']}..HEAD").splitlines()
            for old in series(name):
                os.remove(old)
            for f in files:
                shutil.move(f, os.path.join(out, os.path.basename(f)))
        except Exception as e:
            print(f"[ERR] {name}: выгрузка не удалась ({e}); старая серия не тронута или неполная — проверь patches/{name}/")
            ok = False
            continue
        finally:
            _rmtree(tmp)
        fw["commits"] = len(files)
        fw["tree"] = git(repo, "rev-parse", "HEAD^{tree}")
        print(f"[OK] {name}: {len(files)} коммит(ов) {fw['dir']}@{fw['branch']} -> patches/{name}/")
    save(manifest)
    return ok


def overlays(names=None):
    """Пересобирает overlays/<имя>/ из HEAD клона: файлы, добавленные или изменённые в base..HEAD, байт в байт
    как в коммите (без незакоммиченных правок и без CRLF рабочей копии). Старая папка удаляется целиком, чтобы
    не оставались файлы, которые из правок уже ушли. Возвращает True, если всё ок."""
    manifest = load()
    ok = True
    for name, fw in manifest.items():
        if names and name not in names:
            continue
        repo, problem = check_clone(name, fw)
        if problem:
            print(f"[SKIP] {name}: {problem}")
            ok = False
            continue
        changed = git(repo, "diff", "--name-only", "--diff-filter=d", "-z", fw["base"], "HEAD").split("\0")
        changed = [c for c in changed if c]
        out = os.path.join(OVERLAYS, name)
        if os.path.isdir(out):
            _rmtree(out)
        for rel in changed:
            data = subprocess.run(["git", "-C", repo, "show", f"HEAD:{rel}"], capture_output=True, check=True).stdout
            dst = os.path.join(out, *rel.split("/"))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, "wb") as f:
                f.write(data)
        print(f"[OK] {name}: {len(changed)} файл(ов) из {fw['dir']}@HEAD -> overlays/{name}/")
    return ok


def restore(dest, names=None):
    """Клонирует upstream, встаёт на base и накатывает серию. Проверяет, что дерево совпало с sources.json."""
    manifest = load()
    ok = True
    for name, fw in manifest.items():
        if names and name not in names:
            continue
        repo = os.path.join(dest, fw["dir"])
        if os.path.exists(repo):
            # Готовую папку не трогаем, но и молча не пропускаем: сверяем дерево с эталоном
            try:
                tree = git(repo, "rev-parse", "HEAD^{tree}")
            except RuntimeError as e:
                print(f"[ERR] {name}: {repo} существует, но не git-клон ({e})")
                ok = False
                continue
            if tree == fw.get("tree"):
                print(f"[OK] {name}: {repo} уже есть, дерево совпало с эталоном ({tree[:12]})")
            else:
                print(f"[ERR] {name}: {repo} уже есть, но дерево {tree[:12]} != эталон {str(fw.get('tree'))[:12]} "
                      f"(выгрузи правки: python scripts/sources.py export, или удали папку и сделай restore)")
                ok = False
            continue
        patches = series(name)
        print(f"=== {name}: {fw['upstream']} @ {fw['base'][:9]} + {len(patches)} патч(ей) -> {repo}")
        try:
            subprocess.run(["git", "clone", "--quiet", "--no-checkout", fw["upstream"], repo], check=True)
            git(repo, "checkout", "--quiet", "-b", fw["branch"], fw["base"])
            if patches:
                # --keep-cr: если в исходник попадёт CRLF, без флага git am срежет \r и патч не ляжет.
                # Свой коммиттер: git am без user.name/user.email падает, а на чистой машине их может не быть
                # (дерево от этого не зависит, сверяется только оно)
                git(repo, "-c", "user.name=ylgr-restore", "-c", "user.email=ylgr-restore@localhost",
                    "am", "--quiet", "--keep-cr", "--committer-date-is-author-date", *patches)
            tree = git(repo, "rev-parse", "HEAD^{tree}")
        except (subprocess.CalledProcessError, RuntimeError, OSError) as e:
            print(f"[ERR] {name}: восстановление не удалось: {e}")
            if os.path.isdir(repo):
                subprocess.run(["git", "-C", repo, "am", "--abort"], capture_output=True)
                try:
                    _rmtree(repo)
                    print(f"[ERR] {name}: недособранная папка {repo} удалена")
                except OSError as e2:
                    print(f"[ERR] {name}: не удалось удалить {repo}: {e2}")
            ok = False
            continue
        if tree == fw.get("tree"):
            print(f"[OK] {name}: дерево совпало с эталоном ({tree[:12]})")
        else:
            print(f"[ERR] {name}: дерево {tree[:12]} != эталон {str(fw.get('tree'))[:12]}")
            ok = False
    return ok


def status():
    manifest = load()
    ok = True
    for name, fw in manifest.items():
        repo, problem = check_clone(name, fw)
        if problem:
            print(f"[!!] {name}: {problem}")
            ok = False
            continue
        dirty = git(repo, "status", "--porcelain", "--untracked-files=no")
        tree = git(repo, "rev-parse", "HEAD^{tree}")
        commits = int(git(repo, "rev-list", "--count", f"{fw['base']}..HEAD"))
        saved = tree == fw.get("tree") and commits == fw.get("commits")
        state = "выгружено" if saved else "НЕ выгружено (python scripts/sources.py export)"
        print(f"[{'OK' if saved and not dirty else '!!'}] {name}: {fw['dir']}@{fw['branch']}, "
              f"{commits} коммит(ов) поверх {fw['base'][:9]}, {state}")
        if dirty:
            print(f"     незакоммиченные правки в {fw['dir']}:\n{dirty}")
        ok = ok and saved and not dirty
    return ok


def main():
    ap = argparse.ArgumentParser(description="Серии патчей ylgr: выгрузка, восстановление клонов, статус")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("status")
    p_save = sub.add_parser("save")
    p_save.add_argument("names", nargs="*", help="pager / repeater (по умолчанию все)")
    p_exp = sub.add_parser("export")
    p_exp.add_argument("names", nargs="*", help="pager / repeater (по умолчанию все)")
    p_res = sub.add_parser("restore")
    p_res.add_argument("names", nargs="*", help="pager / repeater (по умолчанию все)")
    p_res.add_argument("--dest", default=ROOT, help="куда восстанавливать (по умолчанию корень репо)")
    args = ap.parse_args()

    if args.cmd == "status":
        ok = status()
    elif args.cmd == "save":
        ok = export(args.names)
        ok = overlays(args.names) and ok
    elif args.cmd == "export":
        ok = export(args.names)
    else:
        ok = restore(os.path.abspath(args.dest), args.names)
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
