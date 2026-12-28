# Third-party notices

Ylgr is firmware for two Heltec V4 boards, built on top of MeshCore and MeshCoreTel-firmware. This file lists what is ours, what is upstream, and what third-party components end up inside the published pager and hub applications.

What is ours: the changes and new files written for Ylgr are source-available under the PolyForm Noncommercial License 1.0.0 (see `LICENSE` and `NOTICE`). That licence covers only our own work. The upstream parts of every modified file stay under their original licences: MeshCore and MeshCoreTel-firmware are MIT, and their full texts with all copyright lines are in `LICENSES/MIT-MeshCore.txt` and `LICENSES/MIT-MeshCoreTel-firmware.txt`. Fixes cherry-picked from upstream MeshCore stay MIT as well.

Nothing in the PolyForm Noncommercial licence restricts the rights granted by the LGPL, MIT, BSD, Apache or zlib licences for the third-party components; recipients may modify the combined work for their own use and reverse engineer it for debugging such modifications.

The licence texts listed below are in `LICENSES/`: copies of the licence files shipped in the packages or in their source repositories, or, where a package has none, the licence block of its source headers with the comment markers removed.

Every pager release carries `LICENSE`, `NOTICE`, this file and `LICENSES.zip` (the `LICENSES/` folder) next to the firmware image, so the notices travel with the binary.

## Pager binary

Binary: PlatformIO environment `heltec_v4_companion_radio_ble` of MeshCore (clone pinned in `patches/sources.json`), platform `espressif32` 6.11.0, Arduino-ESP32 2.0.17 (PlatformIO package `framework-arduinoespressif32` 3.20017.241212), ESP-IDF 4.4.7, GCC 8.4.0 (`toolchain-xtensa-esp32s3` 8.4.0+2021r2-patch5).

"Linked" is yes when the component is compiled into the image and no when it is only present in the build directory.

### Firmware code and libraries fetched by PlatformIO

