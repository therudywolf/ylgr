# Ylgr

[English](README.md) · **Русский**

[Пейджер v9.0.2](https://github.com/therudywolf/ylgr/releases/tag/pager-v9.0.2) · [Репитер v7.3.8 · прошивка](https://github.com/therudywolf/ylgr/releases/tag/hub-v7.3.8)

[![License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/license-PolyForm%20Noncommercial%201.0.0-orange)](LICENSE)
[![verify](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml/badge.svg)](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml)
[![release](https://img.shields.io/github/v/release/therudywolf/ylgr)](https://github.com/therudywolf/ylgr/releases)

Прошивки [MeshCore](https://github.com/meshcore-dev/MeshCore) для двух плат Heltec V4. На пейджере v9.0.2 с Heltec V4.2 доступны режимы ЭКО, НОРМАЛ и ТУРБО. В [выпуске v9.0.1](https://github.com/therudywolf/ylgr/releases/tag/pager-v9.0.1) исправлен автосон BLE. В паре с репитером v7.3.5 и новее пейджер отличает запоздалый ответ LOGIN от ответа на текущий запрос. Репитер v7.3.8 [защищает данные SPIFFS](docs/HUB-STORAGE.md#восстановление-на-heltec-v43) без автоформатирования. Каждая плата создаёт собственный ключ и сертификат HTTPS. Перед входом в панель пройдите [первую настройку по USB](docs/HUB-SETUP.md#первый-запуск). Обе роли поддерживают [профиль MOW](docs/MESHCORETEL.md), который настраивается отдельно на каждом устройстве.

*Ylgr* по-древнескандинавски «волчица». Раньше проект назывался MeshWolf.

[Макет пейджера](tools/pager_demo/README.md) · [Проверка пары](tools/release_check/README.md) · [Стенд репитера](tools/repeater_bench/README.md)

```mermaid
flowchart TB
    Up["upstream<br/>MeshCore, MeshCoreTel-firmware"] --> Patch["patches/ + overlays/"]
    Patch -->|"build.py, flash_safe.py"| Pager["Пейджер<br/>Heltec V4.2 OLED"]
    Patch -->|"build.py, flash_repeater_safe.py"| Hub["Репитер-хаб<br/>Heltec V4.3 без экрана"]
    Phone["Телефон<br/>приложение MeshCore"] <-->|BLE| Pager
    Pager <-->|"LoRa 868.731 МГц<br/>BW 62.5, SF7, CR7"| Net(("сеть MOW"))
    Net <-->|LoRa| Hub
    Hub -.->|"алерты админу по LoRa"| Pager
    Hub -->|"Wi-Fi 2.4 ГГц"| Web["веб-панель"]
    Hub -->|"Wi-Fi 2.4 ГГц"| MQTT["MQTT-брокер"]
```

## Что умеет

Пейджер, Heltec V4.2 с OLED, основа MeshCore v1.18.0:

- OLED 128×64 с кириллицей, три сценария и семь вкладок. Пульт доступен через «Сервис», диагностика через «Меню».
- До 32 личных сообщений и упоминаний во флеше, до 64 сообщений всех каналов в общей истории в RAM, 15 быстрых ответов.
- Light Sleep ESP32-S3 на батарее между пакетами, пробуждение по LoRa-пакету (DIO1) и по кнопке
- батарея: кривая LiPo, измеренный расход на странице «СИС», определение зарядки без данных по USB, выключение по низкой медиане напряжения
- SOS-сеанс: сообщение в канал и ЛС до 3 избранных с подтверждением доставки (ACK), до 3 попыток
- Закрепление репитера из контактов прямо на пейджере. Для ответа на пробу нужен доступ как минимум уровня гостя. Пульт проверяет роль администратора.
- диагностика сбросов (`/wolf_rst.bin`, `/wolf_boot.txt`), сторож экрана с восстановлением шины I2C, меньше записей в SPIFFS
- 7 исправлений, перенесённых из MeshCore 1.19.0

Хаб, Heltec V4.3 без экрана (усилитель KCT8103L), основа [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware) v1.2.0 (коммит `9aec474`: выпуск и ещё два коммита upstream после него, среди них поддержка CAD):

- Профили Wi-Fi с ожиданием DHCP. Отказ брокера MQTT не должен отключать локальную веб-панель. Восстановление на плате ещё предстоит проверить.
- радиоисправления из MeshCore v1.18.0 (LBT по детектору преамбулы, случайная задержка пересылки Direct ACK) и 3 исправления из 1.19.0
- Auto-LNA: обходит приёмный усилитель KCT8103L, если шум держится выше -82 дБм 4 минуты, и включает его обратно через 5 минут
- 20-минутный сторож приёма перезапускает радио без перезагрузки; сторож задач и защита по куче
- короткие шифрованные алерты админам по LoRa: перезагрузка с причиной, нет Wi-Fi 30 минут, обход LNA
- по флагам сборки: страница `/api/health` только для чтения ([docs/HUB-HEALTH.md](docs/HUB-HEALTH.md)) и разовый радиопрофиль

Каждая доработка с именами файлов: [docs/REFERENCE.md](docs/REFERENCE.md).

## Железо

| | Пейджер | Хаб |
|---|---|---|
| Плата | Heltec WiFi LoRa 32 V4.2 с OLED, усилитель GC1109 | Heltec WiFi LoRa 32 V4.3 без экрана, усилитель KCT8103L (~28 дБм) |
| Env PlatformIO | `heltec_v4_companion_radio_ble` | `heltec_v4_repeater_mqtt` |
| С кем говорит | приложение MeshCore на телефоне по BLE | роутер Wi-Fi, MQTT-брокер, браузер |

Образы не взаимозаменяемы: скрипты прошивки проверяют маркер внутри образа и не зальют прошивку другой платы.

Не включайте плату с работающим радио без антенны 868 МГц: отражённая мощность убивает усилитель. `flash_repeater_safe.py` после записи оставляет хаб в загрузчике ROM, радио не стартует; антенну накрутите до сброса платы.

## Профиль сети

[MeshCoreTel MOW](docs/MESHCORETEL.md) использует 868.731 МГц, BW 62.5 кГц, SF7, CR 4/7 и хеш 2 байта. На чистых устройствах начальные параметры другие. Для репитера отдельно проверьте радио, режим хеша и регион наблюдателя.

## Быстрый старт

Нужны Python 3.10+ и git, а также [PlatformIO](https://platformio.org/), [esptool](https://github.com/espressif/esptool) и pyserial: `python -m pip install platformio esptool pyserial` (esptool под GPL-2.0-or-later, в репо его нет).

```powershell
python scripts/sources.py restore           # клоны MeshCore и MeshCoreTel-firmware, накат patches/, сверка деревьев
python scripts/build.py pager               # или repeater
```

Сборка использует изолированный каталог `~/.platformio-ylgr` и не пишет в плату. Перед установкой сверьте роль, аппаратный идентификатор платы, контрольную сумму образа и активный слот. Рабочее радио включайте только с установленной антенной 868 МГц.

Для пейджера предназначен `scripts/flash_safe.py`, для хаба - `scripts/flash_repeater_safe.py`. Выберите только свой скрипт. **Флаг `--backup` сохраняет NVS и SPIFFS, затем сразу записывает приложение в `0x10000`.** Сохраните прежнее приложение отдельно. Не стирайте флеш и не применяйте объединённые образы. [Инструкция по обновлению](docs/REFERENCE.md).

Файл `ylgr.local.json` с настройками плат остаётся локальным. Префикс ключа репитера для пейджера необязателен. Выбрать узел можно в «Сервис → Выбор репитера». Флаг WEB_PUBLIC_HEALTH=1 включает локальный HTTP-опрос при работающей веб-панели.

В [выпусках](https://github.com/therudywolf/ylgr/releases) есть отдельные образы для двух плат и суммы SHA-256. Для публичной сборки репитера выполните `python scripts/build.py repeater --public` в чистой копии исходников. На чистой плате нет общего пароля и параметров Wi-Fi, брокеры MQTT отключены.

## Чего здесь нет

- клонов upstream `MeshCore/` и `MeshCoreTel-firmware/`: `sources.py restore` поднимает их из `patches/`
- дампов флеша (`boot_nvs_ota.bin`, `spiffs*.bin`, `backups/`): в них ключи узла, контакты, настройки Wi-Fi и MQTT
- резервных копий плат, личных сборок и ключей прежних версий веб-панели
- `ylgr.local.json` с вашим префиксом ключа и MAC
- паролей Wi-Fi и MQTT, PIN BLE, паролей админа: они задаются на устройстве, а не при сборке

## Раскладка

```text
patches/pager/, patches/repeater/   серии из 7 и 6 патчей, базы и деревья в sources.json
overlays/pager/, overlays/repeater/ изменённые файлы целиком, как после патча: читать и сравнивать
scripts/                            build.py, sources.py, flash_safe.py, flash_repeater_safe.py, check.py, генераторы шрифта и иконки
tools/ui_preview/                   экраны OLED на ПК из реального кода C++
tools/release_check/                совместимость пары, виртуальный сон и питание
tools/repeater_bench/               цифровой стенд без платы и сети
docs/                               REFERENCE.md, MESHCORETEL.md, REPEATER-AUDIT.md, HUB-HEALTH.md, ROADMAP.md
```

После коммита в клоне выполните `python scripts/sources.py save pager` или `python scripts/sources.py save repeater` для изменённой роли. Команда обновит серию, копии изменённых файлов и контрольное дерево.

## Проверки

Из распакованного архива исходников или Git-клона запустите в Linux или Ubuntu WSL с Python 3 и g++ следующие команды.

```sh
python3 -IB tools/release_check/verify_pair.py
python3 -IB tools/release_check/pager_power.py
python3 -IB tools/release_check/pair_flow.py
```

После восстановления клонов в корень проекта можно запустить [стенд репитера](tools/repeater_bench/README.md) и нативные тесты пейджера. В профиле `native` версии v9.0.2 активны 112 тестов.

```sh
python3 -IB tools/repeater_bench/run.py --sanitize --with-rf-kill
PLATFORMIO_CORE_DIR=~/.platformio-ylgr pio test -d MeshCore -e native
```

В Git-клоне запустите также `python scripts/check.py` для проверки файлов, ссылок, шрифта и версий.

Проверки CI включают `check.py` и gitleaks. Для изменений кода в основной ветке и pull request предусмотрены восстановление исходников, автономные сценарии, нативные тесты и обе сборки.

## Отказ от ответственности

Всё на ваш страх и риск. Прошивка хаба управляет усилителем ~28 дБм, а разовый радиопрофиль поднимает мощность передачи выше значения upstream по умолчанию: проверьте, что разрешено на 868 МГц там, где вы живёте. Ylgr — независимый проект, не связанный с MeshCore, Ripple Radios, MeshCoreTel и Heltec и не одобренный ими.

## Благодарности

[MeshCore](https://github.com/meshcore-dev/MeshCore): Scott Powell / rippleradios.com и участники. [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware): Valentin V. Bartenev, форк MeshCore-EastMesh Jared Dohrman. Сторонние библиотеки: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Изменения

[CHANGELOG.md](CHANGELOG.md).

## Лицензия

Наши изменения — под [PolyForm Noncommercial 1.0.0](LICENSE): исходный код доступен (source-available), но это не open source: лицензия не одобрена OSI и не разрешает коммерческое использование. Их можно использовать, менять и распространять для любых некоммерческих целей, форки тоже, если каждый, кто получает от вас копию, получает и условия лицензии (текст или ссылку на него), и строку `Required Notice` из [NOTICE](NOTICE). Код upstream внутри патчей остаётся под своими лицензиями MIT ([MeshCore](LICENSES/MIT-MeshCore.txt), [MeshCoreTel-firmware](LICENSES/MIT-MeshCoreTel-firmware.txt)), а сторонние библиотеки в образе выпуска — под своими ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), [LICENSES/](LICENSES/)). Как прислать правку: [CONTRIBUTING.md](CONTRIBUTING.md).

## Безопасность

См. [SECURITY.md](SECURITY.md).
