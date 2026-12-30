#include <Arduino.h>   // needed for PlatformIO
#ifdef ESP32
  #include <esp_sleep.h>
  #if defined(HELTEC_LORA_V4)
    #include <esp_spiffs.h>
  #endif
  #include <driver/gpio.h>
  #include <soc/gpio_struct.h>
  #include <rom/rtc.h>      // rtc_get_reset_reason(): сырой код причины сброса
#endif
#include <Mesh.h>
#include "MyMesh.h"
#include "WolfDiag.h"
#if defined(DISPLAY_CLASS) && defined(HELTEC_LORA_V4)
  #include "ui-new/CyberUI.h"
  #include "YlgrUsbReady.h"
#endif

// ---- MeshWolf reset diagnostics (reason of every reset + boot counter + previous run length) ----
#if defined(ESP32) && defined(HELTEC_LORA_V4) && defined(DISPLAY_CLASS)
  extern volatile uint32_t wolf_isr_cnt;          // LoRa DIO1 ISR calls; defined + incremented in RadioLibWrappers.cpp::setFlag()
#else
  RTC_NOINIT_ATTR volatile uint32_t wolf_isr_cnt; // no ISR counting on other targets: stays 0
#endif

#ifdef ESP32
static portMUX_TYPE wolfSleepMux = portMUX_INITIALIZER_UNLOCKED;   // критическая секция вокруг Light Sleep
#endif

namespace wolfdiag {
RTC_NOINIT_ATTR WolfDiagRtc g_rtc;
uint32_t g_prev_uptime_s = 0;
uint32_t g_prev_sleeps = 0;
uint32_t g_prev_isr = 0;
uint8_t g_prev_dio1_type = 0;
History g_hist = {};

void begin() {
  esp_reset_reason_t r = esp_reset_reason();
  int raw = (int)rtc_get_reset_reason(0);
  uint8_t code = (uint8_t)r;
  // ESP-IDF 4.4 maps ESP32-S3 USB_UART_CHIP_RESET (21) & USB_JTAG_CHIP_RESET (22) to ESP_RST_UNKNOWN (0)
  if (r == ESP_RST_UNKNOWN && (raw == 21 || raw == 22)) {
    code = RST_USB_HOST;
  }
  if (g_rtc.magic != kRtcMagic || r == ESP_RST_POWERON) {   // cold start: RTC content is undefined
    memset(&g_rtc, 0, sizeof(g_rtc));
    g_rtc.magic = kRtcMagic;
    g_prev_uptime_s = 0;
    g_prev_sleeps = 0;
    g_prev_isr = 0;
    g_prev_dio1_type = 0;
  } else {
    g_prev_uptime_s = g_rtc.last_uptime_s;
    g_prev_sleeps = g_rtc.sleeps;
    g_prev_isr = wolf_isr_cnt;
    g_prev_dio1_type = g_rtc.dio1_type;
  }

  // Boot-loop guard: count consecutive abnormal boots right after a short run; a normal boot or a long run clears it
  if (reasonBad(code) && g_prev_uptime_s < 30) {
    if (g_rtc.fast_bad < 255) g_rtc.fast_bad++;
  } else {
    g_rtc.fast_bad = 0;
  }

  g_rtc.boot_count++;
  g_rtc.reason_now = code;
  g_rtc.last_uptime_s = 0;
  g_rtc.sleeps = 0;
  g_rtc.dio1_type = 0;
  wolf_isr_cnt = 0;
}

// Писать во флеш можно только после аварийного сброса и не на просевшей батарее: BROWNOUT на почти пустом
// аккумуляторе = питание на грани, а запись SPIFFS в этот момент рискует оставить битую страницу.
static bool flashWriteSafe() {
  if (!reasonBad(g_rtc.reason_now)) return false;
  if (g_rtc.fast_bad > 3) return false;   // boot loop: stop rewriting the crash files every boot
  if (g_rtc.reason_now == ESP_RST_BROWNOUT) {
    static int mv = -1;
    if (mv < 0) mv = (int)board.getBattMilliVolts();
    if (mv > 0 && mv < 3600) return false;
  }
  return true;
}

void persist() {
  History h;
  memset(&h, 0, sizeof(h));
  File f = SPIFFS.open("/wolf_rst.bin", "r");
  if (f) {
    if (f.read((uint8_t*)&h, sizeof(h)) != sizeof(h) || h.magic != kHistMagic || h.n > kHistMax) {
      memset(&h, 0, sizeof(h));
    }
    f.close();
  }
  for (int i = kHistMax - 1; i > 0; i--) h.r[i] = h.r[i - 1];
  h.r[0] = g_rtc.reason_now;
  h.magic = kHistMagic;
  if (h.n < kHistMax) h.n++;
  g_hist = h;
  // Write to SPIFFS ONLY on abnormal reset (PANIC/WDT/BROWNOUT on a healthy battery) so normal boots cause zero flash wear
  if (flashWriteSafe()) {
    File w = SPIFFS.open("/wolf_rst.bin", "w");
    if (w) {
      w.write((const uint8_t*)&h, sizeof(h));
      w.close();
    }
  }
}

// Чёрный ящик: на каждую загрузку выводит строку в Serial, а во флеш (/wolf_boot.txt) пишет ТОЛЬКО при аварийных сбросах!
void logBoot(bool externalPowered) {
  char line[220];
  int len = snprintf(line, sizeof(line),
                     "B%lu %s rst=%s/%u raw=%d up=%lu z=%lu isr=%lu d1t=%u usb=%d heap=%uK fs=%u/%uK\n",
                     (unsigned long)g_rtc.boot_count, FIRMWARE_VERSION,
                     reasonName(g_rtc.reason_now), (unsigned)g_rtc.reason_now,
                     (int)rtc_get_reset_reason(0),
                     (unsigned long)g_prev_uptime_s, (unsigned long)g_prev_sleeps,
                     (unsigned long)g_prev_isr, (unsigned)g_prev_dio1_type,
                     externalPowered ? 1 : 0, (unsigned)(ESP.getFreeHeap() / 1024UL),
                     (unsigned)(SPIFFS.usedBytes() / 1024UL), (unsigned)(SPIFFS.totalBytes() / 1024UL));
  if (len < 0) return;
  Serial.print(line);
  if (!flashWriteSafe()) return;

  char buf[1152];
  size_t n = 0;
  File f = SPIFFS.open("/wolf_boot.txt", "r");
  if (f) {
    n = f.readBytes(buf, sizeof(buf) - 1);
    f.close();
  }
  buf[n] = 0;
  char* tail = buf;
  size_t tailLen = n;
  if (n > 850) {                        // держим последние ~10 аварийных записей без постоянного буфера в RAM
    char* p = buf + (n - 850);
    char* nl = strchr(p, '\n');
    if (nl) { tail = nl + 1; tailLen = n - (size_t)(tail - buf); }
  }
  File w = SPIFFS.open("/wolf_boot.txt", "w");
  if (w) {
    if (tailLen) w.write((const uint8_t*)tail, tailLen);
    w.write((const uint8_t*)line, (size_t)len);
    w.close();
  }
}
}  // namespace wolfdiag

