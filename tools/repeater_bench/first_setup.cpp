#include "bench.h"
#include "stubs/PrefsFS.h"
#include <helpers/YlgrPrefs.h>

// mqtt.cpp already compiles the upstream profile. Give the same store a
// distinct name here so both builds run against the same fake filesystem.
#define WITH_MQTT_UPLINK 1
#define YLGR_DEVICE_TLS 1
#define FILESYSTEM PrefsFS
using File = PrefsFS::Handle;
#define MQTTPrefsStore DevicePrefsStore
#include <helpers/mqtt/MQTTPrefs.cpp>
#undef MQTTPrefsStore

namespace {

struct SetupFS : PrefsFS {
  bool rename(const char* from, const char* to) {
    if (fault == MoveOld && !std::strcmp(from, YlgrPrefs::primary)) return false;
    if ((fault == Install || fault == Rollback) && !std::strcmp(from, YlgrPrefs::temp)) return false;
    if (fault == Rollback && !std::strcmp(from, YlgrPrefs::backup)) return false;
    return PrefsFS::rename(from, to);
  }
};

struct SetupFields {
  char password[16] = {};
  char guest_password[16] = {};
};

bool storeFields(SetupFS& fs, const SetupFields& fields) {
  uint8_t bytes[299] = {};
  std::memcpy(bytes + 56, fields.password, 16);
  std::memcpy(bytes + 88, fields.guest_password, 16);
  YlgrPrefs::Image image;
  image.write(bytes, 56);
  image.write(bytes + 56, sizeof(bytes) - 56);
  return image.save(fs);
}

TEST(first_setup_save_checks_data_and_keeps_both_active_credentials_on_failure) {
  for (bool guest : {false, true}) {
    for (auto fault : {PrefsFS::NoSpace, PrefsFS::ShortWrite, PrefsFS::BadWrite, PrefsFS::ShortRead,
                       PrefsFS::MoveOld, PrefsFS::Install, PrefsFS::Rollback}) {
      SetupFS fs;
      SetupFields fields;
      std::memset(fields.password, 'a', 8);
      std::memset(fields.guest_password, 'b', 8);
      const auto old = fields;
      CHECK(storeFields(fs, fields));
      const auto disk = fs.files.at(YlgrPrefs::primary);
      fs.fault = fault;
      auto persist = [&](SetupFields& next) {
        CHECK(!std::memcmp(&fields, &old, sizeof(old)));
        return storeFields(fs, next);
      };
      const char* reply = YlgrPrefs::change(fields, std::string(11, 'c').c_str(), guest, persist);
      CHECK(!std::strcmp(reply, "Err - settings not saved"));
      CHECK(!std::memcmp(&fields, &old, sizeof(old)));
      CHECK(fs.files.size() == 1 && fs.files.at(YlgrPrefs::committed(fs)) == disk);
      fs.fault = PrefsFS::None;
      CHECK(!std::strcmp(YlgrPrefs::change(fields, std::string(11, 'c').c_str(), guest, persist), "OK"));
      CHECK(fs.files.size() == 1 && fs.files.at(YlgrPrefs::primary) != disk);
      CHECK(!std::memcmp(fs.files.at(YlgrPrefs::primary).data() + 56, fields.password, 16));
      CHECK(!std::memcmp(fs.files.at(YlgrPrefs::primary).data() + 88, fields.guest_password, 16));
    }
  }
}

TEST(first_setup_power_loss_loads_only_committed_settings_without_boot_writes) {
  for (int step = 1; step <= 3; ++step) {
    SetupFS fs;
    SetupFields fields;
    CHECK(storeFields(fs, fields));
    std::memset(fields.password, 'a', 8);
    fs.cutAfter = step;
    try {
      storeFields(fs, fields);
      CHECK(false);
    } catch (const PrefsFS::PowerCut&) {}
    SetupFS reboot;
    reboot.files = fs.files;
    YlgrPrefs::Image image;
    CHECK(image.load(reboot, YlgrPrefs::committed(reboot)));
    uint8_t bytes[299] = {};
    CHECK(image.read(bytes, sizeof(bytes)) == sizeof(bytes));
    CHECK(bytes[56] == (step < 3 ? 0 : 'a'));
    CHECK(reboot.files == fs.files && !reboot.opened);
  }
}

TEST(first_setup_legacy_record_and_bounded_save) {
  SetupFS fs;
  fs.files[YlgrPrefs::temp] = std::string(299, 't');
  CHECK(!YlgrPrefs::committed(fs));
  fs.files[YlgrPrefs::legacy] = std::string(290, 'l');
  YlgrPrefs::Image image;
  CHECK(image.load(fs, YlgrPrefs::committed(fs)) && image.available() == 290);
  CHECK(!image.save(fs));
  uint8_t extra[10] = {};
  image.write(extra, sizeof(extra));
  CHECK(!image.save(fs) && fs.exists(YlgrPrefs::legacy));
  fs.fault = PrefsFS::ShortRead;
  CHECK(!image.load(fs, YlgrPrefs::committed(fs)));
  CHECK(!image.save(fs) && fs.exists(YlgrPrefs::legacy));
  fs.fault = PrefsFS::None;
  CHECK(storeFields(fs, SetupFields{}));
  CHECK(fs.files.size() == 1 && fs.exists(YlgrPrefs::primary));
}

TEST(first_setup_empty_factory_and_truncated_settings_lock_remote_access) {
  char admin[16] = {}, guest[16] = {};
  CHECK(!YlgrSetup::configured(admin));
  CHECK(!YlgrSetup::allowPeer(admin, guest, false));
  CHECK(!YlgrSetup::allowPeer(admin, guest, true));

  PrefsFS fs;
  for (std::string value : {std::string("password"), std::string(16, 'x'), std::string(8, ' ')}) {
    value.resize(sizeof(admin));
    fs.files["/com_prefs"] = value;
    auto file = fs.open("/com_prefs");
    YlgrSetup::readField(file, admin);
    file.close();
    CHECK(!YlgrSetup::configured(admin));
  }
  fs.files["/com_prefs"] = std::string(11, 'x');
  auto shortFile = fs.open("/com_prefs");
  YlgrSetup::readField(shortFile, admin);
  shortFile.close();
  CHECK(!YlgrSetup::configured(admin));
}

TEST(first_setup_owner_upgrade_and_guest_opt_in) {
  PrefsFS fs;
  const std::string legacy(6, 'a');
  fs.files["/com_prefs"] = legacy;
  fs.files["/com_prefs"].resize(16);
  auto file = fs.open("/com_prefs");
  char admin[16] = {}, guest[16] = {};
  YlgrSetup::readField(file, admin);
  file.close();
  CHECK(YlgrSetup::configured(admin) && legacy == admin);
  CHECK(YlgrSetup::allowPeer(admin, guest, false));
  CHECK(!YlgrSetup::allowPeer(admin, guest, true));
  CHECK(YlgrSetup::replace(guest, std::string(8, 'g').c_str(), admin, true));
  CHECK(YlgrSetup::allowPeer(admin, guest, true));
  CHECK(!YlgrSetup::replace(admin, guest, guest));
  CHECK(legacy == admin);
  CHECK(YlgrSetup::replace(guest, "off", admin, true));
  CHECK(!YlgrSetup::allowPeer(admin, guest, true));
  CHECK(YlgrSetup::allowPeer(admin, guest, false));
}

TEST(first_setup_reject_invalid_updates_without_replacing_owner) {
  char admin[16] = {}, guest[16] = {};
  const std::string saved(15, 'a');
  CHECK(YlgrSetup::replace(admin, saved.c_str(), guest));
  CHECK(!YlgrSetup::replace(guest, saved.c_str(), admin, true));
  CHECK(!YlgrSetup::configured(guest));
  for (const auto& value : {std::string(), std::string("password"), std::string(7, 'a'),
                            std::string(16, 'x'), std::string(8, ' '), std::string(8, '\t')}) {
    CHECK(!YlgrSetup::replace(admin, value.c_str(), guest));
    CHECK(saved == admin);
  }
  CHECK(YlgrSetup::replace(admin, std::string(8, 'b').c_str(), guest));
  for (size_t i = 8; i < sizeof(admin); ++i) CHECK(admin[i] == 0);
}

TEST(first_setup_mqtt_disabled_until_opt_in_and_preserved_on_upgrade) {
  PrefsFS fs;
  MQTTPrefs prefs{};
  CHECK(!DevicePrefsStore::load(&fs, prefs));
  CHECK(DevicePrefsStore::ready(prefs) && prefs.enabled_mask == 0 && !prefs.tx_enabled);
  CHECK(!prefs.legacy_wifi_ssid[0] && !prefs.legacy_wifi_pwd[0]);
  std::strcpy(prefs.iata, "ABC");
  CHECK(DevicePrefsStore::save(&fs, prefs));
  CHECK(DevicePrefsStore::load(&fs, prefs) && prefs.enabled_mask == 0);
  prefs.enabled_mask = 1;
  CHECK(DevicePrefsStore::save(&fs, prefs));
  fs.files.at("/mqtt_prefs").resize(offsetof(MQTTPrefs, owner_public_key));
  CHECK(DevicePrefsStore::load(&fs, prefs));
  CHECK(prefs.enabled_mask == 1 && !std::strcmp(prefs.iata, "ABC"));
}

}  // namespace
