#include <Arduino.h>   // needed for PlatformIO
#include <Mesh.h>
#ifdef ESP32
  #include <esp_bt.h>
  #include <esp_task_wdt.h>
#endif

#include "MyMesh.h"
#include <helpers/ArchiveStorage.h>
#include <helpers/YlgrCommand.h>
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  #include <helpers/HubStorage.h>
#endif
#if defined(YLGR_DEVICE_TLS) && YLGR_DEVICE_TLS
  #include <helpers/web/DeviceTls.h>
#endif

#ifdef DISPLAY_CLASS
  #include "UITask.h"
  static UITask ui_task(display);
#endif

StdRNG fast_rng;
SimpleMeshTables tables;
ArchiveStorage archive;

MyMesh the_mesh(board, radio_driver, *new ArduinoMillis(), fast_rng, rtc_clock, tables);

void halt() {
  while (1) ;
}

static YlgrCommand::SerialLine command;

// For power saving
unsigned long POWERSAVING_FIRSTSLEEP_SECS = 120; // The first sleep (if enabled) from boot

#if defined(PIN_USER_BTN) && defined(_SEEED_SENSECAP_SOLAR_H_)
static unsigned long userBtnDownAt = 0;
#define USER_BTN_HOLD_OFF_MILLIS 1500
#endif

#if !defined(DISPLAY_CLASS) && defined(PIN_USER_BTN) && !defined(_SEEED_SENSECAP_SOLAR_H_)
namespace {
struct HeadlessBtnState {
  int prev_btn = HIGH;
  unsigned long btn_down_ms = 0;
  bool long_fired = false;
} g_headless_btn;

// Completely dark (zero LED blinks!) headless PRG button handler
void updateHeadlessRepeaterButton() {
  const unsigned long now = millis();
  if (now <= 5000UL) return;
  int btn = digitalRead(PIN_USER_BTN);
  if (btn == LOW && g_headless_btn.prev_btn == HIGH) {
    g_headless_btn.btn_down_ms = now;
    g_headless_btn.long_fired = false;
  } else if (btn == LOW && g_headless_btn.btn_down_ms != 0 && !g_headless_btn.long_fired) {
    if (now - g_headless_btn.btn_down_ms >= 1500UL) {
      g_headless_btn.long_fired = true;
      the_mesh.sendSelfAdvertisement(200, true);
    }
  } else if (btn == HIGH && g_headless_btn.prev_btn == LOW && g_headless_btn.btn_down_ms != 0) {
    unsigned long held = now - g_headless_btn.btn_down_ms;
    g_headless_btn.btn_down_ms = 0;
    if (!g_headless_btn.long_fired && held >= 40UL) {
      the_mesh.forceWifiReconnect();
    }
  }
  g_headless_btn.prev_btn = btn;
}
}  // namespace
#endif

void setup() {
#ifdef ESP32
  // Repeater does not use Bluetooth: release ~60 KB of internal BT controller RAM for Web/TLS/MQTT
  esp_bt_mem_release(ESP_BT_MODE_BTDM);
#endif
  Serial.begin(115200);
  delay(1000);

#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  if (!HubStorage::mount(SPIFFS)) HubStorage::hold("SPIFFS");
  FILESYSTEM* fs = &SPIFFS;
  const bool firstSetup = HubStorage::prepare(*fs, the_mesh.self_id);
#endif
#if defined(YLGR_DEVICE_TLS) && YLGR_DEVICE_TLS
  ylgr_tls::begin();  // sample hardware entropy before ADC or Wi-Fi initialization
#endif
  board.begin();
  archive.begin();

#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  // give some extra time for serial to settle so
  // boot debug messages can be seen on terminal
  delay(5000);
#endif

#ifdef DISPLAY_CLASS
  if (display.begin()) {
    display.startFrame();
    display.setCursor(0, 0);
    display.print("Please wait...");
    display.endFrame();
  }
#endif

  if (!radio_init()) {
    MESH_DEBUG_PRINTLN("Radio init failed!");
    halt();
  }

  fast_rng.begin(radio_driver.getRngSeed());

#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  if (firstSetup) {
    for (unsigned attempt = 0; attempt < 10; ++attempt) {
      the_mesh.self_id = radio_new_identity();
      if (the_mesh.self_id.pub_key[0] != 0 && the_mesh.self_id.pub_key[0] != 255) break;
    }
    if (the_mesh.self_id.pub_key[0] == 0 || the_mesh.self_id.pub_key[0] == 255 ||
        !HubStorage::create(*fs, the_mesh.self_id)) HubStorage::hold("INIT");
  }
#else
  FILESYSTEM* fs;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  InternalFS.begin();
  fs = &InternalFS;
  IdentityStore store(InternalFS, "");