// Believe it or not, this std C function is busted on some platforms!
static uint32_t _atoi(const char* sp) {
  uint32_t n = 0;
  while (*sp && *sp >= '0' && *sp <= '9') {
    n *= 10;
    n += (*sp++ - '0');
  }
  return n;
}

// interface manager
#include <helpers/MultiSerialInterface.h>
MultiSerialInterface interface_manager;

// include bluetooth interface
#if defined(BLE_PIN_CODE)
  #ifdef ESP32
    // include esp32 bluetooth interface
    #include <helpers/esp32/SerialBLEInterface.h>
    SerialBLEInterface bluetooth_interface;
  #elif defined(NRF52_PLATFORM)
    // include nrf52 bluetooth interface
    #include <helpers/nrf52/SerialBLEInterface.h>
    SerialBLEInterface bluetooth_interface;
  #elif defined(RP2040_PLATFORM)
    // include rp2040 (Pico W / CYW43) bluetooth interface
    #include <helpers/rp2040/SerialBLEInterface.h>
    SerialBLEInterface bluetooth_interface;
  #else
    #error "SerialBLEInterface is not defined for this platform"
  #endif
#endif

// include wifi interface
#ifdef ENABLE_WIFI_INTERFACE
  #ifndef WIFI_SSID
    #define WIFI_SSID ""
  #endif
  #ifndef WIFI_PWD
    #define WIFI_PWD ""
  #endif
  #ifndef TCP_PORT
    #define TCP_PORT 5000
  #endif
  #ifndef WIFI_RETRY_INTERVAL
    #if defined(RP2040_PLATFORM)
      #define WIFI_RETRY_INTERVAL 30000   // each attempt blocks loop(), so retry less often
    #else
      #define WIFI_RETRY_INTERVAL 10000   // millis between reconnect attempts
    #endif
  #endif
  #ifndef WIFI_RETRY_TIMEOUT
    #define WIFI_RETRY_TIMEOUT 5000     // RP2040: cap on how long one join may block loop()
  #endif
  #if defined(ESP32) || defined(RP2040_PLATFORM)
    #include <helpers/wifi/SerialWifiInterface.h>
    SerialWifiInterface wifi_interface;
  #else
    #error "SerialWifiInterface is not defined for this platform"
  #endif
