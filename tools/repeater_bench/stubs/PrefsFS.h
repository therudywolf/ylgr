#pragma once

#include <cstdint>
#include <cstring>
#include <map>
#include <string>

// Model one open file and SPIFFS-style renames to a vacant destination.
struct PrefsFS {
  struct PowerCut {};
  enum Fault { None, NoSpace, ShortWrite, BadWrite, ShortRead, MissingReadHandle, MoveOld, Install, Rollback, Cleanup };
  Fault fault = None;
  int cutAfter = 0;
  std::map<std::string, std::string> files;
  bool opened = false;

  void checkpoint() {
    if (cutAfter > 0 && --cutAfter == 0) throw PowerCut{};
  }
  void mkdir(const char*) {}  // IdentityStore.h
  bool exists(const char* path) const { return files.count(path) != 0; }
  bool remove(const char* path) {
    if (opened || (fault == Cleanup && !std::strcmp(path, "/mqtt_prefs.bak"))) return false;
    return files.erase(path) != 0;
  }
  bool rename(const char* from, const char* to) {
    if (opened || !exists(from) || exists(to)) return false;
    if (fault == MoveOld && !std::strcmp(from, "/mqtt_prefs")) return false;
    if ((fault == Install || fault == Rollback) && !std::strcmp(from, "/mqtt_prefs.tmp")) return false;
    if (fault == Rollback && !std::strcmp(from, "/mqtt_prefs.bak")) return false;
    files[to] = files.at(from);
    files.erase(from);
    checkpoint();
    return true;
  }
  struct Handle {
    PrefsFS* fs;
    std::string* data;
    size_t cursor = 0;
    explicit operator bool() const { return data != nullptr; }
    size_t size() const { return data->size(); }
    size_t read(uint8_t* out, size_t count) {
      if (count > data->size() - cursor) count = data->size() - cursor;
      if (fs->fault == ShortRead && count) --count;
      std::memcpy(out, data->data() + cursor, count);
      cursor += count;
      return count;
    }
    size_t write(const uint8_t* in, size_t count) {
      if (fs->fault == ShortWrite) --count;
      data->assign(reinterpret_cast<const char*>(in), count);
      if (fs->fault == BadWrite) data->back() ^= 1;
      fs->checkpoint();
      return count;
    }
    void close() { fs->opened = false; }
  };
  Handle open(const char* path, const char* mode = "r", bool = false) {
    const bool write = mode[0] == 'w';
    if (opened || (write ? fault == NoSpace : !exists(path))) return {this, nullptr};
    if (!write && fault == MissingReadHandle && !std::strcmp(path, "/mqtt_prefs")) return {this, nullptr};
    if (write) files[path].clear();
    opened = true;
    return {this, &files.at(path)};
  }
};
