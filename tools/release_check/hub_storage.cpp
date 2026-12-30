// Run the actual boot gate and commit protocol on an in-memory SPIFFS model.
// Use the firmware's own identity codec with generated, throwaway identities.
#include <FS.h>
#include <helpers/HubStorage.h>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
using Bytes = fs::Bytes;
static fs::FS* activeFS;
static int ticks;
static bool held;
static std::string notice;
struct Console {
  void printf(const char* fmt, const char* s) {
    if (strstr(fmt,"HOLD")) throw std::runtime_error(s);
    notice=s;
  }
  void printf(const char*, const char* s,const char*) { notice=s; }
  void println(const char*) {}
} Serial;
using SemaphoreHandle_t = bool*;
static bool* xSemaphoreCreateMutex() { return &held; }
static bool xSemaphoreTake(bool,int) { return !held && (held=true); }
static void xSemaphoreGive(bool) { assert(held); held=false; }
#define pdTRUE 1
#define pdMS_TO_TICKS(i) (i)
#define PIN_USER_BTN 0
#define INPUT_PULLUP 1
#define LOW 0
static void pinMode(int,int) {}
static int digitalRead(int) { return ticks>0 && ticks<=5100 ? 0:1; }
static uint32_t millis() { return ticks; }
static void delay(int n) { ticks+=n; assert(ticks<8000); }
static int esp_spiffs_info(const char*,size_t* cap,size_t* used) {
  *cap=0x360000;
  *used=activeFS->files.empty()?0:65536;
  return 0;
}
#define ESP_OK 0
int hostStat(const char* filename, struct stat*) {
  std::string path(filename);
  assert(path.substr(0,7)=="/spiffs");
  path.erase(0,7);
  if (activeFS->inaccessible==path) {errno=EIO;return -1;}
  if (!activeFS->files.count(path)) {errno=ENOENT;return -1;}
  return 0;
}
#define stat(...) hostStat(__VA_ARGS__)
#include <helpers/HubStorage.cpp>
#undef stat

using namespace HubStorage;