#endif

// include usb interface
#if defined(ENABLE_USB_INTERFACE)
  #include <helpers/ArduinoSerialInterface.h>
  ArduinoSerialInterface usb_serial_interface;
#endif

// include ethernet interface
#if defined(ETHERNET_ENABLED)
  #include <helpers/ethernet/EthernetInterface.h>
  ETHERNET_CLASS ethernet_interface;
#endif

// include hardware serial interface
#if defined(SERIAL_RX)
  #include <helpers/ArduinoSerialInterface.h>
  ArduinoSerialInterface hardware_serial_interface;
  HardwareSerial companion_serial(1);
#endif

// platform file system
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  #include <InternalFileSystem.h>
  #if defined(QSPIFLASH)
    #include <CustomLFS_QSPIFlash.h>
    DataStore store(InternalFS, QSPIFlash, rtc_clock);
  #else
    #if defined(EXTRAFS)
      #include <CustomLFS.h>
      CustomLFS ExtraFS(0xD4000, 0x19000, 128);
      DataStore store(InternalFS, ExtraFS, rtc_clock);
    #else
      DataStore store(InternalFS, rtc_clock);
    #endif
  #endif
#elif defined(RP2040_PLATFORM)
  #include <LittleFS.h>
  DataStore store(LittleFS, rtc_clock);
#elif defined(ESP32)
  #include <SPIFFS.h>
  DataStore store(SPIFFS, rtc_clock);
#endif

/* GLOBAL OBJECTS */
#ifdef DISPLAY_CLASS
  #include "UITask.h"
  UITask ui_task(&board, &interface_manager);
#endif

StdRNG fast_rng;
SimpleMeshTables tables;
MyMesh the_mesh(radio_driver, fast_rng, rtc_clock, tables, store);

/* END GLOBAL OBJECTS */

void halt() {
  while (1) ;
}

/* WIFI RECONNECT TRACKERS */
#ifdef ENABLE_WIFI_INTERFACE
  bool wifi_needs_reconnect = false;
  unsigned long last_wifi_reconnect_attempt = 0;
  char wifi_ssid[33] = WIFI_SSID;   // replaced by stored prefs at boot, if set
  char wifi_pwd[64] = WIFI_PWD;
  bool wifi_was_connected = false;
  bool wifi_enabled = false;   // set at boot from prefs; false also when the effective SSID is blank
#endif

#if defined(ESP32) && defined(HELTEC_LORA_V4)
using ylgr::storage::Fault;

#ifdef DISPLAY_CLASS
static DisplayDriver* storageDisplay = nullptr;
#endif

static void storageNotice(const char* code, const char* text, const char* hint) {
#ifdef DISPLAY_CLASS
  if (storageDisplay) {
    auto& d = *storageDisplay;
    cyber::storageNotice(d, FIRMWARE_VERSION, code, text, hint);
    d.endFrame();
  }
#endif
}

[[noreturn]] static void storageHold(Fault reason) {
  const char* code = ylgr::storage::label(reason);
  storageNotice(code, "Запуск остановлен", "Проверьте память");
  for (;;) {
    Serial.printf("YLGR_STORAGE %s HOLD %s\n", FIRMWARE_VERSION, code);
    delay(5000);
  }
}

// Only a mounted, demonstrably empty volume may enter provisioning.
// Never format flash, infer a new device from a missing file, or run the
// normal loop from the recovery screen.
static bool emptyStorage() {
  size_t total = 0, used = 0;
  if (esp_spiffs_info(nullptr, &total, &used) != ESP_OK || !total || used > total)
    storageHold(Fault::Mount);
  return used == 0;
}

