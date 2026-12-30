#pragma once
#include <stdint.h>
#include <stddef.h>

class Stream {
public:
  virtual void print(char) {}
  virtual void print(const char*) {}
  virtual void println() {}
  virtual size_t readBytes(uint8_t*,size_t) { return 0; }
  virtual size_t write(const uint8_t*,size_t) { return 0; }
};
