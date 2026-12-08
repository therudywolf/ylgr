#ifdef DISPLAY_CLASS
#include "UITask.h"
#include "MyMesh.h"
#include <Arduino.h>
#if defined(ESP_PLATFORM)
#include <WiFi.h>
#endif
#include <helpers/CommonCLI.h>

extern MyMesh the_mesh;

#ifndef USER_BTN_PRESSED
#define USER_BTN_PRESSED LOW
#endif

#define AUTO_OFF_MILLIS      20000  // 20 seconds
#define BOOT_SCREEN_MILLIS   4000   // 4 seconds

// 'meshcore', 128x13px
static const uint8_t meshcore_logo [] PROGMEM = {
    0x3c, 0x01, 0xe3, 0xff, 0xc7, 0xff, 0x8f, 0x03, 0x87, 0xfe, 0x1f, 0xfe, 0x1f, 0xfe, 0x1f, 0xfe, 
    0x3c, 0x03, 0xe3, 0xff, 0xc7, 0xff, 0x8e, 0x03, 0x8f, 0xfe, 0x3f, 0xfe, 0x1f, 0xff, 0x1f, 0xfe, 
    0x3e, 0x03, 0xc3, 0xff, 0x8f, 0xff, 0x0e, 0x07, 0x8f, 0xfe, 0x7f, 0xfe, 0x1f, 0xff, 0x1f, 0xfc, 
    0x3e, 0x07, 0xc7, 0x80, 0x0e, 0x00, 0x0e, 0x07, 0x9e, 0x00, 0x78, 0x0e, 0x3c, 0x0f, 0x1c, 0x00, 
    0x3e, 0x0f, 0xc7, 0x80, 0x1e, 0x00, 0x0e, 0x07, 0x1e, 0x00, 0x70, 0x0e, 0x38, 0x0f, 0x3c, 0x00, 
    0x7f, 0x0f, 0xc7, 0xfe, 0x1f, 0xfc, 0x1f, 0xff, 0x1c, 0x00, 0x70, 0x0e, 0x38, 0x0e, 0x3f, 0xf8, 
    0x7f, 0x1f, 0xc7, 0xfe, 0x0f, 0xff, 0x1f, 0xff, 0x1c, 0x00, 0xf0, 0x0e, 0x38, 0x0e, 0x3f, 0xf8, 
    0x7f, 0x3f, 0xc7, 0xfe, 0x0f, 0xff, 0x1f, 0xff, 0x1c, 0x00, 0xf0, 0x1e, 0x3f, 0xfe, 0x3f, 0xf0, 
    0x77, 0x3b, 0x87, 0x00, 0x00, 0x07, 0x1c, 0x0f, 0x3c, 0x00, 0xe0, 0x1c, 0x7f, 0xfc, 0x38, 0x00, 
    0x77, 0xfb, 0x8f, 0x00, 0x00, 0x07, 0x1c, 0x0f, 0x3c, 0x00, 0xe0, 0x1c, 0x7f, 0xf8, 0x38, 0x00, 
    0x73, 0xf3, 0x8f, 0xff, 0x0f, 0xff, 0x1c, 0x0e, 0x3f, 0xf8, 0xff, 0xfc, 0x70, 0x78, 0x7f, 0xf8, 
    0xe3, 0xe3, 0x8f, 0xff, 0x1f, 0xfe, 0x3c, 0x0e, 0x3f, 0xf8, 0xff, 0xfc, 0x70, 0x3c, 0x7f, 0xf8, 
    0xe3, 0xe3, 0x8f, 0xff, 0x1f, 0xfc, 0x3c, 0x0e, 0x1f, 0xf8, 0xff, 0xf8, 0x70, 0x3c, 0x7f, 0xf8, 
};

void UITask::begin(NodePrefs* node_prefs, const char* build_date, const char* firmware_version) {
  _prevBtnState = HIGH;
  _auto_off = millis() + AUTO_OFF_MILLIS;
  _node_prefs = node_prefs;
  _display->turnOn();

  (void)build_date;
  snprintf(_version_info, sizeof(_version_info), "%s", firmware_version ? firmware_version : "wolf1");
}

