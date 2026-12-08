#include "SSD1306Display.h"
#include "CyrillicFont5x7.h"

bool SSD1306Display::i2c_probe(TwoWire& wire, uint8_t addr) {
  wire.beginTransmission(addr);
  uint8_t error = wire.endTransmission();
  return (error == 0);
}

bool SSD1306Display::isAlive() {
  if (!_isOn) return true;
  if (i2c_probe(Wire, DISPLAY_ADDRESS)) return true;
  recoverBus();
  i2c_probe(Wire, DISPLAY_ADDRESS);   // bus is back, but the panel lost its init (brown-out): report dead so UITask does turnOff()/turnOn() + init
  return false;
}

void SSD1306Display::recoverBus() {
#if defined(PIN_BOARD_SDA) && defined(PIN_BOARD_SCL)
  if (PIN_BOARD_SDA < 0 || PIN_BOARD_SCL < 0) return;
  Wire.end();
  pinMode(PIN_BOARD_SDA, INPUT_PULLUP);
  pinMode(PIN_BOARD_SCL, OUTPUT);
  digitalWrite(PIN_BOARD_SCL, HIGH);
  for (int i = 0; i < 9; i++) {
    digitalWrite(PIN_BOARD_SCL, LOW);  delayMicroseconds(5);
    digitalWrite(PIN_BOARD_SCL, HIGH); delayMicroseconds(5);
  }
  pinMode(PIN_BOARD_SDA, OUTPUT);
  digitalWrite(PIN_BOARD_SDA, LOW);  delayMicroseconds(5);
  digitalWrite(PIN_BOARD_SCL, HIGH); delayMicroseconds(5);
  digitalWrite(PIN_BOARD_SDA, HIGH); delayMicroseconds(5);
  pinMode(PIN_BOARD_SDA, INPUT_PULLUP);
  Wire.begin(PIN_BOARD_SDA, PIN_BOARD_SCL);
#endif
}
// Color scheme
ColorVal UIColor::window_bkg = SSD1306_BLACK;
ColorVal UIColor::title_bkg = SSD1306_BLACK;
ColorVal UIColor::title_txt = SSD1306_WHITE;
ColorVal UIColor::primary_txt = SSD1306_WHITE;
ColorVal UIColor::secondary_txt = SSD1306_WHITE;
ColorVal UIColor::warning_txt = SSD1306_WHITE;
ColorVal UIColor::popup_bkg = SSD1306_BLACK;
ColorVal UIColor::popup_txt = SSD1306_WHITE;
ColorVal UIColor::corp_blue = SSD1306_WHITE;

