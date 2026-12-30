# Security / Безопасность

**[English](#english) | [Русский](#русский)**

<a name="english"></a>
## English

Use a [private GitHub security advisory](https://github.com/therudywolf/ylgr/security/advisories/new) to report a security issue. Include the affected firmware, version, file and steps to reproduce. Do not attach flash dumps, settings files, keys, passwords or personal data.

Only the latest release and the latest commit on `main` get fixes.

### Scope

- the pager and hub firmware changes in `patches/` and `overlays/`
- the build and flash scripts in `scripts/` and the CI workflows

Not covered: bugs in MeshCore or MeshCoreTel-firmware code that Ylgr did not change (report them upstream), the MeshCore phone app, the MQTT broker, your Wi-Fi network.

### What the firmware exposes

- **Hub web panel.** On Heltec V4.3 since v7.3.7, each new hub creates its HTTPS key and self-signed certificate on the device. Configure access over a trusted USB connection and [verify the certificate fingerprint](docs/HUB-SETUP.md) before signing in. Legacy builds can contain private keys. Keep those binaries and all device backups private.
- **Hub `/api/health`** (only with `WEB_PUBLIC_HEALTH=1`): plain HTTP on port 80 without a login, read-only: firmware version, counters, Wi-Fi state. No SSID, IP, settings or commands. Anyone in the same network can read it.
- **Hub remote CLI over LoRa**: accepted only from the admins in the hub's access list, as in upstream.
- **Pager.** Bluetooth pairing uses a PIN. Select a repeater from contacts on the device. The public image ships without a preset repeater. Access rights are enforced by the repeater.

### Safeguards and limits

Back up the active application, boot selection, NVS and SPIFFS before updating. See the [pager](docs/PAGER-STORAGE.md) and [hub](docs/HUB-STORAGE.md) recovery guides. Both current builds stop on a mount failure. A reserve on the same flash cannot recover a lost partition.

| What | Enforced by |
|---|---|
| Application-only USB update | Both USB scripts check the application marker and write to `0x10000`. Verify the board, MAC and active slot first. `--backup` saves data and continues with the write. |
| The hub's amplifier is not powered into an open antenna connector by the scripts | `flash_repeater_safe.py` leaves the hub in the ROM bootloader after writing unless you pass `--boot-with-antenna` |
| Checks before publication | `.gitignore` (dumps, `*.bin`, `backups/`, `*.local.json`, generated TLS key), `.gitleaks.toml` (default rules plus local paths and board MACs), a pre-commit hook, a CI job scanning the full history; GitHub secret scanning with push protection |
| Neutral builds | CI uses `--public` with each target, omits local board configuration and maps build paths. |

### Hardware safety

Never run a board with its radio on and no 868 MHz antenna: the reflected power destroys the amplifier (GC1109 on the V4.2, KCT8103L on the V4.3). The hub's opt-in radio profile drives the KCT8103L to about 28 dBm: check your local limits for 868 MHz.

<a name="русский"></a>
## Русский

Сообщайте о проблемах безопасности через [закрытое обращение на GitHub](https://github.com/therudywolf/ylgr/security/advisories/new). Укажите прошивку, версию, файл и шаги для воспроизведения. Не прикладывайте дампы, файлы настроек, ключи, пароли и личные данные.

Исправления выходят только для последнего выпуска и последнего коммита в `main`.

### Что покрыто

- изменения прошивок пейджера и хаба в `patches/` и `overlays/`
- скрипты сборки и прошивки в `scripts/` и задачи CI

Не покрыто: ошибки в коде MeshCore и MeshCoreTel-firmware, который Ylgr не менял (о них пишите в upstream), приложение MeshCore, MQTT-брокер, ваша сеть Wi-Fi.

### Что прошивка открывает наружу

- **Веб-панель хаба.** На Heltec V4.3 начиная с v7.3.7 каждый новый хаб создаёт ключ HTTPS и самоподписанный сертификат на устройстве. Настройте доступ по доверенному USB-соединению и [сверьте отпечаток сертификата](docs/HUB-SETUP.md#первый-запуск) до входа. Старые сборки могут содержать закрытый ключ. Храните их и резервные копии устройства в защищённом месте.
- **`/api/health` хаба** (только с `WEB_PUBLIC_HEALTH=1`): обычный HTTP на порту 80 без логина, только чтение: версия, счётчики, состояние Wi-Fi. SSID, IP, настроек и команд нет. Прочитать может любой в той же сети.
- **LoRa-пульт хаба**: команды принимаются только от админов из списка доступа хаба, как в upstream.
- **Пейджер.** Сопряжение BLE использует PIN. Репитер выбирают из контактов на устройстве. Публичный образ поставляется без закрепа. Права доступа проверяет репитер.

### Защита и ограничения

Перед обновлением сохраните работающее приложение, выбор загрузчика, NVS и SPIFFS. Сверьтесь с инструкциями для [пейджера](docs/PAGER-STORAGE.md) и [хаба](docs/HUB-STORAGE.md). Обе текущие версии останавливаются при отказе монтирования. Резерв на той же плате не спасает при потере раздела.

| Что | Чем обеспечено |
|---|---|
| Запись приложения по USB | Оба скрипта сверяют маркер образа и записывают приложение по адресу `0x10000`. Сначала сверьте плату, MAC и активный слот. `--backup` сохраняет данные и сразу продолжает запись. |
| Скрипты не включают усилитель хаба на пустой разъём | `flash_repeater_safe.py` после записи оставляет хаб в загрузчике ROM, если не передан `--boot-with-antenna` |
| Проверки перед публикацией | `.gitignore` (дампы, `*.bin`, `backups/`, `*.local.json`, сгенерированный ключ TLS), `.gitleaks.toml` (стандартные правила плюс локальные пути и MAC плат), хук pre-commit, задача CI по всей истории; сканирование секретов GitHub с защитой при push |
| Нейтральная сборка | CI применяет `--public` к обеим целям, исключает локальные параметры плат и заменяет пути сборки. |

### Безопасность железа

Не включайте плату с работающим радио без антенны 868 МГц: отражённая мощность убивает усилитель (GC1109 у V4.2, KCT8103L у V4.3). Разовый радиопрофиль хаба разгоняет KCT8103L примерно до 28 дБм: проверьте, что разрешено на 868 МГц там, где вы живёте.
