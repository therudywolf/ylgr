#pragma once
// Hardware boundary for the production RadioLibWrapper. No SPI or radio I/O.
#include <algorithm>
#include <cstdint>
using std::min;
using std::max;
constexpr int RADIOLIB_ERR_NONE = 0;
constexpr int RADIOLIB_ERR_LORA_HEADER_DAMAGED = -1;
constexpr int RADIOLIB_CHANNEL_FREE = -2;
constexpr uint8_t LORA_SF = 7;
inline long random(long lo, long) { return lo; }

struct PhysicalLayer {
  void (*irq)() = nullptr;
  unsigned starts = 0, scans = 0, sleeps = 0, transmissions = 0, finishes = 0;
  int txError = 0, rxError = 0, length = 4;
  bool instant = false;
  void setPacketReceivedAction(void (*action)()) { irq = action; }
  void setPreambleLength(uint8_t) {}
  int startTransmit(uint8_t*, int) {
    ++transmissions;
    if (instant) irq();
    return txError;
  }
  void finishTransmit() { ++finishes; }
  int startReceive() { ++starts; return rxError; }
  int getPacketLength() { return length; }
  int readData(uint8_t* buf, int n) { std::fill_n(buf, n, 0x42); return 0; }
  int scanChannel() { ++scans; return RADIOLIB_CHANNEL_FREE; }
  void standby() {}
  void sleep(bool = true) { ++sleeps; }
  uint32_t getTimeOnAir(int) { return 80000; }
  int powerError = 0;
  int8_t power = 0;
  int setOutputPower(int8_t value) { power = value; return powerError; }
  int getRSSI() { return -90; }
  float getSNR() { return 4.5f; }
  uint32_t random(uint32_t) { return 0; }
  uint8_t randomByte() { return 0; }
};