struct Fixture : mesh::RNG {
  uint8_t tag=1;
  void random(uint8_t* d, size_t n) override {while(n--) *d++=tag++;}
};
static Fixture rng;
static Bytes key(mesh::LocalIdentity& id) {
  Bytes out(96);
  memcpy(out.data(),id.pub_key,32);
  assert(id.writeTo(out.data()+32,64)==64);
  return out;
}
static Bytes common() {
  Bytes d(299);
  float freq=915.0f,bw=125.0f;
  memcpy(&d[72],&freq,4);
  memcpy(&d[116],&bw,4);
  d[76]=15; d[112]=9; d[113]=7;
  d[56]='X';
  return d;
}
template<class T> Bytes packed(const T& t) {
  auto p=reinterpret_cast<const uint8_t*>(&t);
  return Bytes(p,p+sizeof(t));
}
static fs::FS original() {
  fs::FS f;
  mesh::LocalIdentity id(&rng);
  NetworkPrefs wifi{};
  WebPrefs web{};
  MQTTPrefs mqtt{};
  NetworkPrefsStore::setDefaults(wifi);
  WebPrefsStore::setDefaults(web);
  MQTTPrefsStore::setDefaults(mqtt);
  wifi.wifi_ssid[0]='A'; mqtt.tx_enabled=1;
  Bytes acl(136); acl[0]=27; acl[32]=3; acl[39]=255;
  Bytes regions(666);
  regions[8]=5;
  for (int i=0;i<4;i++) {regions[10+i*164]=1+i; regions[14+i*164]='A'+i;}
  f.files={{"/identity/_main.id",key(id)},{"/com_prefs",common()},
           {"/web_prefs",packed(web)},{"/network_prefs",packed(wifi)},
           {"/mqtt_prefs",packed(mqtt)},{"/s_contacts",acl},{"/regions2",regions},
           {"/other",{7,8,9}}};
#if defined(YLGR_HUB_PROFILE) && YLGR_HUB_PROFILE
  f.files["/wolf_rep_v4"]={'4'};
#endif
  return f;
}
static void reset(fs::FS& f) {
  activeFS=&f; ticks=0;
  initializing=guarded=false; locked=0; held=false;
  memset(owner,0,32); notice.clear();
}
static bool boot(fs::FS& f,mesh::LocalIdentity& id) {
  reset(f);
  try {
    assert(!prepare(f,id));
    finish(f);
    return true;
  } catch (const std::runtime_error& e) {notice=e.what();return false;}
}
static Bytes get(fs::FS& f,Record r) {
  Bytes buffer(capacities[indexOf(r)]);
  size_t n;
  assert(read(f,r,buffer.data(),buffer.size(),n));
  buffer.resize(n);
  return buffer;
}
static void legacyAndRecovery() {
  mesh::LocalIdentity id;
  auto f=original();
  const auto legacy=f.files;
  assert(boot(f,id) && key(id)==legacy.at("/identity/_main.id"));
  for (auto& it:legacy) assert(f.files.at(it.first)==it.second);
  f.mutations=0;
  assert(boot(f,id) && !degraded() && f.mutations==0);
  for(unsigned i=0;i<total;++i) {
    Record r=static_cast<Record>(i);
    auto& p=names(r);
    const auto& d=legacy.at(p.live);
    for(int damage=0;damage<6;++damage) {
      auto x=f;
      if (damage==0) x.files.erase(p.live);
      if (damage==1) x.files[p.live].resize(d.size()-1);
      if (damage==2) x.files[p.live][0]^=1;
      if (damage==3) x.files[p.copy].back()^=1;
      if (damage==4) x.files.erase(p.seal);
      if (damage==5) x.inaccessible=p.live;
      const auto before=x.files;
      assert(boot(x,id) && degraded());
      assert(get(x,r)==d && !save(x,r,d.data(),d.size()));
      assert(before==x.files && x.mutations==0);
    }
    auto x=f;
    x.files.erase(p.live); x.files.erase(p.copy);
    assert(!boot(x,id) && x.mutations==0);
    x=f; x.files[p.journal]={1,2};
    assert(!boot(x,id) && x.mutations==0);
    x=f; x.inaccessible=p.journal;
    assert(!boot(x,id) && x.mutations==0);
  }
  auto other=original();
  f.files["/identity/_main.id"]=other.files.at("/identity/_main.id");
  assert(!boot(f,id) && f.mutations==0);
  auto broken=original();
  broken.files["/network_prefs"].resize(4);
  assert(!boot(broken,id) && !broken.mutations);
  auto old=original();
  for(auto p:{"/com_prefs","/mqtt_prefs"}) {
    old.files[std::string(p)+".bak"]=old.files.at(p);
    old.files.erase(p);
  }
  assert(boot(old,id) && old.files["/com_prefs"]==common());
  auto earliest=original();
  earliest.files["/node_prefs"]=earliest.files.at("/com_prefs");
  earliest.files.erase("/com_prefs");
  assert(boot(earliest,id) && get(earliest,Record::Common)==common());
  earliest=original();
  earliest.files["/node_prefs"]=earliest.files.at("/com_prefs");
  earliest.files["/com_prefs"].resize(24);
  assert(!boot(earliest,id) && !earliest.mutations);
  puts("PASS migration, clean reboot, read-only fallback for each record, key conflict, missing pairs, journal faults");
}
static void migrationCuts() {
  const auto base=original();
  auto good=base;
  mesh::LocalIdentity id;
  assert(boot(good,id));
  for(int step=1;step<=good.mutations;++step) {
    auto x=base;
    x.stop=step;
    try {boot(x,id);assert(false);} catch (fs::Cut&) {}
    for (const auto& pair:base.files) assert(x.files.at(pair.first)==pair.second);
    assert(boot(x,id) && !degraded() && x.files==good.files);
    const auto changes=x.mutations;
    assert(boot(x,id) && !degraded() && x.mutations==changes);
  }
  auto full=base;
  full.failWrite=true;
  assert(!boot(full,id) && full.files==base.files);
  printf("PASS %d migration power cuts, full volume, originals intact and no writes on next boot\n",good.mutations);
}
static void transactions() {
  auto f=original();
  mesh::LocalIdentity id;
  assert(boot(f,id));
  unsigned cutCount=0;
  for(auto r:{Record::Common,Record::Network,Record::Mqtt,Record::Web,Record::Acl,Record::Regions}) {
    const auto& p=names(r);
    Bytes old=f.files.at(p.live), next=old;
    switch(r) {
      case Record::Common: next[56]='Y';break;
      case Record::Network: next[8]='B';break;
      case Record::Mqtt: next[8]^=1;break;
      case Record::Web: next[4]^=1;break;
      case Record::Acl: next.clear();break;
      case Record::Regions: next[14]='Z';break;
      default:assert(false);
    }
    auto start=[&](){
      auto x=f;
      assert(boot(x,id));
      x.mutations=x.reads=x.writes=0;
      return x;
    };
    auto write=[&](fs::FS& x){
      activeFS=&x;
      return save(x,r,next.data(),next.size());
    };
    auto good=start();
    assert(write(good) && good.files.at(p.live)==next);
    for(int step=1;step<=good.mutations;++step) {
      auto x=start();x.stop=step;
      try {write(x);assert(false);} catch (fs::Cut&) {}
      ++cutCount;
      const bool committed=x.files.count(p.journal) || x.files.at(p.live)==next;
      assert(boot(x,id) && get(x,r)==(committed?next:old));
      auto changes=x.mutations;
      assert(boot(x,id) && x.mutations==changes);
    }
    for(int w=1;w<=good.writes;++w) {
      auto x=start();x.shortAt=w;
      const bool committed=write(x);
      assert(boot(x,id) && get(x,r)==(committed?next:old));
    }
    for(int q=1;q<=good.reads;++q) {
      auto x=start();x.shortRead=q;
      const bool committed=write(x);
      assert(boot(x,id) && get(x,r)==(committed?next:old));
    }
    auto x=start();x.badRename=true;
    assert(!write(x) && boot(x,id) && get(x,r)==old);
    x=start();x.badRemove=true;
    assert(write(x) && degraded());
    x.badRemove=false;
    assert(boot(x,id) && get(x,r)==next);
    x=start();x.failWrite=true;
    assert(!write(x) && boot(x,id) && get(x,r)==old);
    // Loss of the new primary must not restore revoked rights or an old password.
    good.files.erase(p.live);
    assert(boot(good,id) && get(good,r)==next);
  }
  printf("PASS %u power cuts, short I/O, full volume, rename, cleanup and latest rights\n",cutCount);
}
static void firstBoot() {
  struct Mount {
    int calls=0;
    bool ok=false;
    bool begin(bool format) {assert(!format); return ++calls==2 && ok;}
  } fs;
  assert(!mount(fs) && fs.calls==2);
  fs.calls=0;fs.ok=true;
  assert(mount(fs) && fs.calls==2);
  Consent button;
  assert(!button.update(true,0) && !button.update(true,9000) && !button.update(false,9010));
  assert(!button.update(true,9011) && !button.update(false,9022));
  assert(!button.update(true,0xfffffff0U) && button.update(false,5000));
  fs::FS f;
  mesh::LocalIdentity id(&rng),restored;
  reset(f);
  assert(prepare(f,restored) && fresh() && ticks>=5000 && f.mutations==0);
  assert(create(f,id));
  auto c=common();
  assert(save(f,Record::Common,c.data(),c.size()));
#if defined(YLGR_HUB_PROFILE) && YLGR_HUB_PROFILE
  const uint8_t mark='4';
  assert(save(f,Record::Profile,&mark,1));
#endif
  finish(f);
  assert(boot(f,restored) && key(id)==key(restored) && !degraded());
  assert(get(f,Record::Acl).empty() && get(f,Record::Regions).empty());
  assert(!save(f,Record::Identity,c.data(),c.size()));
  puts("PASS no-format mount, deliberate empty setup, stuck button, clock wrap, reboot with empty ACL");
}
int main() {
  firstBoot();
  legacyAndRecovery();
  migrationCuts();
  transactions();
}
