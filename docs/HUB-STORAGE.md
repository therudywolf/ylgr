# Ylgr Hub v7.3.8 · Heltec V4.3

[Русский](#восстановление-на-heltec-v43) · [HTTPS and initial credentials](HUB-SETUP.md)

## Before upgrading

Keep a verified, private, off-device snapshot of this board's application, boot selection, NVS and SPIFFS. Confirm the active slot and the board model. A running repeater can transmit automatically. Keep the antenna connected. The build is an application image only.

The first boot checks the mesh key pair, 299-byte settings record, Wi-Fi, MQTT, web settings, access list, regions and any required board profile marker. A legacy installation with an unused access list or region map may start with an empty list. A missing required record, incompatible layout or ambiguous key stops startup. A legacy backup is eligible only when its primary is absent. An incomplete temporary file never supplies settings.

Valid legacy files receive a verified second copy on the same SPIFFS volume. A normal reboot leaves those records untouched. On updates, a verified journal becomes authoritative when renamed. It is removed only after both current copies and their check record have been verified. This protects each record individually. It cannot repair a whole partition, detect every pre-existing error in unprotected legacy files or authenticate changes made outside the firmware.

## Reading USB startup messages

| Message at 115200 baud | Action |
|---|---|
| `YLGR_STORAGE READY` | Check the same public mesh identity, settings, permissions, Wi-Fi, MQTT and web access before accepting an upgrade. |
| `RECOVERY`, `BACKUP`, `NO_MIRROR`, `PENDING` | A verified record can still be used. Changes to the affected record are blocked. Preserve a new snapshot before investigating. An intact committed journal is retried at the next boot. |
| `HOLD` and a reason | Stop. Leave the data intact. Inspect a copy offline. A mount failure never starts formatting. Do not boot older auto-formatting firmware against suspect storage. |
| `EMPTY` | On a previously configured node, stop. Only on a new device with an already mounted empty filesystem, release PRG, hold it for at least five seconds and release it. This authorizes a new mesh identity. Raw blank flash cannot be initialized here. |

TLS credentials are separate in NVS. On migration from an embedded HTTPS certificate, verify the new fingerprint locally before signing in. The mesh identity must remain unchanged. After a failed upgrade, compare the snapshot with the last known good copy from the same board. Preserve the newest confirmed permissions. Do not restore an old access list in isolation or mix files from different devices.

## Восстановление на Heltec V4.3

Перед обновлением нужна проверенная копия приложения, выбора загрузочного слота, NVS и SPIFFS с этой платы. Храните её отдельно и закрыто. При обычном запуске возможна передача в эфир, оставьте антенну подключённой.

При первом старте прошивка проверяет пару ключей MeshCore, общие настройки длиной 299 байт, Wi-Fi, MQTT, веб-панель, права, регионы и метку профиля для соответствующей сборки. Если в прежней версии список прав или регионов отсутствовал, он начинает работу пустым. При несовместимом формате, отсутствии обязательных данных или конфликте ключей запуск останавливается.

Резервная копия каждой записи хранится в том же разделе. При сохранении прошивка проверяет временный файл, затем фиксирует запись переименованием в журнал. До подтверждения обеих копий приоритет у журнала. После прерывания сохранение продолжается с последней подтверждённой версии. Гарантия относится к одной записи. Сбой всего раздела требует отдельного бэкапа. Ошибку, которая уже была в старом файле и сохранила допустимый формат, обнаружить удаётся не всегда.

| Сообщение по USB на скорости 115200 | Действие |
|---|---|
| `YLGR_STORAGE READY` | Сверьте публичный идентификатор узла, настройки, права, подключение Wi-Fi, MQTT и доступ к панели. |
| `RECOVERY`, `BACKUP`, `NO_MIRROR`, `PENDING` | Доступна проверенная копия. Сохранение затронутой записи заблокировано. Сначала снимите копию для диагностики. Целый журнал обрабатывается при следующей загрузке. |
| `HOLD` и причина | Остановитесь и исследуйте копию вне устройства. Не стирайте раздел. Не запускайте на повреждённой файловой системе старую версию с автоформатированием. |
| `EMPTY` | На настроенном узле остановитесь. Только на новом устройстве с уже смонтированным пустым разделом отпустите PRG, удерживайте не менее пяти секунд и отпустите. Это разрешает создание нового ключа узла. |

Ключ HTTPS хранится отдельно в NVS. При переходе со встроенного сертификата проверьте новый отпечаток по USB перед авторизацией. Ключ MeshCore должен остаться прежним. Для восстановления сверяйте снимки одной платы, учитывая последние подтверждённые отзывы прав. Не переносите список прав отдельно из старого снимка.
