#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace HubStorage {
enum class Record : uint8_t { Identity, Common, Network, Mqtt, Web, Acl, Regions, Profile };
enum class State { Ok, Missing, Error, Bad };
enum class Source { Both, Mirror, Single, Journal, Legacy, Invalid };

struct Names {
  const char* live;
  const char* copy;
  const char* seal;
  const char* journal;
  const char* stage;
  const char* legacy;
};

inline const Names& names(Record id) {
  // SPIFFS object names, including the leading slash, must fit in 31 bytes.
  static const Names table[] = {
    {"/identity/_main.id", "/yh0.b", "/yh0.c", "/yh0.j", "/yh0.t", nullptr},
    {"/com_prefs", "/yh1.b", "/yh1.c", "/yh1.j", "/yh1.t", "/com_prefs.bak"},
    {"/network_prefs", "/yh2.b", "/yh2.c", "/yh2.j", "/yh2.t", nullptr},
    {"/mqtt_prefs", "/yh3.b", "/yh3.c", "/yh3.j", "/yh3.t", "/mqtt_prefs.bak"},
    {"/web_prefs", "/yh4.b", "/yh4.c", "/yh4.j", "/yh4.t", nullptr},
    {"/s_contacts", "/yh5.b", "/yh5.c", "/yh5.j", "/yh5.t", nullptr},
    {"/regions2", "/yh6.b", "/yh6.c", "/yh6.j", "/yh6.t", nullptr},
#if defined(YLGR_HUB_PROFILE) && YLGR_HUB_PROFILE
    {"/wolf_rep_v4", "/yh7.b", "/yh7.c", "/yh7.j", "/yh7.t", nullptr},
#endif
  };
  return table[static_cast<unsigned>(id)];
}