| Component | Version | SPDX licence | Copyright holder | Source | Linked | Licence text |
|---|---|---|---|---|---|---|
| MeshCore (base of the pager) | 1.18.0, commit 81dbae5 | MIT | Scott Powell / rippleradios.com | https://github.com/meshcore-dev/MeshCore | yes | `MIT-MeshCore.txt` |
| ed25519 (in the MeshCore tree, `lib/ed25519`) | as in MeshCore 1.18.0 | Zlib | Orson Peters | https://github.com/meshcore-dev/MeshCore (`lib/ed25519`) | yes | `Zlib-ed25519.txt` |
| RadioLib | 7.7.1 (pinned commit 6d89348) | MIT | Jan Gromeš | https://github.com/jgromes/RadioLib | yes | `MIT-RadioLib.txt` |
| Crypto | 0.4.0 | MIT | Southern Storm Software, Pty Ltd | https://github.com/rweather/arduinolibs | yes | `MIT-Crypto.txt` (1) |
| CayenneLPP | 1.6.1 | MIT | Electronic Cats | https://github.com/ElectronicCats/CayenneLPP | yes | `MIT-CayenneLPP.txt` (2) |
| RTClib | 2.1.4 | MIT | Adafruit Industries | https://github.com/adafruit/RTClib | yes | `MIT-RTClib.txt` |
| Melopero RV3028 | 1.2.0 | MIT | Melopero | https://github.com/melopero/Melopero_RV-3028_Arduino_Library | yes | `MIT-Melopero-RV3028.txt` |
| INA226 | 0.6.6 | MIT | Rob Tillaart | https://github.com/RobTillaart/INA226 | yes | `MIT-INA226.txt` |
| Adafruit INA3221 | 1.0.1 | MIT | Limor Fried (Adafruit Industries) | https://github.com/adafruit/Adafruit_INA3221 | yes | `MIT-Adafruit-INA3221.txt` |
| Adafruit BusIO | 1.17.4 | MIT | Adafruit Industries | https://github.com/adafruit/Adafruit_BusIO | yes | `MIT-Adafruit-BusIO.txt` |
| Adafruit GFX Library | 2.0.0 | BSD-2-Clause | Adafruit Industries | https://github.com/adafruit/Adafruit-GFX-Library | yes | `BSD-Adafruit-GFX.txt` |
| Adafruit SSD1306 | 2.5.17 | BSD-3-Clause | Adafruit Industries | https://github.com/adafruit/Adafruit_SSD1306 | yes | `BSD-Adafruit-2012.txt` |
| Adafruit INA219 | 1.2.3 | BSD-3-Clause | Adafruit Industries | https://github.com/adafruit/Adafruit_INA219 | yes | `BSD-Adafruit-2012.txt` |
| Adafruit INA260 | 1.5.4 | BSD-3-Clause | Adafruit Industries | https://github.com/adafruit/Adafruit_INA260 | yes | `BSD-Adafruit-2012.txt` |
| Adafruit SHTC3 | 1.0.2 | BSD-3-Clause | Adafruit Industries | https://github.com/adafruit/Adafruit_SHTC3 | yes | `BSD-Adafruit-2012.txt` |
| Adafruit AHTX0 | 2.0.6 | BSD-3-Clause | Limor Fried (Adafruit Industries) | https://github.com/adafruit/Adafruit_AHTX0 | yes | `BSD-Adafruit-AHTX0.txt` |
| Adafruit MLX90614 | 2.1.7 | BSD-3-Clause | Limor Fried (Adafruit Industries) | https://github.com/adafruit/Adafruit-MLX90614-Library | yes | `BSD-Adafruit-MLX90614.txt` |
| Adafruit BME280 | 2.3.0 | BSD-3-Clause | Limor Fried and Kevin Townsend (Adafruit Industries) | https://github.com/adafruit/Adafruit_BME280_Library | yes | `BSD-Adafruit-BME280.txt` |
| Adafruit BME680 (with Bosch BME68x driver) | 2.0.6 | BSD-style (Adafruit), BSD-3-Clause (Bosch driver files) | Adafruit Industries; Bosch Sensortec GmbH | https://github.com/adafruit/Adafruit_BME680 | yes | none in package (3) |
| Adafruit BMP280 | 2.6.8 | BSD-style | Adafruit Industries | https://github.com/adafruit/Adafruit_BMP280_Library | yes | none in package (3) |
| Adafruit BMP085 | 1.2.4 | BSD-style | Adafruit Industries | https://github.com/adafruit/Adafruit-BMP085-Library | yes | none in package (3) |
| Adafruit VL53L0X (with ST VL53L0X API) | 1.2.5 | BSD-style (Adafruit), BSD-3-Clause (ST API files) | Adafruit Industries; STMicroelectronics | https://github.com/adafruit/Adafruit_VL53L0X | yes | none in package (3) |
| Sensirion Core | 0.7.3 | BSD-3-Clause | Sensirion AG | https://github.com/Sensirion/arduino-core | yes | `BSD-Sensirion-Core.txt` |
| Sensirion I2C SHT4x | 1.1.2 | BSD-3-Clause | Sensirion AG | https://github.com/Sensirion/arduino-i2c-sht4x | yes | `BSD-Sensirion-SHT4x.txt` |
| MicroNMEA | 2.0.6 | LGPL-2.1 | Steve Marple | https://github.com/stevemarple/MicroNMEA | yes | `LGPL-2.1.txt` |
| Arduino_LPS22HB | 1.0.3 | LGPL-2.1-or-later | Arduino SA | https://github.com/arduino-libraries/Arduino_LPS22HB | yes | `LGPL-2.1.txt` |

Notes:

1. The Crypto package has no licence file. The MIT text is the licence block at the top of its source headers, reproduced in `LICENSES/MIT-Crypto.txt` with the comment markers removed.
2. The CayenneLPP licence file carries no copyright line; Electronic Cats is the package author.
3. These packages contain no licence file. Their source headers state a BSD licence ("all text above must be included in any redistribution") or the Bosch and STMicroelectronics BSD-3-Clause notices. The notices stay in the source files that PlatformIO fetches; the components are named here so that the attribution travels with the binary.

The pager environment pulls in many sensor drivers through the shared sensor code of MeshCore, even though the pager has no such sensors. They are listed because they are linked.

### Arduino-ESP32 core and libraries

All from the PlatformIO package `framework-arduinoespressif32` 3.20017.241212 (Arduino-ESP32 2.0.17), source https://github.com/espressif/arduino-esp32 (tag 2.0.17).

| Component | Version | SPDX licence | Copyright holder | Linked | Licence text |
|---|---|---|---|---|---|
| Arduino core (`FrameworkArduino`, `cores/esp32`) | 2.0.17 | LGPL-2.1-or-later | Arduino Team and Espressif Systems contributors | yes | `LGPL-2.1.txt` |
| WiFi, FS, SPIFFS, SPI, Wire libraries | 2.0.0 (package library version) | LGPL-2.1-or-later | Arduino and Espressif Systems contributors | yes | `LGPL-2.1.txt` |
| BLE library (ESP32 BLE Arduino) | 2.0.0 (package library version) | Apache-2.0 | Neil Kolban, Espressif Systems | yes | `Apache-2.0.txt` |
| libb64 (inside the core) | as in 2.0.17 | public domain (copyright-only dedication) | the libb64 authors | yes | text in the package at `cores/esp32/libb64/LICENSE` |