bool SSD1306Display::begin() {
  if (!_isOn) {
    if (_peripher_power) {
      _peripher_power->claim();
      delay(20); // Allow Vext P-MOSFET & OLED rail to stabilize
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
  bool ok = display.begin(SSD1306_SWITCHCAPVCC, DISPLAY_ADDRESS, true, false) && i2c_probe(Wire, DISPLAY_ADDRESS);
  if (ok) {
    display.ssd1306_command(SSD1306_SETCONTRAST);
    display.ssd1306_command(_contrast);
  }
  return ok;
}

void SSD1306Display::setContrast(uint8_t c) {
  if (_contrast == c) return;
  _contrast = c;
  if (_isOn) {
    display.ssd1306_command(SSD1306_SETCONTRAST);
    display.ssd1306_command(_contrast);
  }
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
    _peripher_power->release(); // Cuts Vext rail completely
  }
  _isOn = false;
}

void SSD1306Display::clear() {
  display.clearDisplay();
  display.display();
}

void SSD1306Display::startFrame(ColorVal bkg) {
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

void SSD1306Display::setColor(ColorVal c) {
  _color = c ? SSD1306_WHITE : SSD1306_BLACK;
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

void SSD1306Display::printWordWrap(const char* str, int max_width) {
  printWordWrapPaged(str, max_width, 0, 8);
}

int SSD1306Display::printWordWrapPaged(const char* str, int max_width, int page_index, int max_lines) {
  if (!str || max_lines <= 0) return 1;
  char win_buf[256];
  utf8ToWin1251(win_buf, str, sizeof(win_buf));

  const int startX = _cursorX;
  const int charW = 6 * _textSize;
  const int lineH = (_textSize == 1) ? 9 : (8 * _textSize + 2);
  int maxCols = (max_width > charW) ? (max_width / charW) : 1;

  // Split into wrapped lines (up to 16 lines)
  size_t lineStarts[16];
  size_t lineEnds[16];
  int totalLines = 0;

  size_t i = 0;
  size_t n = strlen(win_buf);
  while (i < n && totalLines < 16) {
    while (i < n && win_buf[i] == ' ') i++;
    if (i >= n) break;
    if (win_buf[i] == '\n') {
      lineStarts[totalLines] = i;
      lineEnds[totalLines] = i;
      totalLines++;
      i++;
      continue;
    }

    size_t lineEnd = i;
    size_t lastBreak = 0;
    int cols = 0;
    while (lineEnd < n && win_buf[lineEnd] != '\n' && cols < maxCols) {
      if (win_buf[lineEnd] == ' ') lastBreak = lineEnd;
      lineEnd++;
      cols++;
    }
    size_t takeEnd = lineEnd;
    if (lineEnd < n && win_buf[lineEnd] != '\n' && win_buf[lineEnd] != ' ' && lastBreak > i) {
      takeEnd = lastBreak;
    }

    lineStarts[totalLines] = i;
    lineEnds[totalLines] = takeEnd;
    totalLines++;

    i = takeEnd;
    if (i < n && win_buf[i] == '\n') i++;
  }

  int totalPages = (totalLines + max_lines - 1) / max_lines;
  if (totalPages < 1) totalPages = 1;
  if (page_index < 0) page_index = 0;
  if (page_index >= totalPages) page_index = totalPages - 1;

  int firstLine = page_index * max_lines;
  int endLine = firstLine + max_lines;
  if (endLine > totalLines) endLine = totalLines;

  for (int l = firstLine; l < endLine && _cursorY + 7 * _textSize <= height(); l++) {
    int x = startX;
    for (size_t k = lineStarts[l]; k < lineEnds[l]; k++) {
      drawWin1251Glyph(x, _cursorY, (uint8_t)win_buf[k], _color, _textSize);
      x += charW;
    }
    _cursorX = startX;
    _cursorY += lineH;
  }
  display.setCursor(_cursorX, _cursorY);
  return totalPages;
}

void SSD1306Display::translateUTF8ToBlocks(char* dest, const char* src, size_t dest_size) {
  sanitizeUtf8KeepCyrillic(dest, src, dest_size);
}

void SSD1306Display::drawTextEllipsized(int x, int y, int max_width, const char* str) {
  if (!str) return;
  char win_buf[256];
  size_t len = utf8ToWin1251(win_buf, str, sizeof(win_buf));
  const int charW = 6 * _textSize;
  if ((int)len * charW <= max_width) {
    setCursor(x, y);
    printWin1251(win_buf);
    return;
  }
  int maxChars = max_width / charW;
  if (maxChars <= 2) {
    win_buf[maxChars > 0 ? maxChars : 0] = 0;
  } else {
    win_buf[maxChars - 2] = '.';
    win_buf[maxChars - 1] = '.';
    win_buf[maxChars] = 0;
  }
  setCursor(x, y);
  printWin1251(win_buf);
}

void SSD1306Display::fillRect(int x, int y, int w, int h) {
  display.fillRect(x, y, w, h, _color);
}

void SSD1306Display::drawRect(int x, int y, int w, int h) {
  display.drawRect(x, y, w, h, _color);
}

void SSD1306Display::drawXbm(int x, int y, const uint8_t* bits, int w, int h) {
  display.drawBitmap(x, y, bits, w, h, _color);
}

uint16_t SSD1306Display::getTextWidth(const char* str) {
  if (!str) return 0;
  char win_buf[256];
  size_t max_line = 0, cur = 0;
  utf8ToWin1251(win_buf, str, sizeof(win_buf));
  for (size_t i = 0; win_buf[i] != 0; i++) {
    if (win_buf[i] == '\n') {
      if (cur > max_line) max_line = cur;
      cur = 0;
    } else if (win_buf[i] != '\r') {
      cur++;
    }
  }
  if (cur > max_line) max_line = cur;
  return (uint16_t)(max_line * 6 * _textSize);
}

void SSD1306Display::endFrame() {
  display.display();
}