void UITask::renderCurrScreen() {
  char tmp[80];
  if (millis() < BOOT_SCREEN_MILLIS) {
    _display->setColor(DisplayDriver::BLUE);
    int logoWidth = 128;
    _display->drawXbm((_display->width() - logoWidth) / 2, 3, meshcore_logo, logoWidth, 13);

    const char* subtitle = "Ylgr by RudyWolf";
    _display->setColor(DisplayDriver::LIGHT);
    _display->setTextSize(1);
    uint16_t subWidth = _display->getTextWidth(subtitle);
    _display->setCursor((_display->width() - subWidth) / 2, 23);
    _display->print(subtitle);

    const char* ver = _version_info;
    uint16_t verWidth = _display->getTextWidth(ver);
    _display->setCursor((_display->width() - verWidth) / 2, 36);
    _display->print(ver);

    const char* node_type = "< MOW 869.618 >";
    uint16_t typeWidth = _display->getTextWidth(node_type);
    _display->setCursor((_display->width() - typeWidth) / 2, 50);
    _display->print(node_type);
  } else {
    // Line 1: Node Name + divider
    _display->setCursor(0, 0);
    _display->setTextSize(1);
    _display->setColor(DisplayDriver::GREEN);
    _display->print(_node_prefs->node_name);
    _display->fillRect(0, 9, 128, 1);

    // Line 2: Radio params + TX + CAD
    _display->setCursor(0, 12);
    _display->setColor(DisplayDriver::YELLOW);
    snprintf(tmp, sizeof(tmp), "%.3f SF%u TX%d%s",
             _node_prefs->freq,
             (unsigned)_node_prefs->sf,
             (int)_node_prefs->tx_power_dbm,
             _node_prefs->cad_enabled ? " CAD" : "");
    _display->print(tmp);

    // Line 3: Live packet stats + Noise Floor
    _display->setCursor(0, 22);
    snprintf(tmp, sizeof(tmp), "RX:%lu TX:%lu NF:%d",
             (unsigned long)radio_driver.getPacketsRecv(),
             (unsigned long)radio_driver.getPacketsSent(),
             the_mesh.getNoiseFloorDbm());
    _display->print(tmp);

    // Line 4 & 5: Wi-Fi IP + RSSI + MQTT status
#if defined(ESP_PLATFORM)
    bool wifi_on = (WiFi.getMode() != WIFI_OFF);
    bool wifi_up = wifi_on && (WiFi.status() == WL_CONNECTED);
    _display->setCursor(0, 33);
    if (wifi_up) {
      IPAddress ip = WiFi.localIP();
      snprintf(tmp, sizeof(tmp), "IP:%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    } else if (!wifi_on) {
      snprintf(tmp, sizeof(tmp), "WiFi: тихий сон (LNA)");
    } else {
      snprintf(tmp, sizeof(tmp), "WiFi: поиск сети...");
    }
    _display->print(tmp);

    _display->setCursor(0, 43);
    const char* mqtt_str = the_mesh.isMqttConnected() ? "OK" : (the_mesh.isMqttActive() ? ".." : "off");
    if (wifi_up) {
      snprintf(tmp, sizeof(tmp), "WiFi:%ddBm MQTT:%s", (int)WiFi.RSSI(), mqtt_str);
    } else {
      snprintf(tmp, sizeof(tmp), "LNA:%s MQTT:%s",
               _node_prefs->radio_fem_rxgain ? "ON" : "off",
               mqtt_str);
    }
    _display->print(tmp);
#endif

    // Line 6: Uptime + Voltage
    _display->setCursor(0, 54);
    uint32_t up = the_mesh.getUptimeSecs();
    uint32_t hrs = up / 3600;
    uint32_t mins = (up % 3600) / 60;
    float vbat = the_mesh.getDisplayBatteryMv() / 1000.0f;
    snprintf(tmp, sizeof(tmp), "Up:%luh%02lum  %.2fV", (unsigned long)hrs, (unsigned long)mins, vbat);
    _display->print(tmp);
  }
}

void UITask::loop() {
#ifdef PIN_USER_BTN
  if (millis() >= _next_read) {
    int btnState = digitalRead(PIN_USER_BTN);
    if (btnState != _prevBtnState) {
      if (btnState == USER_BTN_PRESSED) {
        if (!_display->isOn()) {
          _display->turnOn();
        }
        _auto_off = millis() + AUTO_OFF_MILLIS;
        _next_refresh = 0;  // redraw immediately on button press
      }
      _prevBtnState = btnState;
    }
    _next_read = millis() + 100;
  }
#endif

  if (_display->isOn()) {
    if (millis() >= _next_refresh) {
      _display->startFrame();
      renderCurrScreen();
      _display->endFrame();

      _next_refresh = millis() + 1000;
    }
    if (millis() > _auto_off) {
      _display->turnOff();
    }
  }
}
#endif