#elif defined(ESP32)
  if (!SPIFFS.begin(false)) halt();
  fs = &SPIFFS;
  IdentityStore store(SPIFFS, "/identity");
#elif defined(RP2040_PLATFORM)
  LittleFS.begin();
  fs = &LittleFS;
  IdentityStore store(LittleFS, "/identity");
  store.begin();
#else
  #error "need to define filesystem"
#endif
  if (!store.load("_main", the_mesh.self_id)) {
    MESH_DEBUG_PRINTLN("Generating new keypair");
    the_mesh.self_id = radio_new_identity();   // create new random identity
    int count = 0;
    while (count < 10 && (the_mesh.self_id.pub_key[0] == 0x00 || the_mesh.self_id.pub_key[0] == 0xFF)) {  // reserved id hashes
      the_mesh.self_id = radio_new_identity(); count++;
    }
    store.save("_main", the_mesh.self_id);
  }

#endif
  Serial.print("Repeater ID: ");
  mesh::Utils::printHex(Serial, the_mesh.self_id.pub_key, PUB_KEY_SIZE); Serial.println();
#if defined(LORA_RF_KILL) && LORA_RF_KILL
  Serial.println("[RF-SAFE] LORA_RF_KILL=1 active: KCT8103L VFEM=0V & SX1262 TX locked OFF (antenna-less Wi-Fi test mode)");
#endif

  sensors.begin();

  the_mesh.begin(fs, &archive);

#ifdef DISPLAY_CLASS
  ui_task.begin(the_mesh.getNodePrefs(), FIRMWARE_BUILD_DATE, FIRMWARE_VERSION);
#elif defined(PIN_USER_BTN)
  pinMode(PIN_USER_BTN, INPUT_PULLUP);
#endif

  // send out initial zero hop Advertisement to the mesh
#if ENABLE_ADVERT_ON_BOOT == 1 && !(defined(LORA_RF_KILL) && LORA_RF_KILL)
  the_mesh.sendSelfAdvertisement(16000, false);
#endif

  board.onBootComplete();
#ifdef ESP32
  // 30-second hardware Task Watchdog: auto-recovers from any Wi-Fi/TCP/TLS hard lockup
  esp_task_wdt_init(30, true);
  esp_task_wdt_add(NULL);
#endif
}

void loop() {
#ifdef ESP32
  esp_task_wdt_reset();
#endif
#if defined(TBEAM_1W)
  board.updateFanControl();
#endif

  // Limit work per loop even if a terminal sends a long unterminated line.
  for (size_t i = 0; i < sizeof(command.data) && Serial.available(); ++i) {
    int input = Serial.read();
    if (input < 0) break;
    char c = static_cast<char>(input);
#if !defined(YLGR_DEVICE_TLS) || !YLGR_DEVICE_TLS
    if (c != '\n' && c != 0) Serial.print(c);
#endif
    const auto status = command.push(c);
    if (status == YlgrCommand::SerialLine::Pending) continue;

    Serial.print('\n');
    if (status == YlgrCommand::SerialLine::Rejected) {
      Serial.println("  -> Error, invalid or too long command");
      break;
    }
    char reply[160] = {};
    the_mesh.handleCommand(0, command.data, reply);  // no sender timestamp via serial
    if (reply[0]) {
      Serial.print("  -> "); Serial.println(reply);
    }

    break;
  }

#if defined(PIN_USER_BTN) && defined(_SEEED_SENSECAP_SOLAR_H_)
  // Hold the user button to power off the SenseCAP Solar repeater.
  int btnState = digitalRead(PIN_USER_BTN);
  if (btnState == LOW) {
    if (userBtnDownAt == 0) {
      userBtnDownAt = millis();
    } else if ((unsigned long)(millis() - userBtnDownAt) >= USER_BTN_HOLD_OFF_MILLIS) {
      Serial.println("Powering off...");
      board.powerOff();  // does not return
    }
  } else {
    userBtnDownAt = 0;
  }
#endif

  the_mesh.loop();
  sensors.loop();
#ifdef DISPLAY_CLASS
  ui_task.loop();
#elif defined(PIN_USER_BTN) && !defined(_SEEED_SENSECAP_SOLAR_H_)
  updateHeadlessRepeaterButton();
#endif
  rtc_clock.tick();

  if (the_mesh.getNodePrefs()->powersaving_enabled && !the_mesh.hasPendingWork()) {
#if defined(NRF52_PLATFORM)
    board.sleep(0); // nrf ignores seconds param, sleeps whenever possible
#else
    if (the_mesh.millisHasNowPassed(POWERSAVING_FIRSTSLEEP_SECS * 1000)) { // To check if it is time to sleep
      board.sleep(30); // Sleep. Wake up after a while or when receiving a LoRa packet
    }
#endif
  }
}
