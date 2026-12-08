#include "SSD1306Display.h"
#include "CyrillicFont5x7.h"

bool SSD1306Display::i2c_probe(TwoWire& wire, uint8_t addr) {
  wire.beginTransmission(addr);
  uint8_t error = wire.endTransmission();
  return (error == 0);
}

bool SSD1306Display::begin() {
  if (!_isOn) {
    if (_peripher_power) {
      _peripher_power->claim();
      delay(20);
    }
    _isOn = true;
  }
#if defined(PIN_BOARD_SDA) && defined(PIN_BOARD_SCL)
  #if PIN_BOARD_SDA >= 0 && PIN_BOARD_SCL >= 0
  Wire.begin(PIN_BOARD_SDA, PIN_BOARD_SCL);
  #endif
#endif
#ifdef DISPLAY_ROTATION
  display.setRotation(DISPLAY_ROTATION);
#endif
  return display.begin(SSD1306_SWITCHCAPVCC, DISPLAY_ADDRESS, true, false) && i2c_probe(Wire, DISPLAY_ADDRESS);
}

void SSD1306Display::turnOn() {
  if (!_isOn) {
    if (_peripher_power) {
      _peripher_power->claim();
      delay(20);
    }
    _isOn = true;  // set before begin() to prevent double claim
    if (_peripher_power) begin();  // re-init display after Vext power was cut
  }
  display.ssd1306_command(SSD1306_DISPLAYON);
}

void SSD1306Display::turnOff() {
  if (!_isOn) return;
  display.ssd1306_command(SSD1306_DISPLAYOFF);
  if (_peripher_power) {
#if PIN_OLED_RESET >= 0
    digitalWrite(PIN_OLED_RESET, LOW);
#endif
    _peripher_power->release();
  }
  _isOn = false;
}

void SSD1306Display::clear() {
  display.clearDisplay();
  display.display();
}

void SSD1306Display::startFrame(Color bkg) {
  (void)bkg;
  display.clearDisplay();
  _color = SSD1306_WHITE;
  _textSize = 1;
  _cursorX = 0;
  _cursorY = 0;
  display.setTextColor(_color);
  display.setTextSize(1);
  display.cp437(true);
}

void SSD1306Display::setTextSize(int sz) {
  _textSize = (sz < 1) ? 1 : sz;
  display.setTextSize(_textSize);
}

void SSD1306Display::setColor(Color c) {
  _color = (c != 0) ? SSD1306_WHITE : SSD1306_BLACK;
  display.setTextColor(_color);
}

void SSD1306Display::setCursor(int x, int y) {
  _cursorX = x;
  _cursorY = y;
  display.setCursor(x, y);
}

void SSD1306Display::drawWin1251Glyph(int x, int y, uint8_t ch, uint8_t color, int sz) {
  if (ch < 0xA0) {
    display.drawChar(x, y, (unsigned char)ch, color, color, sz);
    return;
  }
  const uint8_t* cols = kWin1251Font5x8[ch - 0xA0];
  for (int col = 0; col < 5; col++) {
    uint8_t line = pgm_read_byte(&cols[col]);
    for (int row = 0; row < 8; row++, line >>= 1) {
      if (line & 0x01) {
        if (sz == 1) {
          display.drawPixel(x + col, y + row, color);
        } else {
          display.fillRect(x + col * sz, y + row * sz, sz, sz, color);
        }
      }
    }
  }
}

void SSD1306Display::printWin1251(const char* win_str) {
  const int advX = 6 * _textSize;
  const int advY = 8 * _textSize + (_textSize == 1 ? 1 : 0);
  for (size_t i = 0; win_str[i] != 0; i++) {
    uint8_t ch = (uint8_t)win_str[i];
    if (ch == '\r') continue;
    if (ch == '\n') {
      _cursorX = 0;
      _cursorY += advY;
      continue;
    }
    if (_cursorX + 5 * _textSize > width()) {
      _cursorX = 0;
      _cursorY += advY;
    }
    if (_cursorY >= height()) break;
    drawWin1251Glyph(_cursorX, _cursorY, ch, _color, _textSize);
    _cursorX += advX;
  }
  display.setCursor(_cursorX, _cursorY);
}

void SSD1306Display::print(const char* str) {
  if (!str) return;
  char win_buf[256];
  utf8ToWin1251(win_buf, str, sizeof(win_buf));
  printWin1251(win_buf);
}

void SSD1306Display::fillRect(int x, int y, int w, int h) {
  display.fillRect(x, y, w, h, _color);
}

void SSD1306Display::drawRect(int x, int y, int w, int h) {
  display.drawRect(x, y, w, h, _color);
}

void SSD1306Display::drawXbm(int x, int y, const uint8_t* bits, int w, int h) {
  display.drawBitmap(x, y, bits, w, h, SSD1306_WHITE);
}

uint16_t SSD1306Display::getTextWidth(const char* str) {
  if (!str) return 0;
  char win_buf[256];
  utf8ToWin1251(win_buf, str, sizeof(win_buf));
  size_t len = strlen(win_buf);
  return (uint16_t)(len * 6 * _textSize);
}

void SSD1306Display::endFrame() {
  display.display();
}