static void confirmFirstStart() {
  storageNotice("ПУСТАЯ ПАМЯТЬ", "Создать ключ?", "PRG 5 с и отпустить");
  Serial.printf("YLGR_STORAGE %s EMPTY\n", FIRMWARE_VERSION);
  pinMode(PIN_USER_BTN, INPUT_PULLUP);
  ylgr::storage::Consent button;
  while (!button.update(digitalRead(PIN_USER_BTN) == LOW, millis())) delay(20);
  if (!emptyStorage()) storageHold(Fault::Identity);
}
#endif

void setup() {
  wolfdiag::begin();
  Serial.begin(115200);
#if defined(ARDUINO_USB_MODE) && (ARDUINO_USB_MODE == 1) && defined(ARDUINO_USB_CDC_ON_BOOT) && (ARDUINO_USB_CDC_ON_BOOT == 1)
  Serial.setTxTimeoutMs(0);   // HWCDC не должен блокировать loop/BLE, если хост не читает порт
#endif
  // одна строка в консоль: причина сброса, номер загрузки, длина прошлого запуска, циклов Light Sleep в нём
  // prev_isr = вызовов ISR DIO1 в прошлом запуске (шторм = огромное число), d1t = тип прерывания DIO1 (1 = фронт, 4/5 = уровень)
  Serial.printf("WOLF %s rst=%s boot=%lu prev_up=%lus prev_z=%lu prev_isr=%lu d1t=%u\n", FIRMWARE_VERSION,
                wolfdiag::reasonName(wolfdiag::g_rtc.reason_now), (unsigned long)wolfdiag::g_rtc.boot_count,
                (unsigned long)wolfdiag::g_prev_uptime_s, (unsigned long)wolfdiag::g_prev_sleeps,
                (unsigned long)wolfdiag::g_prev_isr, (unsigned)wolfdiag::g_prev_dio1_type);
  board.begin();

#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.begin();
#endif

#ifdef DISPLAY_CLASS
  DisplayDriver* disp = NULL;
  if (display.begin()) {
    disp = &display;
  #if defined(ESP32) && defined(HELTEC_LORA_V4)
    storageDisplay = disp;
  #endif
    disp->startFrame();
  #ifdef ST7789
    disp->setTextSize(2);
  #endif
  #if defined(HELTEC_LORA_V4)
    {
      char l2[40];
      // zN = циклов Light Sleep в ПРОШЛОМ запуске (если сброс плохой, а z>0 — виноват сон)
      snprintf(l2, sizeof(l2), "> СБРОС: %s x%lu z%lu", wolfdiag::reasonName(wolfdiag::g_rtc.reason_now),
               (unsigned long)(wolfdiag::g_rtc.boot_count > 99 ? 99 : wolfdiag::g_rtc.boot_count),
               (unsigned long)(wolfdiag::g_prev_sleeps > 99 ? 99 : wolfdiag::g_prev_sleeps));
      cyber::boot(*disp, l2, FIRMWARE_VERSION);
    }
  #else
    disp->drawTextCentered(disp->width() / 2, 28, "Loading...");
  #endif
    disp->endFrame();
  }
#endif

#if defined(ESP32) && defined(HELTEC_LORA_V4)
  if (!ylgr::storage::mount(SPIFFS)) storageHold(Fault::Mount);
  const bool fresh = emptyStorage();
  if (fresh) {
    confirmFirstStart();
  } else {
    const Fault fault = the_mesh.prepareStorage(false);
    if (fault != Fault::None) storageHold(fault);
  }
#endif

  if (!radio_init()) { halt(); }

  fast_rng.begin(radio_driver.getRngSeed());

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  InternalFS.begin();
  #if defined(QSPIFLASH)
    if (!QSPIFlash.begin()) {
      // debug output might not be available at this point, might be too early. maybe should fall back to InternalFS here?
      MESH_DEBUG_PRINTLN("CustomLFS_QSPIFlash: failed to initialize");
    } else {
      MESH_DEBUG_PRINTLN("CustomLFS_QSPIFlash: initialized successfully");
    }
  #else
  #if defined(EXTRAFS)
      ExtraFS.begin();
  #endif
  #endif
  store.begin();
  the_mesh.begin();
#elif defined(RP2040_PLATFORM)
  LittleFS.begin();
  store.begin();
  the_mesh.begin();
#elif defined(ESP32)
  #if defined(HELTEC_LORA_V4)
    // New identities require the radio noise source, after confirmation.
    if (fresh) {
      const Fault fault = the_mesh.prepareStorage(true);
      if (fault != Fault::None) storageHold(fault);
    }
    if (store.recovered || !store.keyMirror || !store.prefsMirror) {
      const char* status = store.recovered ? "BACKUP" : "NO MIRROR";
      Serial.printf("YLGR_STORAGE %s %s\n", FIRMWARE_VERSION, status);
      storageNotice(status, store.recovered ? "Из резерва" : "Резерв неполный", "Проверьте память");
      delay(2500);
    }
  #else
    if (!SPIFFS.begin(false)) { halt(); }
  #endif
  store.begin();
  the_mesh.begin();
  #if defined(HELTEC_LORA_V4)
  if (!store.recovered)
  #endif
  {
    wolfdiag::persist();
    wolfdiag::logBoot(board.isExternalPowered());
  }
#else
  #error "need to define filesystem"
#endif

#ifdef BLE_PIN_CODE // 123456 by default
  if (the_mesh.getNodePrefs()->ble_pin == 0) {
#ifdef DISPLAY_CLASS
    if (disp != NULL && BLE_PIN_CODE == 123456) {
      StdRNG rng;
      the_mesh.setBLEPin(rng.nextInt(100000, 999999)); // random pin each session
    } else {
      the_mesh.setBLEPin(BLE_PIN_CODE); // otherwise static pin
    }
#else
    the_mesh.setBLEPin(BLE_PIN_CODE); // otherwise static pin
#endif
  } else {
    the_mesh.setBLEPin(the_mesh.getNodePrefs()->ble_pin);
  }
#else
  the_mesh.setBLEPin(0);
#endif

// add bluetooth interface
#if defined(BLE_PIN_CODE)
  bluetooth_interface.begin(BLE_NAME_PREFIX, the_mesh.getNodePrefs()->node_name, the_mesh.getBLEPin());
  interface_manager.addInterface(InterfaceType::Bluetooth, &bluetooth_interface);
#endif

// add wifi interface
#ifdef ENABLE_WIFI_INTERFACE
  // use wifi ssid and password from prefs if ssid is not empty, otherwise use the build flag defaults
  if (the_mesh.getNodePrefs()->wifi_ssid[0]) {
    strcpy(wifi_ssid, the_mesh.getNodePrefs()->wifi_ssid);
    strcpy(wifi_pwd, the_mesh.getNodePrefs()->wifi_pwd);
  }
  // only start wifi if enabled and ssid is not empty
  wifi_enabled = the_mesh.getNodePrefs()->wifi_enabled;
  if (wifi_enabled && wifi_ssid[0]) {
#if defined(ESP32)
    board.setInhibitSleep(true);   // prevent sleep when WiFi is active
    WiFi.setAutoReconnect(true);

    WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info){
        if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
            WIFI_DEBUG_PRINTLN("WiFi disconnected (reason=%s). Flagging for reconnect...",
              WiFi.disconnectReasonName((wifi_err_reason_t)info.wifi_sta_disconnected.reason));
            wifi_needs_reconnect = true;
        } else if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
            WIFI_DEBUG_PRINTLN("WiFi connected successfully!");
            wifi_needs_reconnect = false;
        }
    });
