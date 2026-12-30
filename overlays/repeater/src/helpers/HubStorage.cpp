#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
#include "HubStorage.h"
#include "YlgrPrefs.h"
#include "ClientACL.h"
#include "NetworkPrefs.h"
#include "mqtt/MQTTPrefs.h"
#include "web/WebPrefs.h"
#include "RegionMap.h"
#include <Arduino.h>
#include <esp_spiffs.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <sys/stat.h>
#include <errno.h>
#include <new>
#include <memory>

namespace HubStorage {
namespace {
constexpr char readyPath[] = "/yh.ready";
constexpr char readyTemp[] = "/yh.setup";
constexpr size_t regionSize = 10 + 164 * MAX_REGION_ENTRIES;
constexpr size_t capacities[] = {96,299,108,288,8,136*MAX_CLIENTS,regionSize
#if defined(YLGR_HUB_PROFILE) && YLGR_HUB_PROFILE
  ,1
#endif
};
constexpr unsigned total = sizeof(capacities)/sizeof(capacities[0]);
static_assert(sizeof(NetworkPrefs)==108 && sizeof(WebPrefs)==8 && sizeof(MQTTPrefs)==288,
              "Review migration before changing the hub record layout");
constexpr const char* labels[] = {"KEY","PREFS","WIFI","MQTT","WEB","ACL","REGIONS","PROFILE"};
uint8_t owner[32];
bool initializing = false, guarded = false;
uint32_t locked = 0;
SemaphoreHandle_t mutexHandle = nullptr;
struct Lock {
  bool ok;
  Lock() : ok(mutexHandle && xSemaphoreTake(mutexHandle,pdMS_TO_TICKS(2500))==pdTRUE) {}
  ~Lock() { if (ok) xSemaphoreGive(mutexHandle); }
};

struct Buffer {
  const size_t size;
  std::unique_ptr<uint8_t[]> bytes;
  explicit Buffer(size_t cap) : size(cap), bytes(new(std::nothrow) uint8_t[cap]) {}
  ~Buffer() {
    volatile uint8_t* p=bytes.get();
    if (p) for (size_t i=0;i<size;++i) p[i]=0;
  }
};

bool decode(const uint8_t* b, mesh::LocalIdentity& identity) {
  if (!mesh::LocalIdentity::validatePrivateKey(b+32)) return false;
  identity.readFrom(b+32,64);
  return memcmp(identity.pub_key,b,32)==0;
}

struct Disk {
  FILESYSTEM& fs;
  State probe(const char* path) {
    // FS::exists() reports false even on an I/O failure.
    char full[48];
    struct stat status;
    const int n=snprintf(full,sizeof(full),"/spiffs%s",path);
    if (n<=0 || size_t(n)>=sizeof(full)) return State::Error;
    if (::stat(full,&status)==0) return State::Ok;
    return errno==ENOENT ? State::Missing : State::Error;
  }
  File open(const char* path, const char* mode, bool create) { return fs.open(path,mode,create); }
  bool remove(const char* path) { return fs.remove(path); }
  bool rename(const char* src,const char* dest) { return fs.rename(src,dest); }
  bool identityValid(const uint8_t* b) {
    mesh::LocalIdentity id;
    return decode(b,id);
  }
};

unsigned indexOf(Record id) { return static_cast<unsigned>(id); }
void warn(Record id, const char* code) {
  const uint32_t mask=1U<<indexOf(id);
  if (!(locked & mask)) Serial.printf("YLGR_STORAGE %s %s\n",code,labels[indexOf(id)]);
  locked |= mask;
}

uint32_t word(const uint8_t* d) { uint32_t v; memcpy(&v,d,4); return v; }
bool terminated(const uint8_t* d,size_t off,size_t count) {return memchr(d+off,0,count)!=nullptr;}
bool valid(Record id,const uint8_t* d,size_t n) {
  if (indexOf(id)>=total || n>capacities[indexOf(id)] || (!d && n)) return false;
  switch (id) {
    case Record::Identity: {
      mesh::LocalIdentity check;
      return n==96 && decode(d,check);
    }
    case Record::Common: return YlgrPrefs::validCommon(d,n);
    case Record::Network:
      return n==108 && word(d)==0x4e455450 && d[4]<=2 &&
             terminated(d,8,33) && terminated(d,41,65);
    case Record::Web:
      return n==8 && word(d)==0x57454250 && d[4]<=1 && d[5]<=1;
    case Record::Mqtt:
      return n==288 && word(d)==0x4d515454 && d[4]<=7 && d[5]<=1 && d[6]<=1 &&
             d[7]<=1 && d[8]<=1 && d[9]<=1 && d[10]<=2 && d[283]<=1 &&
             terminated(d,16,8) && terminated(d,24,33) && terminated(d,57,65) &&
             terminated(d,122,65) && terminated(d,187,96);
    case Record::Acl: return ClientACL::validRecords(d,n);
    case Record::Regions:
      if (!n) return true;
      if (n<10 || (n-10)%164) return false;
      for (size_t i=10;i<n;i+=164)
        if (!terminated(d,i+4,31)) return false;
      return true;
    case Record::Profile: return n==1 && *d=='4';
  }
  return false;
}

// A committed journal is replayed only after every record was checked.
// Merely reading an older installation never mutates its original files.
Source inspect(Disk& disk,Record id,uint8_t* data,size_t cap,size_t& n) {
  Source src=select(disk,id,id==Record::Identity ? nullptr : owner,guarded,data,cap,n);
  if (src==Source::Invalid || !valid(id,data,n)) return Source::Invalid;
  return src;
}

void markReady(Disk& disk) {
  Seal marker{};
  marker.set(Record::Identity,owner,owner,sizeof(owner));
  if (!checkedWrite(disk,readyTemp,reinterpret_cast<uint8_t*>(&marker),sizeof(marker)) ||
      !disk.rename(readyTemp,readyPath)) hold("MARKER");
  guarded=true;
}

bool unusedVolume() {
  size_t available=0,used=0;
  if (esp_spiffs_info(nullptr,&available,&used)!=ESP_OK || !available || used>available) hold("SPIFFS");
  return used==0;
}
}  // namespace

[[noreturn]] void hold(const char* reason) {
  for (;;) {
    Serial.printf("YLGR_STORAGE HOLD %s\n",reason);
    delay(5000);
  }
}

bool fresh() { return initializing; }
bool degraded() { return locked!=0; }

bool prepare(FILESYSTEM& fs, mesh::LocalIdentity& identity) {
  Disk disk{fs};
  mutexHandle=xSemaphoreCreateMutex();
  if (!mutexHandle) hold("RAM");
  if (unusedVolume()) {
    // A held or stuck boot button cannot grant consent.
    pinMode(PIN_USER_BTN,INPUT_PULLUP);
    Consent button;
    Serial.println("YLGR_STORAGE EMPTY: release PRG, hold 5s, release");
    while (!button.update(digitalRead(PIN_USER_BTN)==LOW,millis())) delay(25);
    if (!unusedVolume()) hold("CHANGED");
    initializing=true;
    return true;
  }
  Seal marker{};
  size_t length=0;
  State state=fetch(disk,readyPath,reinterpret_cast<uint8_t*>(&marker),sizeof(marker),length);
  guarded=state!=State::Missing;
  if (guarded && (state!=State::Ok || length!=sizeof(marker) ||
      !marker.valid(Record::Identity,nullptr,sizeof(owner)) ||
      marker.length!=sizeof(owner) || marker.crc!=checksum(marker.owner,sizeof(owner)))) hold("MARKER");

  // Phase 1 never writes. Phase 2 seeds only missing protection for validated
  // legacy files, or completes a previously committed transaction.
  for (int pass=0;pass<2;++pass) {
    for (unsigned i=0;i<total;++i) {
      const Record id=static_cast<Record>(i);
      Buffer buf(capacities[i]);
      uint8_t* d=buf.bytes.get();
      if (!d) hold("RAM");
      size_t n=0;
      Source src=inspect(disk,id,d,buf.size,n);
      if (src==Source::Invalid) hold(labels[i]);
      if (id==Record::Identity) {
        if ((guarded && memcmp(marker.owner,d,32)) || (pass && memcmp(owner,d,32))) hold("OWNER");
        if (!pass) {
          memcpy(owner,d,32);
          if (!decode(d,identity)) hold("KEY");
        }
      }
      if (!pass) continue;
      if (src==Source::Legacy) {
        if (commit(disk,id,owner,d,n)!=Commit::Complete) hold("RESERVE");
      } else if (src==Source::Journal) {
        if (!finishWrite(disk,id,owner,d,n)) warn(id,"PENDING");
      } else if (src!=Source::Both) {
        warn(id,src==Source::Mirror ? "BACKUP" : "NO_MIRROR");
      }
    }
  }
  if (!guarded) markReady(disk);
  return false;
}

bool create(FILESYSTEM& fs, mesh::LocalIdentity& identity) {
  if (!initializing || !unusedVolume()) return false;
  Buffer data(96);
  if (!data.bytes) return false;
  memcpy(owner,identity.pub_key,sizeof(owner));
  memcpy(data.bytes.get(),owner,32);
  if (identity.writeTo(data.bytes.get()+32,64)!=64 || !valid(Record::Identity,data.bytes.get(),96))
    return false;
  Disk disk{fs};
  if (commit(disk,Record::Identity,owner,data.bytes.get(),96)!=Commit::Complete) return false;
  NetworkPrefs net{};
  WebPrefs web{};
  MQTTPrefs mqtt{};
  NetworkPrefsStore::setDefaults(net);
  WebPrefsStore::setDefaults(web);
  MQTTPrefsStore::setDefaults(mqtt);
  return NetworkPrefsStore::save(&fs,net) && WebPrefsStore::save(&fs,web) &&
         MQTTPrefsStore::save(&fs,mqtt) && save(fs,Record::Acl,nullptr,0) &&
         save(fs,Record::Regions,nullptr,0);
}

void finish(FILESYSTEM& fs) {
  if (initializing) {
    Disk disk{fs};
    markReady(disk);
    initializing=false;
  }
  Serial.printf("YLGR_STORAGE %s\n",degraded() ? "RECOVERY" : "READY");
}

bool read(FILESYSTEM& fs, Record id, uint8_t* out, size_t cap, size_t& n) {
  n=0;
  Lock lock;
  if (!lock.ok || !out || indexOf(id)>=total) return false;
  Disk disk{fs};
  const Source src=inspect(disk,id,out,cap,n);
  if (src==Source::Invalid || src==Source::Legacy) {n=0; return false;}
  if (src!=Source::Both) warn(id,src==Source::Mirror ? "BACKUP" : "NO_MIRROR");
  return true;
}

bool save(FILESYSTEM& fs, Record id, const uint8_t* data, size_t n) {
  Lock lock;
  if (!lock.ok || id==Record::Identity || !valid(id,data,n) || (locked & (1U<<indexOf(id)))) return false;
  Disk disk{fs};
  if (!initializing) {
    Buffer buf(capacities[indexOf(id)]);
    size_t old=0;
    if (!buf.bytes || inspect(disk,id,buf.bytes.get(),buf.size,old)!=Source::Both) {
      warn(id,"WRITE_BLOCKED");
      return false;
    }
    if (old==n && (!n || !memcmp(buf.bytes.get(),data,n))) return true;
  }
  const Commit status=commit(disk,id,owner,data,n);
  if (status==Commit::Pending) warn(id,"PENDING");
  return status==Commit::Complete || (status==Commit::Pending && !initializing);
}
}
#endif
