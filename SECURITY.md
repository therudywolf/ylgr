# Security / Безопасность

**[English](#english) | [Русский](#русский)**

<a name="english"></a>
## English

Report security issues privately, not in a public issue: a GitHub security advisory for this repository, or e-mail itsrudywolf@gmail.com, or Telegram t.me/rudy_wolf. Say what and where (firmware, version, file) and how to reproduce. Do not attach flash dumps, `prefs` files, keys, passwords or personal data.

Only the latest release and the latest commit on `main` get fixes.

### Scope

- the pager and hub firmware changes in `patches/` and `overlays/`
- the build and flash scripts in `scripts/` and the CI workflows

Not covered: bugs in MeshCore or MeshCoreTel-firmware code that Ylgr did not change (report them upstream), the MeshCore phone app, the MQTT broker, your Wi-Fi network.

### What the firmware exposes

- **Hub web panel**: HTTPS with a self-signed certificate generated at the first build; its private key is compiled into the image, so hub images are never published and you should not share yours. The admin password, Wi-Fi and MQTT settings are upstream defaults until you change them on the device: change the admin password first.
- **Hub `/api/health`** (only with `WEB_PUBLIC_HEALTH=1`): plain HTTP on port 80 without a login, read-only: firmware version, counters, Wi-Fi state. No SSID, IP, settings or commands. Anyone in the same network can read it.
- **Hub remote CLI over LoRa**: accepted only from the admins in the hub's access list, as in upstream.
- **Pager**: BLE pairing with a PIN as in upstream MeshCore; the hub page only talks to the hub key prefix set at build time.

### Guarantees and what enforces them

| What | Enforced by |
|---|---|
| Flashing never erases keys and settings | `scripts/flash_safe.py` and `flash_repeater_safe.py` write only `0x10000`, refuse merged images and the other board's image, check the board's MAC |
| The hub's amplifier is not powered into an open antenna connector by the scripts | `flash_repeater_safe.py` leaves the hub in the ROM bootloader after writing unless you pass `--boot-with-antenna` |
| No secrets in the repository | `.gitignore` (dumps, `*.bin`, `backups/`, `*.local.json`, generated TLS key), `.gitleaks.toml` (default rules plus local paths and board MACs), a pre-commit hook, a CI job scanning the full history; GitHub secret scanning with push protection |
| Release images carry no build machine paths | CI builds them with `build.py pager --public` (`-ffile-prefix-map`) and checks the image before upload |

### Hardware safety

Never run a board with its radio on and no 868 MHz antenna: the reflected power destroys the amplifier (GC1109 on the V4.2, KCT8103L on the V4.3). The hub's opt-in radio profile drives the KCT8103L to about 28 dBm: check your local limits for 868 MHz.

<a name="русский"></a>
## Русский

О проблемах безопасности пишите лично, не в открытый issue: security advisory этого репозитория, почта itsrudywolf@gmail.com или Telegram t.me/rudy_wolf. Укажите что и где (прошивка, версия, файл) и как воспроизвести. Не прикладывайте дампы флеша, файлы `prefs`, ключи, пароли и личные данные.

Исправления выходят только для последнего выпуска и последнего коммита в `main`.

### Что покрыто

- изменения прошивок пейджера и хаба в `patches/` и `overlays/`
- скрипты сборки и прошивки в `scripts/` и задачи CI

Не покрыто: ошибки в коде MeshCore и MeshCoreTel-firmware, который Ylgr не менял (о них пишите в upstream), приложение MeshCore, MQTT-брокер, ваша сеть Wi-Fi.

### Что прошивка открывает наружу

- **Веб-панель хаба**: HTTPS с самоподписанным сертификатом, который создаётся при первой сборке; его закрытый ключ вшит в образ, поэтому образы хаба не публикуются, и свой никому не отдавайте. Пароль админа, Wi-Fi и MQTT — значения upstream, пока вы не смените их на устройстве: пароль админа смените первым делом.
- **`/api/health` хаба** (только с `WEB_PUBLIC_HEALTH=1`): обычный HTTP на порту 80 без логина, только чтение: версия, счётчики, состояние Wi-Fi. SSID, IP, настроек и команд нет. Прочитать может любой в той же сети.
- **LoRa-пульт хаба**: команды принимаются только от админов из списка доступа хаба, как в upstream.
- **Пейджер**: сопряжение BLE по PIN, как в upstream MeshCore; страница хаба говорит только с хабом, префикс ключа которого задан при сборке.

### Гарантии и чем они обеспечены

| Что | Чем обеспечено |
|---|---|
| Прошивка не стирает ключи и настройки | `scripts/flash_safe.py` и `flash_repeater_safe.py` пишут только `0x10000`, отказываются от склеенных образов и образа другой платы, сверяют MAC платы |
| Скрипты не включают усилитель хаба на пустой разъём | `flash_repeater_safe.py` после записи оставляет хаб в загрузчике ROM, если не передан `--boot-with-antenna` |
| Секретов в репозитории нет | `.gitignore` (дампы, `*.bin`, `backups/`, `*.local.json`, сгенерированный ключ TLS), `.gitleaks.toml` (стандартные правила плюс локальные пути и MAC плат), хук pre-commit, задача CI по всей истории; сканирование секретов GitHub с защитой при push |
| В образах выпусков нет путей машины сборки | CI собирает их командой `build.py pager --public` (`-ffile-prefix-map`) и проверяет образ перед выкладкой |

### Безопасность железа

Не включайте плату с работающим радио без антенны 868 МГц: отражённая мощность убивает усилитель (GC1109 у V4.2, KCT8103L у V4.3). Разовый радиопрофиль хаба разгоняет KCT8103L примерно до 28 дБм: проверьте, что разрешено на 868 МГц там, где вы живёте.
