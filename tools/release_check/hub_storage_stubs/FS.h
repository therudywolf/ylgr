#pragma once
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <algorithm>
#include <cerrno>
#include <sys/stat.h>

namespace fs {
using Bytes = std::vector<uint8_t>;
struct Cut {};
struct FS;
struct File {
  FS* disk;
  Bytes* data;
  size_t cursor;
  explicit operator bool() const { return data != nullptr; }
  size_t size() const { return data->size(); }
  size_t read(uint8_t* out,size_t count);
  size_t write(const uint8_t* src,size_t count);
  void close() {}
};
struct FS {
  std::map<std::string,Bytes> files;
  int mutations=0, stop=0, shortAt=0, writes=0, reads=0, shortRead=0;
  bool badRename=false, badRemove=false, failWrite=false;
  std::string inaccessible;
  void tick() { if (++mutations==stop) throw Cut(); }
  bool mkdir(const char*) { std::abort(); }
  File open(const char* name,const char* mode,bool create) {
    if (name==inaccessible) return {this,nullptr,0};
    if (create) {
      assert(!strcmp(mode,"w"));
      if (failWrite) return {this,nullptr,0};
      files[name].clear();
      tick();
    }
    auto it=files.find(name);
    return {this, it==files.end()?nullptr:&it->second,0};
  }
  bool remove(const char* name) {
    if (badRemove || !files.erase(name)) return false;
    tick(); return true;
  }
  bool rename(const char* from, const char* to) {
    if (badRename || files.count(to) || !files.count(from)) return false;
    files[to]=files.at(from); files.erase(from); tick(); return true;
  }
};
inline size_t File::write(const uint8_t* src,size_t n) {
  if (++disk->writes==disk->shortAt && n) --n;
  data->insert(data->end(),src,src+n);
  disk->tick(); return n;
}
inline size_t File::read(uint8_t* out,size_t n) {
  n=std::min(n,data->size()-cursor);
  if (++disk->reads==disk->shortRead && n) --n;
  if (n) memcpy(out,data->data()+cursor,n);
  cursor+=n; return n;
}
}
using fs::File;
