# Ylgr

[English](README.md) · **Русский** · [Платы](#выберите-плату) · [Сборка](#сборка-для-одной-платы) · [Авторство](#лицензия)

<p align="center">
  <img src="https://raw.githubusercontent.com/therudywolf/ylgr/main/docs/readme/cover.ru.png" width="720" alt="Ylgr · пейджер и ретранслятор в сети MeshCore">
</p>

[![License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/license-PolyForm%20Noncommercial%201.0.0-orange)](LICENSE)
[![verify](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml/badge.svg)](https://github.com/therudywolf/ylgr/actions/workflows/verify.yml)
[**Пейджер v9.0.4**](https://github.com/therudywolf/ylgr/releases/tag/pager-v9.0.4) · [**Репитер v7.3.8**](https://github.com/therudywolf/ylgr/releases/tag/hub-v7.3.8)

**Пейджер** показывает личные сообщения и упоминания на OLED-экране и подключается к приложению MeshCore по Bluetooth. **Репитер** ретранслирует пакеты LoRa и может передавать сведения о приёме и передаче в MeshCoreTel через Wi-Fi. Каждая плата работает самостоятельно.

Обе прошивки сохраняют SPIFFS без автоматического форматирования при ошибке монтирования. Перед обновлением действующего узла прочитайте инструкцию по восстановлению для своей платы.

## Выберите плату

| Heltec WiFi LoRa 32 | Пейджер | Репитер-хаб |
|---|---|---|
| Плата | V4.2 с OLED и GC1109 | V4.3 без экрана, KCT8103L |
| Приложение | [Скачать v9.0.4](https://github.com/therudywolf/ylgr/releases/download/pager-v9.0.4/ylgr-pager-heltec-v4-v9.0.4.bin) | [Скачать v7.3.8](https://github.com/therudywolf/ylgr/releases/download/hub-v7.3.8/ylgr-hub-v7.3.8-heltec-v4.3.bin) |
| Контрольные суммы | [SHA256SUMS пейджера](https://github.com/therudywolf/ylgr/releases/download/pager-v9.0.4/SHA256SUMS) | [SHA256SUMS хаба](https://github.com/therudywolf/ylgr/releases/download/hub-v7.3.8/SHA256SUMS) |
| Инструкции | [Восстановление](docs/PAGER-STORAGE.md) · [Макет пейджера](tools/pager_demo/README.md) | [Первый запуск](docs/HUB-SETUP.md#первый-запуск) · [Восстановление](docs/HUB-STORAGE.md#восстановление-на-heltec-v43) |
| Цель сборки | `pager` | `repeater` |
| Окружение PlatformIO | `heltec_v4_companion_radio_ble` | `heltec_v4_repeater_mqtt` |

**Сверьте ревизию платы и маркировку усилителя. Подключите антенну 868 МГц до включения радио.** Образы не взаимозаменяемы. Каждый содержит только приложение и требует совместимой разметки флеш-памяти.

## Пейджер

<p align="center">
  <img src="https://raw.githubusercontent.com/therudywolf/ylgr/main/docs/img/pager-boot.gif" width="46%" alt="Загрузка пейджера">
  <img src="https://raw.githubusercontent.com/therudywolf/ylgr/main/docs/img/pager-home.gif" width="46%" alt="Входящее сообщение и реакция волка C3 → C4 → C3">
</p>

Кадры отрисованы [кодом OLED](tools/ui_preview/) на вымышленных данных. Семь вкладок — главный экран, ЛС, каналы, узлы, эфир, сервис и меню. Короткое нажатие переводит к следующему пункту, удержание открывает его, двойное нажатие возвращает назад.

- В архиве хранится до 32 личных сообщений и упоминаний. Для каналов отведён общий буфер на 64 сообщения в оперативной памяти. Есть 15 быстрых ответов.
- Доступны режимы ЭКО, НОРМАЛ и ТУРБО. На батарее ESP32-S3 может спать между пакетами. Если включить окна BLE, после автосна пейджер снова доступен для обнаружения на 30 секунд каждые 10 минут.
- В разделе **Сервис → Выбор репитера** можно закрепить узел из контактов. В публичной сборке он заранее не выбран. Для статуса нужны хотя бы гостевые права, для команд — права администратора.
- SOS может отправить сообщение в канал и обратиться к трём избранным адресатам. Для личных сообщений предусмотрено до трёх попыток с подтверждением. При запуске SOS сообщения действительно уходят в эфир.

## Репитер

Основа хаба — [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware). Репитер восстанавливает Wi-Fi и соединение с MQTT, следит за приёмом и управляет усилителем LNA. Локальная панель HTTPS работает независимо от брокера. О перезапуске или длительной потере Wi-Fi хаб может сообщить администратору по LoRa.

Новый хаб создаёт собственный ключ HTTPS и сертификат. Задайте пароль администратора и сеть по USB. Перед входом в панель сверьте отпечаток сертификата. В нейтральной сборке нет общего пароля и заранее выбранного брокера. Для [страницы состояния](docs/HUB-HEALTH.md) только для чтения нужен флаг сборки `WEB_PUBLIC_HEALTH=1`.

### Профиль сети

[MeshCoreTel MOW](docs/MESHCORETEL.md) использует 868,731 МГц, полосу 62,5 кГц, SF7, CR 4/7 и двухбайтовые хеши пути (`path.hash.mode 1`). Настройте профиль на каждой плате. Регион наблюдателя MQTT у репитера задаётся отдельно.

```mermaid
flowchart TB
    Up["upstream<br/>MeshCore, MeshCoreTel-firmware"] --> Patch["patches/ + overlays/"]
    Patch -->|"build.py pager"| Pager["Пейджер<br/>Heltec V4.2 OLED"]
    Patch -->|"build.py repeater"| Hub["Репитер-хаб<br/>Heltec V4.3 без экрана"]
    Phone["Телефон<br/>приложение MeshCore"] <-->|BLE| Pager
    Pager <-->|"LoRa 868.731 МГц<br/>BW 62.5, SF7, CR 4/7"| Net(("сеть MOW"))
    Net <-->|LoRa| Hub
    Hub -.->|"алерты админу по LoRa"| Pager
    Hub -->|"Wi-Fi 2.4 ГГц"| Web["веб-панель"]
    Hub -->|"Wi-Fi 2.4 ГГц"| MQTT["MQTT-брокер"]
```

## Сборка для одной платы

Нужны Python 3.10+, Git и [PlatformIO](https://platformio.org/) (`python -m pip install platformio`). В новой копии репозитория восстановите исходники нужной платы. Переходите к сборке, только если полученное дерево совпало с [sources.json](patches/sources.json). Обе команды сборки используют отдельную папку `~/.platformio-ylgr`. Подключать плату не нужно.

### V4.2 · Пейджер

```sh
python scripts/sources.py restore pager
python scripts/build.py pager --public
```

Файл сборки — `MeshCore/.pio/build/heltec_v4_companion_radio_ble/firmware.bin`.

### V4.3 · Репитер-хаб

```sh
python scripts/sources.py restore repeater
python scripts/build.py repeater --public
```

Файл сборки — `MeshCoreTel-firmware/.pio/build/heltec_v4_repeater_mqtt/firmware.bin`.

Для **личной сборки** скопируйте [ylgr.example.json](ylgr.example.json) в `ylgr.local.json` и опустите `--public`. Необязательный `hub_pubkey_prefix` содержит первые шесть байт публичного ключа хаба (12 шестнадцатеричных цифр). Дополнительные флаги задаются в `extra_defines` для своей платы. Храните личные образы и конфигурацию вне Git.

### Перед обновлением платы

1. Сверьте контрольную сумму образа, идентификатор платы и активный слот. Сохраните и проверьте отдельную копию загрузочных данных, NVS, SPIFFS и старого приложения. Резерв на той же плате не спасёт при потере раздела.
2. Установите [esptool](https://github.com/espressif/esptool) и pyserial отдельно (`python -m pip install esptool pyserial`). Для пейджера используйте [flash_safe.py](scripts/flash_safe.py), для репитера — [flash_repeater_safe.py](scripts/flash_repeater_safe.py). Для автоопределения платы задайте `pager_mac` или `hub_mac`. С `--port` сверьте показанный MAC. Скачанный образ выбирается через `--bin`.
3. **С флагом `--backup` скрипт сохраняет данные и сразу записывает приложение по адресу `0x10000`.** Если после OTA активен второй слот, запись только в первый не переключит загрузку. Остановитесь и проверьте выбор загрузчика. Не стирайте флеш-память и не используйте склеенные образы.
4. Скрипт пейджера пытается перезапустить плату. Скрипт репитера по умолчанию оставляет плату в загрузчике ROM. Перед перезапуском проверьте антенну, после него сверьте версию, идентичность узла и настройки. Подробности в [справочнике](docs/REFERENCE.md#прошивка).

## Структура репозитория

- В [`patches/`](patches/) хранятся серии патчей для каждой платы. В [`overlays/`](overlays/) лежат изменённые файлы целиком, чтобы их было удобно читать и сравнивать.
- В [`scripts/`](scripts/) собраны скрипты восстановления исходников, сборки, обновления, проверок и генерации шрифта и иконок. [`tools/ui_preview/`](tools/ui_preview/) отрисовывает экраны пейджера на ПК из `CyberUI.h` с помощью Docker, g++ и Pillow.
- [Справочник](docs/REFERENCE.md) · [Состояние хаба](docs/HUB-HEALTH.md) · [Планы](docs/ROADMAP.md).

После коммита в клоне выполните `python scripts/sources.py save pager` или `python scripts/sources.py save repeater`. Команда обновит патч, файлы в `overlays/` и запись в манифесте для выбранной платы.

## Проверки

```sh
python scripts/check.py
python -IB tools/release_check/verify_pair.py
node tools/pager_demo/test.mjs
```

[Проверки пары](tools/release_check/README.md) охватывают питание, BLE, обмен сообщениями и восстановление данных. [Цифровой стенд](tools/repeater_bench/README.md) проверяет хаб на ПК. После восстановления клона пейджера запустите в Linux или WSL `PLATFORMIO_CORE_DIR=~/.platformio-ylgr pio test -d MeshCore -e native`. Дождитесь окончания сборки в этом клоне перед началом тестов.

По желанию установите проверки сообщений коммитов и отправки кода командой `python scripts/install_hooks.py` после восстановления клонов. Удаление выполняет `python scripts/install_hooks.py --remove`. [Secret scan](.github/workflows/secret-scan.yml) проверяет изменения при push и в pull request. [Verify](.github/workflows/verify.yml) восстанавливает оба дерева, запускает тесты и собирает обе прошивки при изменениях в main и pull request, выходящих за пределы документации.

## Отказ от ответственности

Всё на ваш страх и риск. Прошивка хаба управляет усилителем ~28 дБм, а разовый радиопрофиль поднимает мощность передачи выше значения upstream по умолчанию: проверьте, что разрешено на 868 МГц там, где вы живёте. Ylgr — независимый проект, не связанный с MeshCore, Ripple Radios, MeshCoreTel и Heltec и не одобренный ими.

## Благодарности

[MeshCore](https://github.com/meshcore-dev/MeshCore): Scott Powell / rippleradios.com и участники. [MeshCoreTel-firmware](https://github.com/VBart/MeshCoreTel-firmware): Valentin V. Bartenev, форк MeshCore-EastMesh Jared Dohrman. Сторонние библиотеки: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Изменения

[CHANGELOG.md](CHANGELOG.md).

## Лицензия

Изменения и файлы, которые [Rudy Wolf](https://github.com/therudywolf) создал для Ylgr, распространяются по [PolyForm Noncommercial 1.0.0](LICENSE). Код можно изучать, запускать, изменять и распространять для некоммерческих целей. Для коммерческого использования нужно отдельное разрешение правообладателя.

**При передаче копии** всего проекта или части кода, включая изменённую версию, передайте получателю текст лицензии или [ссылку на него](https://polyformproject.org/licenses/noncommercial/1.0.0) и сохраните обе строки из [NOTICE](NOTICE) без изменений.

```text
Required Notice: Copyright (c) 2026 Rudy Wolf (https://github.com/therudywolf)
Required Notice: Original project: https://github.com/therudywolf/ylgr
```

Если вы используете этот код в своём проекте, пожалуйста, укажите в README [Rudy Wolf](https://github.com/therudywolf) и дайте [ссылку на исходный репозиторий](https://github.com/therudywolf/ylgr).

Исходный код MeshCore и MeshCoreTel в патчах и полных копиях файлов остаётся под своими лицензиями MIT ([MeshCore](LICENSES/MIT-MeshCore.txt), [MeshCoreTel-firmware](LICENSES/MIT-MeshCoreTel-firmware.txt)), а сторонние библиотеки в образе выпуска — под своими ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), [LICENSES/](LICENSES/)). Как прислать правку: [CONTRIBUTING.md](CONTRIBUTING.md).

## Безопасность

См. [SECURITY.md](SECURITY.md).
