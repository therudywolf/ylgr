# Ylgr hub v7.3.8 · Heltec V4.3

[Русский](#первый-запуск) · [Release files](https://github.com/therudywolf/ylgr/releases/tag/hub-v7.3.8) · [Source and build tools](https://github.com/therudywolf/ylgr/tree/hub-v7.3.8)

[Storage migration and recovery](HUB-STORAGE.md) · [Перенос и восстановление данных](HUB-STORAGE.md#восстановление-на-heltec-v43)

## First start

This application is for the headless Heltec V4.3 with the KCT8103L amplifier, a compatible bootloader and two 0x640000 application slots. It does not initialize a blank flash. **Attach an 868 MHz antenna before the radio can start.** Check the hardware, radio settings and local rules before use. A running repeater can transmit automatically.

1. Compare the application SHA-256 with `SHA256SUMS`. Keep your current application and a private backup of the device data. Confirm the active slot. The project's USB updater writes the application at `0x10000` and leaves the board in the bootloader by default. Its `--backup` flag continues straight to writing. If the second slot is active, writing the first alone leaves the old application selected. Never erase flash or use a merged image.
2. Read the USB startup message at 115200 baud. On an existing node, continue only after `YLGR_STORAGE READY` and check its public mesh identity. For `HOLD`, `RECOVERY` or unexpected `EMPTY`, stop and follow [the recovery guide](HUB-STORAGE.md). The firmware never formats an unmountable volume.
3. **New device only.** If the mounted filesystem is empty and the console shows `YLGR_STORAGE EMPTY`, release PRG, hold it for at least five seconds and release it again. This authorizes creation of a new mesh identity. Wait for `READY`.
4. For initial setup, use a trusted USB serial terminal with CR line endings, local echo and logging disabled. Replace the angle-bracket fields below and send one command per line. Use a unique admin password of 8-15 printable ASCII characters without spaces, distinct from the guest password. Check each reply before continuing.
5. Wait for Wi-Fi and the certificate to be ready. Compare the SHA-256 fingerprint reported over USB with the browser's certificate details **before entering the admin password**. The certificate is self-signed. An untrusted-certificate or name warning is expected. Stop if the fingerprints differ.

```text
ver
password <new-admin-password>
set wifi.pwd <network-password>
set wifi.ssid <network-name>
set web on
get wifi.status
get web.status
get web.fingerprint
```

The device generates its own RSA-2048 key and self-signed certificate on first boot and reuses them from NVS. A device upgraded from a build with an embedded certificate changes fingerprint once. Recheck it over USB. Preserved, valid non-default credentials still work. The upstream default admin value is disabled. Skip setup commands for settings you want to keep. Existing broker choices may resume automatically. On a fresh installation no MQTT broker is selected. Configure the node name, local radio profile, path hash mode and observer settings separately. The [MOW profile](https://github.com/therudywolf/ylgr/blob/hub-v7.3.8/docs/MESHCORETEL.md) is optional.

`pending` means initialization is in progress. For `storage-error`, `invalid` or `generation-error`, the panel remains closed. Preserve the device state and diagnose over USB. There is no shared fallback key. Do not copy NVS between devices or publish backups. The application does not enable flash encryption. Protect physical access to the board. Only roll back on verified healthy storage. Older firmware may erase a damaged filesystem. Verify the certificate again before signing in.

## Первый запуск

Образ приложения предназначен для Heltec V4.3 без экрана с усилителем KCT8103L, совместимым загрузчиком и двумя слотами по `0x640000`. Для пустой флеш-памяти этого файла недостаточно. **До запуска радио установите антенну 868 МГц.** Репитер может передавать автоматически. Проверьте параметры радиосети и допустимые для вашего региона частоту и мощность.

1. Сверьте SHA-256 образа с `SHA256SUMS`, сохраните прежнее приложение и резервную копию данных отдельно. Проверьте активный слот. USB-скрипт проекта пишет приложение в `0x10000` и по умолчанию оставляет плату в загрузчике. С флагом `--backup` сразу после копирования данных начинается запись. Если активен второй слот, запись только в первый не сменит загружаемую версию. Не стирайте флеш и не используйте объединённый образ.
2. Проверьте сообщение по USB на скорости 115200 бод. На настроенном узле дождитесь `YLGR_STORAGE READY` и сверьте публичный идентификатор MeshCore. При `HOLD`, `RECOVERY` или неожиданном `EMPTY` остановитесь и откройте [инструкцию по восстановлению](HUB-STORAGE.md#восстановление-на-heltec-v43). При ошибке монтирования раздел не форматируется.
3. **Только для нового устройства.** Если пустой раздел успешно смонтирован и появилось сообщение `YLGR_STORAGE EMPTY`, отпустите PRG, удерживайте не менее пяти секунд и отпустите снова. Это разрешает создать новый ключ узла. Дождитесь `READY`.
4. Для первой настройки используйте USB-терминал с окончанием строк CR, отключите локальное эхо и журнал. Выполните команды из блока выше по одной, заменив поля в угловых скобках своими значениями. Выберите уникальный пароль администратора из 8-15 печатных символов ASCII без пробелов. Гостевой пароль должен отличаться. Проверяйте ответ после каждой команды.
5. Дождитесь подключения к Wi-Fi и окончания генерации. До ввода пароля в браузере сверьте отпечаток SHA-256 сертификата с выводом `get web.fingerprint` по USB. Сертификат самоподписанный, поэтому браузер может предупредить о недоверенном сертификате или имени. При несовпадении отпечатков остановитесь.

При первом запуске плата создаёт ключ RSA-2048 и сертификат. Они сохраняются в NVS между перезагрузками. При переходе со встроенного сертификата отпечаток сменится один раз. Сверьте его заново. Действующие собственные параметры при обновлении повторно вводить не нужно. Стандартный пароль исходной прошивки отключён. Ранее включённые брокеры могут возобновить работу. На чистой плате MQTT отключён. Имя узла, регион, радиопараметры и длину хеша пути настройте отдельно.

При `pending` дождитесь готовности. При `invalid`, `storage-error` или `generation-error` панель остаётся закрытой. Сохраните данные, продолжайте диагностику по USB. Общего резервного ключа нет. Прошивка не включает шифрование флеш-памяти. Не копируйте NVS между устройствами, ограничьте физический доступ и храните резервные копии закрытыми. Откат допустим только после проверки исправности хранилища. Старая прошивка может стереть повреждённый раздел. Перед входом снова проверьте сертификат.
