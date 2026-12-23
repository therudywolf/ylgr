# Ylgr

[English](README.md) · **Русский**

<p align="center">
  <img src="docs/readme/cover.ru.png" width="720" alt="Ylgr · пейджер и ретранслятор в сети MeshCore">
</p>

[![License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/license-PolyForm%20Noncommercial%201.0.0-orange)](LICENSE)
[![verify](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml/badge.svg)](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml)
[![release](https://img.shields.io/github/v/release/therudywolf/ylgr)](https://github.com/therudywolf/ylgr/releases)

Свои прошивки [MeshCore](https://github.com/meshcore-dev/MeshCore) для двух плат Heltec V4: карманный пейджер с OLED-экраном и русским интерфейсом и репитер-хаб без экрана, с Wi-Fi и MQTT. Обе настроены под московскую сеть MeshCore MOW ([meshcoretel.ru](https://meshcoretel.ru/)) и хранятся в репо патчами поверх upstream.

*Ylgr* по-древнескандинавски «волчица». Раньше проект назывался MeshWolf.

![Экраны пейджера, отрисованные на ПК настоящим кодом прошивки, имена выдуманные](docs/img/pager-screens.png)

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

- русский текст на экране 128x64: шрифт 5x7 генерирует `scripts/gen_cyrillic_font.py`; семь экранов: дом, личные, контакты, эфир, хаб, система, меню
- на экран и светодиод попадают только личные сообщения и `@упоминания` узла, болтовня каналов уходит в телефон по BLE; архив на 16 сообщений во флеше переживает перезагрузки
- Light Sleep ESP32-S3 на батарее между пакетами, пробуждение по LoRa-пакету (DIO1) и по кнопке
- батарея: кривая LiPo, измеренный расход на странице «СИС», определение зарядки без данных по USB, выключение по низкой медиане напряжения
- SOS-сеанс: сообщение в канал и ЛС до 3 избранных с подтверждением доставки (ACK), до 3 попыток
- страница и LoRa-пульт одного своего хаба: пинг, тест покрытия, трасса, статус Wi-Fi, LNA вкл/выкл, перезагрузка
- диагностика сбросов (`/wolf_rst.bin`, `/wolf_boot.txt`), сторож экрана с восстановлением шины I2C, меньше записей в SPIFFS
- 7 исправлений, перенесённых из MeshCore 1.19.0

Хаб, Heltec V4.3 без экрана (усилитель KCT8103L), основа [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware) v1.2.0 (коммит `9aec474`: выпуск и ещё два коммита upstream после него, среди них поддержка CAD):

- Wi-Fi 2.4 ГГц с четырьмя профилями мощности, минимум WPA2 с PMF, паузы между попытками переподключения и сторож «подключён, но мёртв»; веб-панель и MQTT от upstream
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

MOW: 868.731 МГц, полоса 62.5 кГц, SF7, CR 4/7, хеш пути 2 байта (`path.hash.mode 1`). Страница «СИС» пейджера сверяет эти значения и предлагает их применить.

## Быстрый старт

Нужны Python 3.10+ и git, а также [PlatformIO](https://platformio.org/), [esptool](https://github.com/espressif/esptool) и pyserial: `python -m pip install platformio esptool pyserial` (esptool под GPL-2.0-or-later, в репо его нет). Для сборки хаба нужен ещё `openssl`, им делается сертификат веб-панели; на Windows подойдёт тот, что идёт с Git.

```powershell
python scripts/sources.py restore           # клоны MeshCore и MeshCoreTel-firmware, накат patches/, сверка деревьев
python scripts/build.py pager               # или repeater
python scripts/flash_safe.py --port COM5 --backup             # пейджер; в Linux, например, --port /dev/ttyACM0
python scripts/flash_repeater_safe.py --port COM6 --backup    # хаб: остаётся в загрузчике ROM, радио выключено
```

`build.py` собирает в своей папке PlatformIO `~/.platformio-ylgr`, тулчейны других ваших проектов PlatformIO он не трогает. Скрипты прошивки пишут только приложение в `0x10000`: загрузчик, NVS (ключи узла) и SPIFFS (контакты, каналы, настройки) остаются как были, а `--backup` перед записью сохраняет NVS и SPIFFS. Никогда не запускайте `esptool erase_flash` и не пишите склеенный образ (`*_merged.bin`) с адреса `0x0`: это сотрёт ключи узла, контакты и настройки.

Свои платы и хаб описываются в `ylgr.local.json` (копия `ylgr.example.json`, в git не попадает): префикс публичного ключа хаба для страницы хаба в пейджере, MAC плат, чтобы скрипты нашли нужный порт и не тронули другие ESP32, и доп. флаги сборки, например `WEB_PUBLIC_HEALTH=1` для хаба.

Готовые образы пейджера лежат на [странице выпусков](https://github.com/therudywolf/ylgr/releases), их собирает CI командой `build.py pager --public`. Образов хаба нет: каждая сборка хаба вшивает закрытый ключ TLS-сертификата своей веб-панели.

## Чего здесь нет

- клонов upstream `MeshCore/` и `MeshCoreTel-firmware/`: `sources.py restore` поднимает их из `patches/`
- дампов флеша (`boot_nvs_ota.bin`, `spiffs*.bin`, `backups/`): в них ключи узла, контакты, настройки Wi-Fi и MQTT
- бинарников хаба и `src/helpers/mqtt/generated/WebPanelCert.h` (закрытый ключ TLS)
- `ylgr.local.json` с вашим префиксом ключа и MAC
- паролей Wi-Fi и MQTT, PIN BLE, паролей админа: они задаются на устройстве, а не при сборке

## Раскладка

```text
patches/pager/, patches/repeater/   по одному патчу поверх базы upstream; sources.json фиксирует базу, ветку и дерево
overlays/pager/, overlays/repeater/ изменённые файлы целиком, как после патча: читать и сравнивать
scripts/                            build.py, sources.py, flash_safe.py, flash_repeater_safe.py, check.py, генераторы шрифта и иконки
tools/ui_preview/                   экраны пейджера на ПК из настоящего CyberUI.h (Docker с g++, Pillow)
docs/                               REFERENCE.md, HUB-HEALTH.md, ROADMAP.md
```

После правки в клоне: коммит там же, затем `python scripts/sources.py save` выгружает патч и overlays и обновляет `sources.json`.

## Проверки

```sh
python scripts/check.py                               # ссылки, управляющие символы, шрифт, CHANGELOG, запретные файлы
python scripts/sources.py restore --dest ../ylgr-test # патчи ложатся на upstream и дают зафиксированные деревья
PLATFORMIO_CORE_DIR=~/.platformio-ylgr pio test -d MeshCore -e native
```

Последняя строка гоняет 51 нативный тест (набор MeshCore и наши) на восстановленном клоне пейджера. Им нужен g++ на хосте; на Windows запускайте их в WSL или Docker.

CI на каждый push гоняет `check.py` и gitleaks по всей истории. Push в `main` и pull request, где изменена не только документация, ещё поднимают клоны из патчей, гоняют нативные тесты и собирают обе прошивки.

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
