#pragma once

#include "DisplayDriver.h"
#include <Wire.h>
#include <Adafruit_GFX.h>
#define SSD1306_NO_SPLASH
#include <Adafruit_SSD1306.h>
#include <helpers/RefCountedDigitalPin.h>

#ifndef PIN_OLED_RESET
  #define PIN_OLED_RESET        21 // Reset pin # (or -1 if sharing Arduino reset pin)
#endif

#ifndef DISPLAY_ADDRESS
  #define DISPLAY_ADDRESS   0x3C
#endif

class SSD1306Display : public DisplayDriver {
  Adafruit_SSD1306 display;
  bool _isOn;
  uint8_t _color;
  uint8_t _contrast;
  int _textSize;
  int _cursorX;
  int _cursorY;
  RefCountedDigitalPin* _peripher_power;

  bool i2c_probe(TwoWire& wire, uint8_t addr);
  void drawWin1251Glyph(int x, int y, uint8_t ch, uint8_t color, int sz);
  void printWin1251(const char* win_str);
public:
  SSD1306Display(RefCountedDigitalPin* peripher_power=NULL) : DisplayDriver(128, 64), 
      display(128, 64, &Wire, PIN_OLED_RESET),
      _peripher_power(peripher_power)
  {
    _isOn = false;
    _color = SSD1306_WHITE;
    _contrast = 0x8F;
    _textSize = 1;
    _cursorX = 0;
    _cursorY = 0;
  }
  bool begin();

  bool isOn() override { return _isOn; }
  bool isAlive() override;   // I2C-проба панели (с восстановлением шины)
  void recoverBus();         // 9 тактов SCL + STOP
  void turnOn() override;
  void turnOff() override;
  void setContrast(uint8_t c) override;
  void clear() override;
  void startFrame(ColorVal bkg = UIColor::window_bkg) override;
  void setTextSize(int sz) override;
  void setColor(ColorVal c) override;
  void setCursor(int x, int y) override;
  void print(const char* str) override;
  void printWordWrap(const char* str, int max_width) override;
  int printWordWrapPaged(const char* str, int max_width, int page_index, int max_lines) override;
  void translateUTF8ToBlocks(char* dest, const char* src, size_t dest_size) override;
  void drawTextEllipsized(int x, int y, int max_width, const char* str) override;
  void fillRect(int x, int y, int w, int h) override;
  void drawRect(int x, int y, int w, int h) override;
  void drawXbm(int x, int y, const uint8_t* bits, int w, int h) override;
  uint16_t getTextWidth(const char* str) override;
  void endFrame() override;
};
