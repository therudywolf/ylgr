#include "MQTTPrefs.h"

#ifdef WITH_MQTT_UPLINK

#include <stddef.h>
#include <helpers/TxtDataHelpers.h>
#include <string.h>

#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
#include <helpers/HubStorage.h>
static_assert(sizeof(MQTTPrefs) == 288, "unexpected MQTT settings layout");
#endif

namespace {
constexpr uint32_t kFixedStatusIntervalMs = 300000;
constexpr uint32_t kMagic = 0x4D515454;
#if !defined(YLGR_HUB_STORAGE) || !YLGR_HUB_STORAGE
constexpr const char* kFilename = "/mqtt_prefs";
constexpr const char* kTemp = "/mqtt_prefs.tmp";
constexpr const char* kBackup = "/mqtt_prefs.bak";

enum class ReadResult { Missing, Error, Invalid, Valid };

ReadResult readPrefs(FILESYSTEM* fs, const char* path, MQTTPrefs& data, bool exact = false) {
  if (!fs->exists(path)) return ReadResult::Missing;
#if defined(RP2040_PLATFORM)
  File file = fs->open(path, "r");
#else
  File file = fs->open(path);
#endif
  if (!file) return ReadResult::Error;
  const size_t size = file.size();
  // Keep the original zero-extended legacy reader, but require a complete new write.
  const size_t count = size < sizeof(data) ? size : sizeof(data);
  memset(&data, 0, sizeof(data));
  const size_t bytes = file.read(reinterpret_cast<uint8_t*>(&data), count);
  file.close();
  if (bytes != count) return ReadResult::Error;
  if ((exact && size != sizeof(data)) || count < sizeof(data.magic) || data.magic != kMagic) {
    return ReadResult::Invalid;
  }
  return ReadResult::Valid;
}
#endif
}

void MQTTPrefsStore::setDefaults(MQTTPrefs& prefs) {
  memset(&prefs, 0, sizeof(prefs));
  prefs.magic = kMagic;
#if !defined(YLGR_DEVICE_TLS) || !YLGR_DEVICE_TLS
  prefs.enabled_mask = 0x01;
#endif
  prefs.packets_enabled = 1;
  prefs.raw_enabled = 0;
  prefs.status_enabled = 1;
  prefs.tx_enabled = 0;
  prefs.deprecated_web_enabled = 0;
  prefs.deprecated_web_stats_enabled = 0;
  prefs.legacy_wifi_powersave = 0;
  prefs.status_interval_ms = kFixedStatusIntervalMs;
  StrHelper::strncpy(prefs.iata, MQTT_DEFAULT_IATA, sizeof(prefs.iata));
#if !defined(YLGR_DEVICE_TLS) || !YLGR_DEVICE_TLS
#ifdef WIFI_SSID
  StrHelper::strncpy(prefs.legacy_wifi_ssid, WIFI_SSID, sizeof(prefs.legacy_wifi_ssid));
#endif
#ifdef WIFI_PWD
  StrHelper::strncpy(prefs.legacy_wifi_pwd, WIFI_PWD, sizeof(prefs.legacy_wifi_pwd));
#endif
#endif
}