The Arduino-ESP32 package itself declares LGPL-2.1-or-later in its `package.json`.

### ESP-IDF 4.4.7 prebuilt components and toolchain runtime

Linked as prebuilt static libraries from `tools/sdk/esp32s3` of the Arduino-ESP32 package. Source: https://github.com/espressif/esp-idf (tag v4.4.7). Espressif's own list of the third-party code in ESP-IDF and its licences: https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/COPYRIGHT.html.

| Component | Version | SPDX licence | Copyright holder | Linked | Licence text |
|---|---|---|---|---|---|
| ESP-IDF libraries (esp_wifi glue, nvs_flash, bt/Bluedroid, driver, esp_timer, heap, log, the SPIFFS glue `esp_spiffs`, wifi_provisioning, protocomm, espcoredump, Espressif's FreeRTOS additions and others) | 4.4.7 | Apache-2.0 | Espressif Systems (Shanghai) | yes | `Apache-2.0.txt` |
| FreeRTOS kernel (ESP-IDF fork: tasks, queues, lists, event groups) | 10.4.3 | MIT | Amazon.com, Inc. or its affiliates | yes | `MIT-FreeRTOS.txt` |
| Xtensa port and HAL (`xtensa_intr`, `xtensa_vectors`, `libxt_hal`) | as in ESP-IDF 4.4.7 | MIT | Cadence Design Systems, Inc. | yes | `MIT-Cadence-Xtensa.txt` |
| SPIFFS | pellepl/spiffs, commit 0dbb3f7 | MIT | Peter Andersson | yes | `MIT-SPIFFS.txt` |
| TLSF allocator (`heap_tlsf.c`) | 3.1 | BSD-3-Clause | Matthew Conte | yes | `BSD-TLSF.txt` |
| cJSON (`json`) | 1.7.17 | MIT | Dave Gamble and cJSON contributors | yes | `MIT-cJSON.txt` |
| lwIP | 2.1.2 (espressif/esp-lwip, commit a45be9e) | BSD-3-Clause | Swedish Institute of Computer Science, Adam Dunkels and contributors | yes | `BSD-lwIP.txt` |
| mbedTLS | 2.28.7 | Apache-2.0 | ARM Limited and contributors | yes | `Apache-2.0.txt` |
| wpa_supplicant (hostap) | as in ESP-IDF 4.4.7 | BSD-3-Clause | Jouni Malinen and contributors | yes | `BSD-wpa_supplicant.txt` |
| newlib | as in toolchain 8.4.0+2021r2-patch5 | BSD-style mix, public domain parts | Red Hat, Inc. and others | yes | `newlib-COPYING.NEWLIB.txt` |
| libstdc++, libgcc | GCC 8.4.0 | GPL-3.0-or-later WITH GCC-exception-3.1 | Free Software Foundation, Inc. | yes | in the toolchain package |

The GCC Runtime Library Exception 3.1 lets programs link the GCC runtime without the GPL applying to the program; its text is in the toolchain package (`share/licenses/gcc/COPYING.RUNTIME`). Single source files of lwIP, wpa_supplicant and newlib carry further copyright lines, which stay in those files inside ESP-IDF and the toolchain.

### Espressif binary components

The firmware also contains Espressif binary-only libraries: `libphy`, `libbtdm_app`, `libbtbb`, `libnet80211`, `libpp`, `libcore`, `libsmartconfig` and `libcoexist` (Wi-Fi, PHY and Bluetooth controller of the ESP32-S3). Espressif ships them in compiled form inside ESP-IDF and Arduino-ESP32 for use on Espressif chips, and they reach the firmware image unchanged, the same way as in any Arduino-ESP32 build. Their terms are those of the ESP-IDF distribution: https://github.com/espressif/esp-idf (v4.4.7) and the component repositories it links (esp32-wifi-lib, esp-phy-lib, esp32-bt-lib). The PlatformIO package carries no separate licence file for them.

## Written offer for LGPL-2.1 components

The pager binary statically links these LGPL-2.1 components:

- MicroNMEA 2.0.6
- Arduino_LPS22HB 1.0.3
- the Arduino-ESP32 2.0.17 core and its WiFi, FS, SPIFFS, SPI and Wire libraries

The tables above give the versions inside the released binary. The upstream trees are pinned by commit in `patches/sources.json`, but some PlatformIO library dependencies are declared as version ranges, so a fresh build may pick newer versions within those ranges. On request, the author provides the complete corresponding source of each released pager or hub binary, with the exact library versions it was built from and the build recipe needed to modify and relink the LGPL components, for at least three years from the release date of that binary. To request the corresponding source, [open an issue](https://github.com/therudywolf/ylgr/issues) and include the release tag.

Anyone can also rebuild from this repository: `python scripts/sources.py restore` and `python scripts/build.py pager` fetch the libraries and produce the image. To relink with a modified LGPL library, change it in the PlatformIO library folder of the build (or point `lib_deps` at your copy) and build again.

## Hub

The headless Heltec V4.3 application uses MeshCoreTel-firmware (MIT, see `LICENSES/MIT-MeshCoreTel-firmware.txt`) and the `heltec_v4_repeater_mqtt` environment. Starting with v7.3.7, the release includes a separate library source archive alongside the application. Use the same tag for the Ylgr source and the pinned upstream tree. Run `python scripts/sources.py restore repeater` and `python scripts/build.py repeater --public` in a clean checkout. For a modified library, follow the instructions in the library archive, rebuild and relink. The written source offer above also applies to the hub. Modification for personal use and debugging of changes to the LGPL components are permitted.

The hub includes code under LGPL-2.1 and LGPL-3.0. See the corresponding texts in `LICENSES/`, including GPL-3.0. The archive identifies the exact versions used for the build. The table also lists dependencies which may be present during compilation but omitted from the final application by the linker.

| Library | Version | SPDX licence | Copyright holder | Source |
|---|---|---|---|---|
| AsyncTCP | 3.6.1 | LGPL-3.0-or-later | ESP32Async and contributors | https://github.com/ESP32Async/AsyncTCP |
| ESPAsyncWebServer | 3.10.3 | LGPL-3.0-or-later | ESP32Async and contributors | https://github.com/ESP32Async/ESPAsyncWebServer |
| AsyncElegantOTA | 2.2.8 | MIT (its `Hash.h` is LGPL-2.1-or-later) | Ayush Sharma | https://github.com/ayushsharma82/AsyncElegantOTA |
| CRC32 | 2.0.1 | MIT | Christopher Baker | https://github.com/bakercp/CRC32 |
| RadioLib | 7.8.1 | MIT | Jan Gromeš | https://github.com/jgromes/RadioLib |
| ArduinoJson | 7.4.3 | MIT | Benoit Blanchon | https://github.com/bblanchon/ArduinoJson |
| esp-mqtt, mbedTLS 2.28.7, WiFiClientSecure | as in Arduino-ESP32 2.0.17 | Apache-2.0 (esp-mqtt, mbedTLS), LGPL-2.1-or-later (WiFiClientSecure) | Espressif Systems; ARM Limited; Arduino and Espressif contributors | https://github.com/espressif/arduino-esp32 |

The hub also uses Crypto, CayenneLPP, RTClib, MicroNMEA, Arduino_LPS22HB and sensor libraries from the pager table. Arduino-ESP32 supplies the core, FS, SPIFFS, SD, Update, Preferences, SPI, Wire and WiFi. See the additional notices for AsyncElegantOTA, ArduinoJson, CRC32, FatFs, http_parser, libb64, Adafruit, Bosch and ST in `LICENSES/`. The board generates the TLS key at runtime.

## Tools

- `tools/ui_preview/glcdfont.c` is the classic 5x7 font of Adafruit GFX, BSD licence, Copyright (c) 2012 Adafruit Industries. Licence text: `LICENSES/BSD-Adafruit-GFX.txt`. It is used only by the screen preview tool on a PC and is not part of any firmware image.
- esptool (GPL-2.0-or-later) is used as an external program by the flash scripts. It is installed separately, is not distributed in this repository and is not linked to anything here.

## Not linked into the pager

These libraries are present in the pager build (its build directory or the prebuilt ESP-IDF libraries) but, according to the link map checked at audit time, none of their code is in the firmware image, so no notice for the binary is needed. Licences, for information:

| Library | Version | SPDX licence |
|---|---|---|
| ArduinoJson | 7.4.3 | MIT |
| Adafruit NeoPixel | 1.15.5 | LGPL-3.0 |
| Adafruit SH110X | 2.1.15 | BSD-3-Clause |
| Adafruit Unified Sensor | 1.1.15 | Apache-2.0 |
| base64 (Densaugeo) | 1.4.0 | MIT |
| Arduino-ESP32 LittleFS library | 2.0.0 (package library version) | LGPL-2.1-or-later |
| protobuf-c (ESP-IDF) | as in ESP-IDF 4.4.7 | BSD-2-Clause |