#endif

    WIFI_DEBUG_PRINTLN("connecting to %s", wifi_ssid);

#if defined(RP2040_PLATFORM)
    // the join itself blocks inside the core (CYW43::begin busy-waits for the
    // association), so every attempt stalls the mesh loop. beginNoBlock() only skips the
    // extra DHCP wait. Give the first connect a full window, then bound the retries below.
    WiFi.beginNoBlock(wifi_ssid, wifi_pwd);
    last_wifi_reconnect_attempt = millis();   // let DHCP finish before the poll can retry
#else
    WiFi.begin(wifi_ssid, wifi_pwd);
#endif
    wifi_interface.begin(TCP_PORT);
    interface_manager.addInterface(InterfaceType::WiFi, &wifi_interface);
  } else {
    WIFI_DEBUG_PRINTLN("wifi disabled");
#if defined(ESP32)
    WiFi.mode(WIFI_OFF); // Completely power down Wi-Fi RF & MAC clocks when unused
#endif
  }
#endif

// NOTE: ESP-IDF dynamic frequency scaling is NOT available here: CONFIG_PM_ENABLE is off in the Arduino-ESP32 2.0.x SDK
// (esp_pm_configure() would just return an error). The CPU stays at ESP32_CPU_FREQ; savings come from Light Sleep below.