inline uint32_t checksum(const uint8_t* bytes, size_t count) {
  uint32_t crc = 0xffffffffU;
  for (size_t i = 0; i < count; ++i) {
    crc ^= bytes[i];
    for (unsigned bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
  }
  return ~crc;
}

// A checksum detects accidental damage. This is neither encryption nor a MAC.
// Bind every record to this node so that unrelated backups cannot be combined.
struct Seal {
  uint32_t kind, length, crc;
  uint8_t owner[32];
  uint32_t check;
  void set(Record id, const uint8_t* pub, const uint8_t* data, size_t n) {
    kind = 0x59480100U + static_cast<unsigned>(id);
    length = n;
    crc = checksum(data,n);
    memcpy(owner, pub, sizeof(owner));
    check = checksum(reinterpret_cast<const uint8_t*>(this), offsetof(Seal,check));
  }
  bool valid(Record id, const uint8_t* pub, size_t cap) const {
    return kind == 0x59480100U + static_cast<unsigned>(id) && length <= cap &&
           (!pub || !memcmp(owner,pub,sizeof(owner))) &&
           check == checksum(reinterpret_cast<const uint8_t*>(this), offsetof(Seal,check));
  }
  bool matches(Record id, const uint8_t* data, size_t n) const {
    return n == length && checksum(data,n) == crc &&
           (id != Record::Identity || (n == 96 && !memcmp(data, owner, 32)));
  }
};
static_assert(sizeof(Seal)==48, "Stable little endian ESP32 record");

template<class FS>
State fetch(FS& fs, const char* path, uint8_t* out, size_t cap, size_t& n, Seal* header=nullptr) {
  n=0;
  State present=fs.probe(path);
  if (present != State::Ok) return present;
  auto f=fs.open(path,"r",false);
  if (!f) return State::Error;
  size_t len=f.size();
  const size_t h=header ? sizeof(Seal) : 0;
  if (len<h || len-h>cap) { f.close(); return State::Bad; }
  bool ok=!h || f.read(reinterpret_cast<uint8_t*>(header),h)==h;
  if (ok && len>h) ok=f.read(out,len-h)==len-h;
  f.close();
  if (!ok) return State::Error;
  n=len-h;
  return State::Ok;
}

template<class FS>
bool exact(FS& fs, const char* path, const uint8_t* data, size_t n, const Seal* header=nullptr) {
  auto f=fs.open(path,"r",false);
  if (!f) return false;
  uint8_t buf[64];
  bool ok=f.size()==n+(header ? sizeof(Seal):0);
  if (ok && header)
    ok=f.read(buf,sizeof(Seal))==sizeof(Seal) && !memcmp(buf,header,sizeof(Seal));
  for (size_t pos=0;ok && pos<n;) {
    size_t count=n-pos < sizeof(buf) ? n-pos : sizeof(buf);
    ok=f.read(buf,count)==count && !memcmp(buf,data+pos,count);
    pos+=count;
  }
  f.close();
  return ok;
}

template<class FS>
bool checkedWrite(FS& fs, const char* path, const uint8_t* data, size_t n, const Seal* header=nullptr) {
  auto f=fs.open(path,"w",true);
  if (!f) return false;
  bool ok=!header || f.write(reinterpret_cast<const uint8_t*>(header),sizeof(Seal))==sizeof(Seal);
  if (ok && n) ok=f.write(data,n)==n;
  f.close();
  return ok && exact(fs,path,data,n,header);
}

// The journal rename commits the complete new record. It takes precedence
// until both copies and their seal are durable. Never replay a staging file,
// or grant access from an old record if a committed journal cannot be read.
template<class FS>
Source select(FS& fs, Record id, const uint8_t* pub, bool guarded,
              uint8_t* out, size_t cap, size_t& n) {
  const Names& p=names(id);
  Seal h{};
  State j=fetch(fs,p.journal,out,cap,n,&h);
  if (j!=State::Missing)
    return j==State::Ok && h.valid(id,pub,cap) && h.matches(id,out,n)
      ? Source::Journal : Source::Invalid;

  size_t count=0;
  State s=fetch(fs,p.seal,reinterpret_cast<uint8_t*>(&h),sizeof(h),count);
  if (s==State::Missing && !guarded && fs.probe(p.copy)==State::Missing) {
    State a=fetch(fs,p.live,out,cap,n);
    if (a==State::Missing && p.legacy) a=fetch(fs,p.legacy,out,cap,n);
    if (a==State::Missing && id==Record::Common) a=fetch(fs,"/node_prefs",out,cap,n);
    if (a==State::Missing && id==Record::Common) a=fetch(fs,"/node_prefs",out,cap,n);
    if (a==State::Missing && (id==Record::Regions || id==Record::Acl))
      return Source::Legacy; // a previously unused list starts empty, with no grants
    return a==State::Ok ? Source::Legacy : Source::Invalid;
  }
  if (s!=State::Ok || count!=sizeof(h) || !h.valid(id,pub,cap)) {
    // The reserve has its own seal. Never combine a mismatched seal with
    // an unrelated payload, or accept a foreign node's reserve.
    if (fetch(fs,p.copy,out,cap,n,&h)!=State::Ok ||
        !h.valid(id,pub,cap) || !h.matches(id,out,n)) return Source::Invalid;
    if (id==Record::Identity && !exact(fs,p.live,out,n)) return Source::Invalid;
    return Source::Mirror;
  }
  const State a=fetch(fs,p.live,out,cap,n);
  if (a==State::Ok && h.matches(id,out,n))
    return exact(fs,p.copy,out,n,&h) ? Source::Both : Source::Single;
  if (id==Record::Identity && a==State::Ok && n==96 && fs.identityValid(out))
    return Source::Invalid; // never choose between two plausible node identities
  Seal alt{};
  if (fetch(fs,p.copy,out,cap,n,&alt)==State::Ok && !memcmp(&alt,&h,sizeof(h)) &&
      h.matches(id,out,n)) return Source::Mirror;
  return Source::Invalid;
}

template<class FS>
bool finishWrite(FS& fs, Record id, const uint8_t* pub, const uint8_t* data, size_t n) {
  const Names& p=names(id);
  Seal h{};
  h.set(id,pub,data,n);
  if (!exact(fs,p.journal,data,n,&h)) return false;
  if (!exact(fs,p.live,data,n) && !checkedWrite(fs,p.live,data,n)) return false;
  if (!exact(fs,p.copy,data,n,&h) && !checkedWrite(fs,p.copy,data,n,&h)) return false;
  if (!checkedWrite(fs,p.seal,reinterpret_cast<const uint8_t*>(&h),sizeof(h))) return false;
  return fs.remove(p.journal);
}

enum class Commit { Failed, Pending, Complete };
template<class FS>
Commit commit(FS& fs, Record id, const uint8_t* pub, const uint8_t* data, size_t n) {
  const Names& p=names(id);
  Seal h{};
  h.set(id,pub,data,n);
  if (fs.probe(p.journal)!=State::Missing ||
      !checkedWrite(fs,p.stage,data,n,&h) || !fs.rename(p.stage,p.journal))
    return Commit::Failed;
  return finishWrite(fs,id,pub,data,n) ? Commit::Complete : Commit::Pending;
}

struct Consent {
  bool armed=false, down=false;
  uint32_t start=0;
  bool update(bool pressed, uint32_t now) {
    if (!pressed) {
      bool confirmed=down && now-start>=5000U;
      down=false;
      armed=true;
      return confirmed;
    }
    if (armed && !down) {start=now; down=true;}
    return false;
  }
};
template<class FS> bool mount(FS& fs) {return fs.begin(false) || fs.begin(false);}
}  // namespace HubStorage
