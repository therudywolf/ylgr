#include "HeltecV4Board.h"
#include <helpers/YlgrPa.h>

void HeltecV4Board::begin() {
  ESP32Board::begin();

  pinMode(PIN_ADC_CTRL, OUTPUT);
  digitalWrite(PIN_ADC_CTRL, LOW); // Initially inactive

#ifdef PIN_GPS_EN
  pinMode(PIN_GPS_EN, OUTPUT);
  digitalWrite(PIN_GPS_EN, !PIN_GPS_EN_ACTIVE); // Ensure GPS LDO stays OFF until claimed
#endif

  loRaFEMControl.init();

  periph_power.begin();
  esp_reset_reason_t reason = esp_reset_reason();
  if (reason == ESP_RST_DEEPSLEEP) {
    long wakeup_source = esp_sleep_get_ext1_wakeup_status();
    if (wakeup_source & (1 << P_LORA_DIO_1)) {  // received a LoRa packet (while in deep sleep)
      startup_reason = BD_STARTUP_RX_PACKET;
    }

    rtc_gpio_hold_dis((gpio_num_t)P_LORA_NSS);
    rtc_gpio_deinit((gpio_num_t)P_LORA_DIO_1);
  }
}

void HeltecV4Board::onBeforeTransmit(void) {
  digitalWrite(P_LORA_TX_LED, HIGH);   // turn TX LED on
  loRaFEMControl.setTxModeEnable();
}

void HeltecV4Board::onAfterTransmit(void) {
  digitalWrite(P_LORA_TX_LED, LOW);   // turn TX LED off
  loRaFEMControl.setTempTxBoost(false); // The next packet chooses its own boost.
  loRaFEMControl.setRxModeEnable();
}

bool HeltecV4Board::isExternalPowered() {
#if defined(ARDUINO_USB_MODE) && (ARDUINO_USB_MODE == 1) && defined(ARDUINO_USB_CDC_ON_BOOT) && (ARDUINO_USB_CDC_ON_BOOT == 1)
  return HWCDC::isPlugged();
#else
  return false;
#endif
}

void HeltecV4Board::powerOff() {
  // Shut down FEM + LDO rail completely
  loRaFEMControl.setSleepModeEnable();
  digitalWrite(P_LORA_PA_POWER, LOW);
  rtc_gpio_hold_en((gpio_num_t)P_LORA_PA_POWER);

  // Cut Vext peripheral rail (HIGH = P-MOSFET OFF)
  digitalWrite(PIN_VEXT_EN, !PIN_VEXT_EN_ACTIVE);

  ESP32Board::powerOff();
}

uint16_t HeltecV4Board::getBattMilliVolts()  {
  analogReadResolution(10);
  digitalWrite(PIN_ADC_CTRL, HIGH);
  delay(5);
  uint32_t raw = 0;
  for (int i = 0; i < 8; i++) {
    raw += analogRead(PIN_VBAT_READ);
  }
  raw = raw / 8;

  digitalWrite(PIN_ADC_CTRL, LOW);

  return (adc_mult * (3.3 / 1024.0) * raw) * 1000;
}

const char* HeltecV4Board::getManufacturerName() const {
#ifdef HELTEC_LORA_V4_TFT
  return loRaFEMControl.getFEMType() == KCT8103L_PA ? "Heltec V4.3 TFT" : "Heltec V4 TFT";
#else
  return loRaFEMControl.getFEMType() == KCT8103L_PA ? "Heltec V4.3 OLED" : "Heltec V4 OLED";
#endif
}

bool HeltecV4Board::setLoRaFemLnaEnabled(bool enable) {
  if (!loRaFEMControl.isLnaCanControl()) {
    return false;
  }

  loRaFEMControl.setLNAEnable(enable);
  loRaFEMControl.setRxModeEnable();
  return true;
}

bool HeltecV4Board::isLoRaFemLnaEnabled() const {
  return loRaFEMControl.isLNAEnabled();
}

bool HeltecV4Board::setLoRaFemTxPaEnabled(bool enable) {
  loRaFEMControl.setTxPaEnable(enable);
  return true;
}

bool HeltecV4Board::isLoRaFemTxPaEnabled() const {
  return loRaFEMControl.isTxPaEnabled();
}

void HeltecV4Board::attachDynamicPrefs(KeyValueStore* prefs) {
  _prefs = prefs;

  char radio_fem_rxgain[8] = { 0 };
  if (_prefs->getByKey("fem_rxgain", radio_fem_rxgain, 7)) {
    setLoRaFemLnaEnabled(strcmp(radio_fem_rxgain, "1") == 0);
  } else {
    setLoRaFemLnaEnabled(true);
  }

  char radio_fem_txgain[8] = { 0 };
  if (_prefs->getByKey("fem_txgain", radio_fem_txgain, 7) && radio_fem_txgain[0] != 0) {
    _paMode = !strcmp(radio_fem_txgain, "2") ? 2 : !strcmp(radio_fem_txgain, "1") ? 1 : 0;
    setLoRaFemTxPaEnabled(_paMode == 1);
  } else {
    _paMode = 1;
    setLoRaFemTxPaEnabled(true);
  }
}

bool HeltecV4Board::handleCommand(const char* command, uint32_t sender_timestamp, char* reply) {
  if (strcmp(command, "get radio.fem.rxgain") == 0) {
    if (!loRaFEMControl.isLnaCanControl()) {
      strcpy(reply, "> auto (GC1109)");
    } else {
      sprintf(reply, "> %s", isLoRaFemLnaEnabled() ? "on" : "off");
    }
    return true;
  }
  if (memcmp(command, "set radio.fem.rxgain ", 21) == 0) {
    if (!loRaFEMControl.isLnaCanControl()) {
      strcpy(reply, "Error: unsupported on GC1109 (auto LNA)");
    } else if (memcmp(&command[21], "on", 2) == 0) {
      if (setLoRaFemLnaEnabled(true)) {
        if (_prefs) _prefs->setByKey("fem_rxgain", "1");
        strcpy(reply, "OK - LoRa FEM RX gain on");
      } else {
        strcpy(reply, "Error: failed to apply LoRa FEM RX gain");
      }
    } else if (memcmp(&command[21], "off", 3) == 0) {
      if (setLoRaFemLnaEnabled(false)) {
        if (_prefs) _prefs->setByKey("fem_rxgain", "0");
        strcpy(reply, "OK - LoRa FEM RX gain off");
      } else {
        strcpy(reply, "Error: failed to apply LoRa FEM RX gain");
      }
    } else {
      strcpy(reply, "Error: state must be on or off");
    }
    return true;
  }

  if (strcmp(command, "get radio.fem.txgain") == 0) {
    sprintf(reply, "> %s", _paMode == 2 ? "normal (auto)" :
            (isLoRaFemTxPaEnabled() ? "on (turbo)" : "off (eco bypass)"));
    return true;
  }
  if (strncmp(command, "set radio.fem.txgain ", 21) == 0) {
    const char* value = ylgr::paPreference(command + 21);
    if (!value) {
      strcpy(reply, "Error: expected eco, normal or turbo");
    } else if (!_prefs || !_prefs->setByKey("fem_txgain", value)) {
      strcpy(reply, "Error: PA setting unavailable");
    } else {
      _paMode = static_cast<uint8_t>(*value - '0');
      setLoRaFemTxPaEnabled(_paMode == 1);
      sprintf(reply, "OK - LoRa FEM TX PA %s", ylgr::paLabel(_paMode));
    }
    return true;
  }

  return false; // not handled
}