// add usb interface
#if defined(ENABLE_USB_INTERFACE)
  usb_serial_interface.begin(Serial);
  interface_manager.addInterface(InterfaceType::USB, &usb_serial_interface);
#endif

// add ethernet interface
#if defined(ETHERNET_ENABLED)
  ethernet_interface.begin();
  interface_manager.addInterface(InterfaceType::Ethernet, &ethernet_interface);
#endif

// add hardware serial interface
#if defined(SERIAL_RX)
  companion_serial.setPins(SERIAL_RX, SERIAL_TX);
  companion_serial.begin(115200);
  hardware_serial_interface.begin(companion_serial);
  interface_manager.addInterface(InterfaceType::HardwareSerial, &hardware_serial_interface);
#endif

  the_mesh.startInterface(interface_manager);
  sensors.begin();

#if ENV_INCLUDE_GPS == 1
  the_mesh.applyGpsPrefs();
#endif

#ifdef DISPLAY_CLASS
  ui_task.begin(disp, &sensors, the_mesh.getNodePrefs());  // still want to pass this in as dependency, as prefs might be moved
  the_mesh.setListener(&ui_task);
#endif

  board.onBootComplete();
}

void loop() {
  wolfdiag::tick(millis());
#if defined(ESP32) && defined(HELTEC_LORA_V4)
  {
    static uint32_t last_snap = 0;
    uint32_t now_ms = millis();
    if (now_ms - last_snap >= 2000UL) {   // диагностика: не ушёл ли тип прерывания DIO1 в LEVEL
      last_snap = now_ms;
      wolfdiag::g_rtc.dio1_type = (uint8_t)GPIO.pin[P_LORA_DIO_1].int_type;
    }
  }
#endif
  the_mesh.loop();
  interface_manager.loop();
  sensors.loop();
#ifdef DISPLAY_CLASS
  ui_task.loop();
#endif
  rtc_clock.tick();
  board.loop();
#if defined(HELTEC_LORA_V4) && defined(BLE_PIN_CODE) && !defined(ENABLE_USB_INTERFACE) && defined(DISPLAY_CLASS)
  // A late USB reader can observe the running pager without resetting it.
  static ylgr::UsbReady usb_ready;
  usb_ready.tick(millis(), board, Serial, [] {
    return ylgr::UsbStatus{FIRMWARE_VERSION, ui_task.hasDisplay(), ui_task.isBluetoothEnabled(),
                           board.txPaMode(), the_mesh.getNodePrefs()->tx_power_dbm, the_mesh.txPowerResult()};
  });
#endif
#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.loop();
#endif

#if defined(ESP32) && defined(CONFIG_IDF_TARGET_ESP32S3) && defined(HELTEC_LORA_V4) && defined(DISPLAY_CLASS)
  // Button edge/stuck tracking for the Light Sleep wake logic: wake only on the falling edge,
  // and treat a button held LOW for >3 s as stuck (ignored by wake and by gpio wakeup arming).
  static bool btn_prev_low = false;
  static uint32_t btn_low_since = 0;
  bool btn_fell = false;
  bool btn_stuck = false;
  {
    bool low = gpio_get_level((gpio_num_t)PIN_USER_BTN) == LOW;
    if (low && !btn_prev_low) { btn_fell = true; btn_low_since = millis(); }
    btn_stuck = low && (millis() - btn_low_since) > 3000UL;
    btn_prev_low = low;
  }
#endif

  if (!the_mesh.hasPendingWork()) {
#if defined(NRF52_PLATFORM)
    board.sleep(0); // nrf ignores seconds param, sleeps whenever possible
#elif defined(ESP32) && defined(CONFIG_IDF_TARGET_ESP32S3) && defined(HELTEC_LORA_V4) && defined(DISPLAY_CLASS)
    // True ESP32-S3 Hardware Light Sleep (~0.8 mA MCU, ~7-9 mA total = 4-5 days battery!)
    // Only engages on battery when OLED is OFF, BLE is OFF/auto-slept, and LoRa is idle RX.
    if (!board.isExternalPowered() && !board.isSleepInhibited() &&
        millis() > 15000UL &&
        !ui_task.isDisplayOn() &&
        !ui_task.isBluetoothEnabled() &&
        radio_driver.isInRecvMode() &&
        !radio_driver.isReceiving()) {
      // КРИТИЧНО (как в upstream ESP32Board::sleep): проверяем уровни пинов и держим всё окно сна
      // внутри критической секции, чтобы LEVEL-прерывание DIO1 не вызвало шторм ISR -> INT_WDT.
      portENTER_CRITICAL(&wolfSleepMux);
      if (gpio_get_level((gpio_num_t)P_LORA_DIO_1) == HIGH ||
          (!btn_stuck && gpio_get_level((gpio_num_t)PIN_USER_BTN) == LOW)) {
        portEXIT_CRITICAL(&wolfSleepMux);
        if (!btn_stuck && gpio_get_level((gpio_num_t)PIN_USER_BTN) == LOW) {
          if (btn_fell) ui_task.onWakeFromLightSleepButton();   // only on the press edge, not while held
          else delay(4);                                        // held button: do not busy-loop
        }
      } else {
        esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
        esp_sleep_pd_config(ESP_PD_DOMAIN_VDDSDIO, ESP_PD_OPTION_ON);
        gpio_wakeup_enable((gpio_num_t)P_LORA_DIO_1, GPIO_INTR_HIGH_LEVEL);
        if (!btn_stuck) gpio_wakeup_enable((gpio_num_t)PIN_USER_BTN, GPIO_INTR_LOW_LEVEL);
        esp_sleep_enable_gpio_wakeup();
        esp_sleep_enable_timer_wakeup(4500000ULL);  // 4.5s max sleep chunk
        esp_light_sleep_start();
        gpio_wakeup_disable((gpio_num_t)P_LORA_DIO_1);
        gpio_wakeup_disable((gpio_num_t)PIN_USER_BTN);
        gpio_set_intr_type((gpio_num_t)P_LORA_DIO_1, GPIO_INTR_POSEDGE);
        portEXIT_CRITICAL(&wolfSleepMux);
        wolfdiag::noteSleep();
        if (digitalRead(P_LORA_DIO_1) == HIGH) {
          radio_driver.notifyWakeupIRQ();           // Zero-loss LoRa RX wakeup
        }
        if (!btn_stuck && !btn_prev_low && digitalRead(PIN_USER_BTN) == LOW) {
          ui_task.onWakeFromLightSleepButton();     // Instant screen wake on first button press
          btn_prev_low = true;                      // already handled: the next loop() must not see a new edge
          btn_low_since = millis();
        }
      }
    } else {
      delay(4);
    }
#elif defined(ESP32)
    // Yield CPU to FreeRTOS IDLE (WAITI clock-gating + DFS drop to 20 MHz)
    delay(4);
#endif
  }

#ifdef ENABLE_WIFI_INTERFACE
  if (wifi_enabled) {
    // RP2040 has no WiFi event callbacks, so poll the link state instead
  #if defined(RP2040_PLATFORM)
      wifi_needs_reconnect = (WiFi.status() != WL_CONNECTED);
      if (wifi_was_connected == wifi_needs_reconnect) {   // link state changed
        wifi_was_connected = !wifi_needs_reconnect;
        if (wifi_was_connected) {
          WIFI_DEBUG_PRINTLN("connected, listening on %s:%d", WiFi.localIP().toString().c_str(), TCP_PORT);
        } else {
          WIFI_DEBUG_PRINTLN("link lost");
        }
      }
  #endif

    // Safely attempt to reconnect if flagged. On RP2040 each attempt blocks the mesh loop
    // for up to WIFI_RETRY_TIMEOUT, so retry less often and cap how long a join may stall.
    if (wifi_needs_reconnect && (millis() - last_wifi_reconnect_attempt > WIFI_RETRY_INTERVAL)) {
      WIFI_DEBUG_PRINTLN("Attempting manual WiFi reconnect to %s (status %d)...", wifi_ssid, WiFi.status());
    #if defined(RP2040_PLATFORM)
        WiFi.setTimeout(WIFI_RETRY_TIMEOUT);
        WiFi.beginNoBlock(wifi_ssid, wifi_pwd);   // no reconnect() on this platform
    #else
        WiFi.disconnect();
        WiFi.reconnect();
    #endif
      last_wifi_reconnect_attempt = millis();
    }
  }
#endif
}
