#pragma once
// Host stub: lets firmware headers that use PROGMEM compile on a PC
#include <stdint.h>
#ifndef PROGMEM
  #define PROGMEM
#endif
#ifndef pgm_read_byte
  #define pgm_read_byte(addr) (*(const uint8_t*)(addr))
#endif