bool MQTTPrefsStore::load(FILESYSTEM* fs, MQTTPrefs& prefs) {
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  MQTTPrefs persisted{};
  size_t size = 0;
  if (!fs || !HubStorage::read(*fs, HubStorage::Record::Mqtt, reinterpret_cast<uint8_t*>(&persisted),
                               sizeof(persisted), size) || size != sizeof(persisted) || persisted.magic != kMagic) {
    return false;
  }
#else
  setDefaults(prefs);
  // An unreadable file is not a new installation. Mark the in-memory
  // defaults unusable until the next successful read.
  if (fs == nullptr) { prefs.magic = 0; return false; }

  MQTTPrefs persisted{};
  // A temporary file has never committed, even if its length looks right.
  if (fs->exists(kTemp)) fs->remove(kTemp);
  const auto primary = readPrefs(fs, kFilename, persisted);
  if (primary == ReadResult::Error) { prefs.magic = 0; return false; }
  if (primary == ReadResult::Valid) {
    if (fs->exists(kBackup)) fs->remove(kBackup);
  } else {
    const auto backup = readPrefs(fs, kBackup, persisted);
    if (backup == ReadResult::Error) { prefs.magic = 0; return false; }
    if (backup != ReadResult::Valid) {
      // Only migrate a demonstrably bad file. A transient read error must not reset preferences.
      if (primary == ReadResult::Invalid && !save(fs, prefs)) prefs.magic = 0;
      return false;
    }
    // Keep using the recovered copy even if the filesystem cannot rename it yet.
    if (primary == ReadResult::Missing || (primary == ReadResult::Invalid && fs->remove(kFilename))) {
      fs->rename(kBackup, kFilename);
    }
  }
#endif
  prefs = persisted;
  if (prefs.legacy_wifi_powersave > 2) {
    prefs.legacy_wifi_powersave = 0;
  }
  if (prefs.iata[0] == 0) {
    StrHelper::strncpy(prefs.iata, MQTT_DEFAULT_IATA, sizeof(prefs.iata));
  }
  prefs.status_interval_ms = kFixedStatusIntervalMs;
  prefs.enabled_mask &= 0x07;
  return true;
}

bool MQTTPrefsStore::ready(const MQTTPrefs& prefs) {
  return prefs.magic == kMagic;
}

bool MQTTPrefsStore::setTx(FILESYSTEM* fs, MQTTPrefs& prefs, bool enabled) {
  if (!fs || !ready(prefs)) return false;
  const uint8_t flag = enabled ? 1 : 0;
  if (prefs.tx_enabled == flag) return true;
  MQTTPrefs next = prefs;
  next.tx_enabled = flag;
  if (!save(fs, next)) return false;
  prefs.tx_enabled = flag;
  return true;
}

bool MQTTPrefsStore::save(FILESYSTEM* fs, const MQTTPrefs& prefs) {
  if (fs == nullptr || prefs.magic != kMagic) return false;
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  return HubStorage::save(*fs, HubStorage::Record::Mqtt, reinterpret_cast<const uint8_t*>(&prefs), sizeof(prefs));
#else
  MQTTPrefs check{};
  // A previous restore or cleanup may have failed. Never discard the only good copy.
  if (fs->exists(kBackup) && fs->exists(kFilename)) {
    const auto primary = readPrefs(fs, kFilename, check);
    if (primary == ReadResult::Valid) {
      if (!fs->remove(kBackup)) return false;
    } else if (primary != ReadResult::Invalid || !fs->remove(kFilename)) {
      return false;
    }
  }
#if defined(RP2040_PLATFORM)
  File file = fs->open(kTemp, "w");
#else
  File file = fs->open(kTemp, "w", true);
#endif
  if (!file) return false;
  const bool written = file.write(reinterpret_cast<const uint8_t*>(&prefs), sizeof(prefs)) == sizeof(prefs);
  file.close();
  if (!written || readPrefs(fs, kTemp, check, true) != ReadResult::Valid ||
      memcmp(&check, &prefs, sizeof(prefs)) != 0) {
    fs->remove(kTemp);
    return false;
  }

  // SPIFFS may refuse to rename over an existing destination.
  if (fs->exists(kFilename) && !fs->rename(kFilename, kBackup)) {
    fs->remove(kTemp);
    return false;
  }
  if (!fs->rename(kTemp, kFilename)) {
    if (fs->exists(kBackup)) fs->rename(kBackup, kFilename);
    fs->remove(kTemp);
    return false;
  }
  if (fs->exists(kBackup)) fs->remove(kBackup);
  return true;
#endif
}

#endif
