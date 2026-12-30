#pragma once

#include <MeshCore.h>
#include <helpers/ui/DisplayDriver.h>
#include <helpers/ui/UIScreen.h>
#include <helpers/SensorManager.h>
#include <helpers/MultiSerialInterface.h>
#include <Arduino.h>
#include <helpers/sensors/LPPDataHelpers.h>

#ifndef LED_STATE_ON
  #define LED_STATE_ON 1
#endif

#ifdef PIN_BUZZER
  #include <helpers/ui/buzzer.h>
#endif
#ifdef PIN_VIBRATION
  #include <helpers/ui/GenericVibration.h>
#endif

#include "../AbstractUITask.h"
#include "../NodePrefs.h"

#ifdef UI_NO_DISCOVER_SCREEN
  #error "UI_NO_DISCOVER_SCREEN is obsolete - use -D UI_DISCOVER_SCREEN=0 instead"
#endif

#ifndef UI_DISCOVER_SCREEN
  #define UI_DISCOVER_SCREEN  1
#endif

#if UI_DISCOVER_SCREEN
  #ifdef UI_RECENT_LIST_SIZE
    #define DISCOVERED_NODES_TABLE_SIZE UI_RECENT_LIST_SIZE
  #else
    #define DISCOVERED_NODES_TABLE_SIZE 4
  #endif

struct DiscoveredNode {
  float snr_in;
  float snr_out;
  uint8_t pubkey_prefix[9];
  uint8_t type;
  char name[32];
};
#endif

class UITask : public AbstractUITask {
  DisplayDriver* _display;
  SensorManager* _sensors;
#ifdef PIN_BUZZER
  genericBuzzer buzzer;
#endif
#ifdef PIN_VIBRATION
  GenericVibration vibration;
#endif
  unsigned long _next_refresh, _auto_off;
  NodePrefs* _node_prefs;
  char _alert[80];
  unsigned long _alert_expiry = 0;
  bool _sosAlert = false, _inputOverlay = false;
  void incomingNotice(const char* label, bool mention);
  int _msgcount;
  int _dm_unread = 0;
  int _tag_unread = 0;
  unsigned long ui_started_at, next_batt_chck;
  unsigned long last_ble_activity_ms = 0;
  bool ble_auto_slept = false;
  bool ble_win_open = false;                              // BLE advertising window after auto-sleep (see UITask::loop)
  unsigned long ble_win_next_ms = 0, ble_win_until_ms = 0;
  int next_backlight_btn_check = 0;
  bool _rescueOpen = true;
#ifdef PIN_STATUS_LED
  int led_state = 0;
  int next_led_change = 0;
  int last_led_increment = 0;
#endif

#ifdef PIN_USER_BTN_ANA
  unsigned long _analogue_pin_read_millis = millis();
#endif

  UIScreen* splash;
  UIScreen* home = nullptr;
  UIScreen* msg_preview;
  UIScreen* curr;

  void userLedHandler();
  void updateDayNightContrast();
  void wakeBleIfAutoSlept();

  // Button action handlers
  char checkDisplayOn(char c);
  char handleLongPress(char c);
  char handleDoubleClick(char c);
  char handleTripleClick(char c);

  void setCurrScreen(UIScreen* c);

public:

  UITask(mesh::MainBoard* board, MultiSerialInterface* serial) : AbstractUITask(board, serial), _display(NULL), _sensors(NULL) {
    next_batt_chck = _next_refresh = 0;
    ui_started_at = 0;
    curr = NULL;
  }
  void begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs);

  void gotoHomeScreen() { setCurrScreen(home); }
  void showAlert(const char* text, int duration_millis);
  int  getMsgCount() const { return _msgcount; }
  int  getPersonalUnread() const { return _dm_unread + _tag_unread; }
  int  getDmUnread() const { return _dm_unread; }
  int  getTagUnread() const { return _tag_unread; }
  void setPersonalUnread(int dm, int tags) { _dm_unread = dm; _tag_unread = tags; }
  bool messageVisible() const { return !_alert_expiry || (int32_t)(_alert_expiry - millis()) <= 0; }
  bool isLedAllowedNow() const;
  bool hasDisplay() const { return _display != NULL; }
  NodePrefs* prefs() const { return _node_prefs; }
  bool isDisplayOn() const { return _display != NULL && _display->isOn(); }
  void onWakeFromLightSleepButton();
  void manualBleToggle();
  void setProfileBle(bool enabled);
  bool phoneLinked() const { return _interfaceManager->isBluetoothConnected(); }
  const char* bleLabel() const {
    if (phoneLinked()) return "СВЯЗЬ";
    if (ble_win_open) return "ОКНО";
    if (isBluetoothEnabled()) return "ПОИСК";
    return ble_auto_slept ? "СОН" : "ВЫКЛ";
  }
  bool isButtonPressed() const;

  bool isBuzzerQuiet() { 
#ifdef PIN_BUZZER
    return buzzer.isQuiet();
#else
    return true;
#endif
  }

  void toggleBuzzer();
  bool getGPSState();
  void toggleGPS();

  // MyMesh::Listener
  void onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) override;
  void onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) override;
  void onQueueSizeChanged(int offline_queue_size) override;
  void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) override;
  void onProbePath(const ContactInfo &contact, uint32_t tag) override;
  void onControlDataRecv(const mesh::Packet* pkt) override;
  bool consumeHubCli(const ContactInfo& from, const char* text) override;
  void onACKRecv(uint32_t ack_crc) override;
  void onSosStatus(uint8_t acked, uint8_t total, bool done) override;
  void onTraceRecv(mesh::Packet *pkt, uint32_t tag, uint32_t auth_code, uint8_t flags,
                   const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) override;
  bool onUnhandledResponse(const ContactInfo &from, uint32_t tag, const uint8_t* data, uint8_t len) override;

  // from AbstractUITask
  void notify(UIEventType t = UIEventType::none) override;
  void loop() override;

  void shutdown(bool restart = false);
};
