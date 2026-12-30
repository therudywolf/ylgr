#pragma once
// Ylgr / Eclipse. These views run unchanged on the OLED and in the PC preview.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <helpers/ui/DisplayDriver.h>
#include <helpers/YlgrPa.h>
#include "EclipseFrames.h"
#include "EclipseMotion.h"

namespace cyber {
constexpr int W = 128;
constexpr int H = 64;
inline void on(DisplayDriver& d) { d.setColor(UIColor::primary_txt); }
inline void off(DisplayDriver& d) { d.setColor(UIColor::window_bkg); }
inline void band(DisplayDriver& d, int x, int y, int w, int h) {
  d.fillRect(x, y + 1, w, h - 2);
  d.fillRect(x + 1, y, w - 2, h);
}
inline void slashes(DisplayDriver& d, int x, int y, int count) {
  for (int i = 0; i < count; ++i, x += 4)
    for (int j = 0; j < 7; ++j) d.fillRect(x + 2 - (j + 1) / 3, y + j, 1, 1);
}

// Fixed fields must never introduce a new line. Stop before a partial UTF-8 glyph.
inline void singleLine(char* out, size_t cap, const char* text, int limit = 21) {
  size_t used = 0;
  while (text && *text && limit-- > 0) {
    uint8_t b = (uint8_t)*text;
    size_t n = b < 128 ? 1 : b < 224 ? 2 : b < 240 ? 3 : 4;
    if (used + n >= cap || (b & 0xC0) == 0x80) break;
    for (size_t j = 1; j < n; ++j) {
      if (((uint8_t)text[j] & 0xC0) != 0x80) { out[used] = 0; return; }
    }
    if (b < 32) out[used++] = ' ';
    else { memcpy(out + used, text, n); used += n; }
    text += n;
  }
  out[used] = 0;
}
inline void fit(DisplayDriver& d, int x, int y, int width, const char* s) {
  if (!s || width < 6) return;
  char buf[90];
  singleLine(buf, sizeof(buf), s, 22);
  d.drawTextEllipsized(x, y, width, buf);
}
inline void center(DisplayDriver& d, int y, const char* s, int margin = 1) {
  char buf[90];
  singleLine(buf, sizeof(buf), s, 22);
  const int width = W - margin * 2;
  if (d.getTextWidth(buf) > width) fit(d, margin, y, width, buf);
  else d.drawTextCentered(W / 2, y, buf);
}
inline void pair(DisplayDriver& d, int y, const char* left, const char* right, int x = 2, int end = 126) {
  char value[90];
  singleLine(value, sizeof(value), right, 22);
  const int rw = d.getTextWidth(value);
  if (!rw) { fit(d, x, y, end - x, left); return; }
  if (rw + 9 > end - x) {
    fit(d, x, y, 34, left);
    fit(d, x + 36, y, end - x - 36, value);
    return;
  }
  fit(d, x, y, end - rw - x - 2, left);
  d.drawTextRightAlign(end, y, value);
}

inline void header(DisplayDriver& d, const char* tab, const char* title, int page = -1) {
  d.setTextSize(1);
  on(d);
  int tw = d.getTextWidth(tab) + 6;
  band(d, 0, 0, tw, 11);
  off(d);
  d.setCursor(3, 2);
  d.print(tab);
  on(d);
  int tx = tw + 4;
  if (page >= 0) {
    for (int i = 0; i < 7; ++i)
      d.fillRect(tx + 4 * i, i == page ? 3 : 5, 2, i == page ? 5 : 1);
    tx += 29;
  } else if (tx + 12 + d.getTextWidth(title) <= 126) {
    slashes(d, tx, 2, 2);
    tx += 12;
  }
  char safe[90];
  singleLine(safe, sizeof(safe), title, 22);
  if (d.getTextWidth(safe) > 126 - tx) fit(d, tx, 2, 126 - tx, safe);
  else d.drawTextRightAlign(126, 2, safe);
}
inline void footer(DisplayDriver& d, const char* hint) {
  on(d);
  d.setTextSize(1);
  d.fillRect(1, 52, 126, 1);
  center(d, 55, hint);
}

struct ListRow { const char* text; const char* right; };
inline void list(DisplayDriver& d, const ListRow* rows, int count, int sel, int visible = 3) {
  int first = sel - 1;
  if (first > count - visible) first = count - visible;
  if (first < 0) first = 0;
  d.setTextSize(1);
  for (int r = 0; r < visible && first + r < count; ++r) {
    const int idx = first + r;
    const int y = 16 + 12 * r;
    on(d);
    if (idx == sel) { band(d, 0, y - 2, 128, 11); off(d); }
    pair(d, y, rows[idx].text, rows[idx].right, 3);
  }
  on(d);
}
struct KvRow { const char* key; const char* val; uint8_t mark; };
inline void kv(DisplayDriver& d, const KvRow* rows, int count) {
  on(d);
  d.setTextSize(1);
  for (int i = 0; i < count; ++i) {
    const int y = count == 4 ? 13 + 10*i : 16 + 12*i;
    const bool warn = rows[i].mark == 2;
    if (warn) {
      band(d, 0, y - 1, W, 10);
      off(d);
      d.setCursor(2, y); d.print("!");
    }
    pair(d, y, rows[i].key, rows[i].val, warn ? 10 : 2);
    on(d);
  }
}

// The moon, mast and forest from the mockup, packed for drawBitmap.
inline void landscape(DisplayDriver& d) {
  static const uint8_t image[] PROGMEM = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x03, 0x00, 0x01, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x80, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x01, 0xc0, 0x00, 0x00, 0x00,
    0x20, 0x00, 0x00, 0x01, 0xe0, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xf0, 0x40, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xf0, 0x00, 0x00, 0x00,
    0x04, 0x00, 0x00, 0x00, 0xf0, 0x00, 0x00, 0x00,
    0x04, 0x00, 0x00, 0x01, 0xf8, 0x00, 0x10, 0x00,
    0x1f, 0x00, 0x00, 0x01, 0xf8, 0x10, 0x04, 0x00,
    0x04, 0x00, 0x00, 0x01, 0xf8, 0x22, 0x22, 0x00,
    0x04, 0x00, 0x00, 0x03, 0xf0, 0x25, 0xd2, 0x00,
    0x00, 0x00, 0x00, 0x07, 0xf0, 0x25, 0xd2, 0x00,
    0x00, 0x00, 0x00, 0x0f, 0xf0, 0x25, 0xd2, 0x00,
    0x00, 0x00, 0x0c, 0x7f, 0xe0, 0x22, 0xa2, 0x00,
    0x00, 0x80, 0x07, 0xff, 0xc0, 0x10, 0x84, 0x00,
    0x00, 0x00, 0x03, 0xff, 0x80, 0x00, 0x80, 0x00,
    0x00, 0x00, 0x01, 0xff, 0x00, 0x00, 0x80, 0x00,
    0x00, 0x00, 0x00, 0x38, 0x00, 0x0f, 0xf8, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x8a, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x88, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x0f, 0xf8, 0x00,
    0x00, 0x04, 0x00, 0x00, 0x00, 0x3f, 0xfe, 0x00,
    0x08, 0x04, 0x00, 0x00, 0x00, 0x04, 0x10, 0x00,
    0x00, 0x0e, 0x00, 0x00, 0x00, 0x04, 0x10, 0x00,
    0x08, 0x04, 0x00, 0x00, 0x00, 0x06, 0x28, 0x00,
    0x08, 0x0e, 0x00, 0x00, 0x00, 0x09, 0x48, 0x80,
    0x1c, 0x1f, 0x02, 0x00, 0x00, 0x08, 0x88, 0x80,
    0x08, 0x0e, 0x02, 0x00, 0x00, 0x09, 0x49, 0xc0,
    0x1c, 0x1f, 0x07, 0x04, 0x00, 0x0a, 0x24, 0x80,
    0x3e, 0x3f, 0x82, 0x04, 0x00, 0x14, 0x15, 0xc0,
    0x1c, 0x17, 0x07, 0x0e, 0x00, 0x18, 0x0f, 0xe0,
    0xbe, 0x7f, 0xaf, 0x84, 0x01, 0x30, 0x07, 0xc0,
    0x7f, 0x3f, 0x97, 0x0e, 0x04, 0x90, 0x03, 0xe0,
    0x2c, 0x96, 0x4b, 0x04, 0x12, 0x60, 0x02, 0x90,
    0x9a, 0x4d, 0x26, 0x96, 0x49, 0x20, 0x02, 0xc0,
  };
  on(d);
  d.drawXbm(68, 12, image, 60, 38);
}
inline void scene(DisplayDriver& d, const char* line1, const char* line2) {
  if (d.getTextWidth(line1) > 66 || d.getTextWidth(line2) > 66) {
    center(d, 19, line1);
    center(d, 32, line2);
    return;
  }
  landscape(d);
  fit(d, 2, 19, 66, line1);
  fit(d, 2, 32, 66, line2);
}
inline void note(DisplayDriver& d, const char* title, const char* body) {
  on(d);
  d.setTextSize(d.getTextWidth(title) <= 60 ? 2 : 1);
  center(d, 18, title);
  d.setTextSize(1);
  center(d, 38, body);
}
inline void confirm(DisplayDriver& d, const char* title, const char* l1, const char* l2, const char* hint) {
  on(d); d.setTextSize(1);
  center(d, 15, title); center(d, 27, l1); center(d, 39, l2);
  band(d, 0, 52, W, 12); off(d);
  center(d, 54, hint); on(d);
}
inline void spectrum(DisplayDriver& d, const int8_t* ring, int n, int head) {
  on(d);
  for (int i = 0; i < n; ++i) {
    int h = ((ring[(head+i)%n] + 122) * 13) / 62;
    if (h < 1) h = 1;
    if (h > 14) h = 14;
    const int x = 1 + i * 126 / n;
    d.fillRect(x, 40 - h, (i+1)*126/n - i*126/n - 1, h);
  }
}

inline void mail(DisplayDriver& d, int x, int y) {
  d.drawRect(x, y, 11, 8);
  for (int i = 1; i <= 5; ++i) {
    d.fillRect(x+i, y+(i*4+2)/5, 1, 1);
    d.fillRect(x+10-i, y+(i*4+2)/5, 1, 1);
  }
}

// The saved PA mode describes a policy, not measured output power.
// Keep the original Eco/Turbo values when cycling through Normal.
enum PaMode : uint8_t {
  PaEco = static_cast<uint8_t>(ylgr::PaMode::Eco),
  PaTurbo = static_cast<uint8_t>(ylgr::PaMode::Turbo),
  PaNormal = static_cast<uint8_t>(ylgr::PaMode::Normal)
};
inline uint8_t nextPaMode(uint8_t mode) {
  return ylgr::nextPa(mode);
}
inline const char* paName(uint8_t mode) {
  switch (mode) {
    case PaEco: return "ЭКО";
    case PaNormal: return "НОРМАЛ";
    case PaTurbo: return "ТУРБО";
    default: return "?";
  }
}
constexpr const char* kPaError = "Ошибка режима PA";
inline const char* paAlert(uint8_t mode) {
  switch (mode) {
    case PaEco: return "ЭКО: PA только SOS";
    case PaNormal: return "НОРМАЛ: PA авто";
    case PaTurbo: return "ТУРБО: PA всегда";
    default: return kPaError;
  }
}

struct HomeView {
  const char* ble;
  int pct;
  const char* card;
  const char* detail;
  const char* lower;
  const char* bottom;
  const char* sender;
  bool mention;
  uint32_t elapsed;
  bool canRead;
  uint8_t paMode;
};
inline void wolf(DisplayDriver& d, uint32_t age, int rows = 62) {
  on(d);
  if (rows > 0) d.drawXbm(70, 1, eclipse::frames[eclipse::pose(age)], 58, rows);
}
inline void home(DisplayDriver& d, const HomeView& v) {
  d.setTextSize(1);
  wolf(d, v.elapsed);
  static const uint8_t bt[] PROGMEM = {0x10,0x1C,0x92,0x54,0x38,0x10,0x38,0x54,0x92,0x1C,0x10};
  d.drawXbm(2, 0, bt, 7, 11);
  fit(d, 11, 2, 31, v.ble);
  char pct[8];
  snprintf(pct, sizeof(pct), "%d%%", v.pct);
  d.drawTextRightAlign(67, 2, pct);

  if (v.elapsed < 2920) {
    band(d, 1, 14, 66, 14);
    off(d); mail(d, 5, 17);
    d.setCursor(19, 17); d.print(v.mention ? "НОВ. ТЕГ" : "НОВОЕ ЛС");
    on(d);
    if (v.elapsed >= 230) {
      // Preserve mixed-case names. Large type only when the full name fits.
      const bool large = d.getTextWidth(v.sender) <= 30;
      d.setTextSize(large ? 2 : 1);
      fit(d, 3, large ? 32 : 35, 65, v.sender);
      d.setTextSize(1);
    }
    if (v.elapsed >= 440) {
      d.fillRect(1, 50, 65, 1);
      fit(d, 2, 54, 66, v.canRead ? "Уд: читать" : "В архиве");
    }
    return;
  }
  band(d, 1, 14, 66, 12);
  off(d); fit(d, 4, 16, 60, v.card);
  on(d); fit(d, 2, 28, 66, v.detail);
  fit(d, 2, 37, 66, v.lower);
  fit(d, 2, 46, 18, "PA");
  fit(d, 20, 46, 48, paName(v.paMode));
  fit(d, 2, 55, 66, v.bottom);
}

inline void popup(DisplayDriver& d, const char* title, const char* text, bool incoming = false) {
  d.setTextSize(1);
  off(d); d.fillRect(0, 11, W, 43);
  on(d); band(d, 1, 14, 126, 37);
  off(d); band(d, 2, 15, 124, 35);
  on(d); band(d, 3, 16, 122, 13);
  off(d);
  if (incoming) mail(d, 7, 18);
  else slashes(d, 8, 19, 2);
  center(d, 19, title, 19);
  on(d); center(d, 36, text, 5);
}
inline void sos(DisplayDriver& d, const char* state, const char* headline, const char* detail) {
  d.startFrame();
  d.setTextSize(1);
  on(d); band(d, 0, 0, W, 12);
  off(d); pair(d, 2, "!! SOS", state, 4, 124);
  on(d); note(d, headline, detail);
  d.fillRect(1, 53, 126, 1);
  slashes(d, 58, 56, 3);
}
inline void alert(DisplayDriver& d, const char* text) {
  if (strncmp(text, "[ЛС] ", strlen("[ЛС] ")) == 0)
    popup(d, "НОВОЕ ЛС", text + strlen("[ЛС] "), true);
  else if (strncmp(text, "[@ТЕГ] ", strlen("[@ТЕГ] ")) == 0)
    popup(d, "УПОМИНАНИЕ", text + strlen("[@ТЕГ] "), true);
  else if (strncmp(text, "SOS итог: ", strlen("SOS итог: ")) == 0)
    sos(d, "ИТОГ", text + strlen("SOS итог: "), "Ответы узлов");
  else if (strcmp(text, "SOS: нет ACK") == 0)
    sos(d, "ИТОГ", "НЕТ ACK", "Доставка неизвестна");
  else if (strcmp(text, "SOS в очереди") == 0)
    sos(d, "ОЧЕРЕДЬ", "В ОЧЕРЕДИ", "Жду подтверждения");
  else if (strcmp(text, "SOS: канал в очереди") == 0)
    sos(d, "КАНАЛ", "В ОЧЕРЕДИ", "Без адресного ACK");
  else if (strcmp(text, "Ошибка SOS") == 0)
    sos(d, "СБОЙ", "ОШИБКА", "Не удалось отправить");
  else if (strncmp(text, "SOS: ACK ", 9) == 0)
    sos(d, "СЕАНС", text + 5, "Жду ответов");
  else if (strcmp(text, "SOS: повтор ЛС 30с") == 0)
    sos(d, "ОЧЕРЕДЬ", "ПОВТОР", "ЛС через 30 с");
  else if (strcmp(text, "SOS уже запущен") == 0)
    sos(d, "СЕАНС", "УЖЕ ИДЁТ", "Повтор не запущен");
  else if (strncmp(text, "SOS", 3) == 0)
    sos(d, "СЕАНС", "SOS", text);
  else popup(d, "YLGR", text);
}

inline void powerDown(DisplayDriver& d) {
  d.startFrame(); d.setTextSize(1); on(d);
  wolf(d, 0);
  fit(d, 2, 15, 66, "Ухожу в сон");
  fit(d, 2, 34, 66, "Отпусти");
  fit(d, 2, 45, 66, "кнопку");
}
inline void flatBattery(DisplayDriver& d) {
  header(d, "ПИТАНИЕ", "!");
  d.drawRect(56, 16, 14, 8);
  d.fillRect(70, 18, 2, 4);
  d.fillRect(58, 18, 2, 4);
  center(d, 30, "Батарея разряжена");
  center(d, 43, "Ухожу в сон...");
}
inline int message(DisplayDriver& d, const char* from, const char* age, const char* text,
                   int page, int lines) {
  pair(d, 13, from, age);
  d.setCursor(2, 24);
  return d.printWordWrapPaged(text, 126, page, lines);
}
inline int cliReply(DisplayDriver& d, const char* text, int page) {
  d.setCursor(2, 14);
  const int pages = d.printWordWrapPaged(text, 126, page, 4);
  footer(d, pages > 1 ? "1x лист  2x назад" : "2x назад");
  return pages;
}

inline const char* shortVerTag(const char* ver) {
  return strncmp(ver, "Ylgr ", 5) == 0 ? ver + 5 : ver;
}
inline void storageNotice(DisplayDriver& d, const char* ver, const char* code,
                          const char* text, const char* hint) {
  d.startFrame();
  d.setTextSize(1);
  on(d);
  center(d, 1, ver);
  popup(d, code, text);
  footer(d, hint);
}
inline void boot(DisplayDriver& d, const char* reset, const char* ver) {
  landscape(d);
  d.setTextSize(2); d.setCursor(2, 1); d.print("YLGR");
  d.setTextSize(1);
  fit(d, 2, 20, 66, shortVerTag(ver));
  fit(d, 2, 35, 66, "Загрузка...");
  footer(d, reset);
}
inline void typed(DisplayDriver& d, int y, const char* text, uint32_t ms, uint32_t start) {
  if (ms < start) return;
  const int n = (ms - start) / 24;
  char buf[48];
  singleLine(buf, sizeof(buf), text, n < 11 ? n : 11);
  fit(d, 2, y, 66, buf);
  const int width = d.getTextWidth(buf);
  if (width <= 60 && strlen(buf) < strlen(text)) d.fillRect(2 + width, y, 5, 7);
}
inline void splash(DisplayDriver& d, const char* ver, const char* radio,
                   const char* reset, const char* contacts, uint32_t ms) {
  wolf(d, 0, ms >= 550 ? 62 : int(ms * 62 / 550));
  d.setTextSize(2); d.setCursor(2, 3); d.print("YLGR");
  d.setTextSize(1);
  if (ms >= 300) fit(d, 2, 21, 66, shortVerTag(ver));
  typed(d, 32, radio, ms, 450);
  typed(d, 42, reset, ms, 1150);
  typed(d, 52, contacts, ms, 1850);
}

// Keep the actual labels, value widths and action order shared with the host.
static const char* kQuickTemplates[] = {
  "На связи?",
  "ОК, принял!",
  "Буду через 15 мин",
  "Я на месте / дома",
  "Выхожу",
  "Перезвони",
  "Где ты?",
  "Проверка связи",
  "Повтори, пожалуйста",
  "Слышу хорошо",
  "Связь слабая",
  "Задержусь",
  "Жду здесь",
  "Всё в порядке",
  "SOS! Нужна помощь"
};
constexpr int kQuickTemplateCount = sizeof(kQuickTemplates) / sizeof(kQuickTemplates[0]);
constexpr int kMenuItems = 14;
constexpr int kHubMenuItems = 9;
inline void picker(DisplayDriver& d, const char* title, const ListRow* rows, int count, int idx) {
  char page[16];
  snprintf(page, sizeof(page), "%02d/%02d", idx + 1, count);
  header(d, title, page);
  list(d, rows, count, idx);
  footer(d, "1x вниз  Уд выбор");
}
inline void menu(DisplayDriver& d, int idx, uint8_t paMode, bool mow, int led, bool ble,
                 unsigned seconds, bool keepOn, bool window) {
  static const char* modes[] = {"ВКЛ", "НОЧЬ", "ВЫКЛ"};
  char timeout[16];
  snprintf(timeout, sizeof(timeout), "%u с", seconds);
  char pa[32];
  snprintf(pa, sizeof(pa), "%s > %s", paName(paMode), paName(nextPaMode(paMode)));
  const ListRow rows[] = {
    {"PA", pa},
    {"Маяк в сеть", nullptr}, {"Поиск репитеров", nullptr},
    {"Профиль МСК", mow ? "OK" : "!!"}, {"LED для ЛС", modes[led % 3]},
    {"BLE", ble ? "ВКЛ > ВЫКЛ" : "ВЫКЛ > ВКЛ"},
    {"! SOS", nullptr}, {"Экран", timeout}, {"На USB всегда", keepOn ? "ДА" : "НЕТ"},
    {"Окно BLE 10м", window ? "ВКЛ" : "ВЫКЛ"}, {"Выключить (сон)", nullptr},
    {"Система", nullptr}, {"Сценарий", nullptr}, {"< На главную", nullptr}
  };
  static_assert(sizeof(rows) / sizeof(rows[0]) == kMenuItems, "Menu index mismatch");
  picker(d, "МЕНЮ", rows, kMenuItems, idx);
}

constexpr int kToolCount = 9;
inline void tools(DisplayDriver& d, int idx, bool walk) {
  const ListRow rows[] = {
    {"Мой репитер", nullptr}, {"Выбор репитера", nullptr},
    {walk ? "Стоп теста" : "Тест покрытия", walk ? nullptr : "15с"},
    {"Поиск репитеров", nullptr}, {"Недавние пакеты", nullptr},
    {"Маяк в сеть", nullptr}, {"! SOS", nullptr}, {"MeshCoreTel / MOW", nullptr},
    {"< Домой", nullptr}
  };
  static_assert(sizeof(rows) / sizeof(rows[0]) == kToolCount, "Tools index mismatch");
  picker(d, "СЕРВИС", rows, kToolCount, idx);
}
inline const char* profileName(unsigned id) {
  return id == 1 ? "Автономно" : id == 2 ? "Покрытие" : "С телефоном";
}
inline void profiles(DisplayDriver& d, int current, int idx) {
  header(d, "РЕЖИМ", idx ? "BLE выкл" : "BLE вкл");
  const ListRow rows[] = {
    {profileName(0), current == 0 ? "*" : nullptr},
    {profileName(1), current == 1 ? "*" : nullptr},
    {profileName(2), current == 2 ? "*" : nullptr}
  };
  list(d, rows, 3, idx);
  footer(d, "1x вниз  Уд выбрать");
}
inline void mowInfo(DisplayDriver& d, bool routes, bool matches) {
  header(d, "MOW", routes ? "2/2" : "1/2");
  const KvRow preset[] = {
    {"МГц", "868.731", 0}, {"BW кГц", "62.5", 0},
    {"SF7", "CR 4/7", 0}, {"Хеш 2Б", matches ? "МСК OK" : "Проверить", uint8_t(matches ? 0 : 2)}
  };
  const KvRow hints[] = {
    {"FLOOD", "Наблюдения", 0}, {"DIRECT", "Задан путь", 0},
    {"Карта", "В интернете", 0}, {"Сайт", "meshcoretel.ru", 0}
  };
  kv(d, routes ? hints : preset, 4);
  footer(d, "1x лист  Уд профиль");
}
inline void remote(DisplayDriver& d, int idx, bool walk, bool admin = true) {
  if (!admin) {
    const ListRow probes[] = {
      {"Проба LoRa", nullptr}, {walk ? "Стоп теста" : "Тест покрытия", walk ? nullptr : "15с"},
      {"Трасса SNR", nullptr}, {"< Назад", nullptr}
    };
    picker(d, "ПРОБЫ", probes, 4, idx);
    return;
  }
  const ListRow rows[] = {
    {"Пинг / сводка", nullptr}, {walk ? "Стоп теста" : "Тест покрытия", walk ? nullptr : "15с"},
    {"Трасса SNR (2x)", nullptr}, {"Статус Wi-Fi", nullptr}, {"Переподкл. Wi-Fi", nullptr},
    {"Включить LNA", nullptr}, {"Выключить LNA", nullptr},
    {"Перезагрузить хаб", nullptr}, {"< Назад", nullptr}
  };
  static_assert(sizeof(rows) / sizeof(rows[0]) == kHubMenuItems, "Remote index mismatch");
  picker(d, "ПУЛЬТ", rows, kHubMenuItems, idx);
}
inline void actions(DisplayDriver& d, const char* name, int idx) {
  header(d, "КОНТ", name);
  const ListRow rows[] = {
    {"Написать шаблон", nullptr}, {"Трасса / маршрут", nullptr},
    {"Сбросить маршрут", nullptr}, {"< К списку", nullptr}
  };
  list(d, rows, 4, idx);
  footer(d, "1x вниз  Уд выбор");
}
inline void replies(DisplayDriver& d, const char* target, int idx) {
  header(d, "ОТВЕТ", target);
  ListRow rows[kQuickTemplateCount];
  for (int i = 0; i < kQuickTemplateCount; ++i) rows[i] = {kQuickTemplates[i], nullptr};
  list(d, rows, kQuickTemplateCount, idx);
  footer(d, idx == kQuickTemplateCount - 1 ? "Только текст SOS" : "1x фраза  Уд слать");
}
enum class Dialog { Mow, Reboot, Sos, Power };
inline void dialog(DisplayDriver& d, Dialog what) {
  const char* yes = "1x отмена  Уд ДА";
  switch (what) {
    case Dialog::Mow:
      header(d, "МСК", "ПОДТВЕРДИТЬ");
      confirm(d, "Применить профиль?", "868.731 МГц  SF7", "BW62.5 CR7 2Б UTC+3", yes);
      break;
    case Dialog::Reboot:
      header(d, "ХАБ", "ПОДТВЕРДИТЬ");
      confirm(d, "Перезагрузить хаб?", "Хаб будет недоступен", "около минуты", yes);
      break;
    case Dialog::Sos:
      header(d, "SOS", "ПОДТВЕРДИТЬ");
      confirm(d, "Отправить SOS?", "Канал 0 + избранные", "ТУРБО  до 3 попыток", "1x отмена  Уд SOS");
      break;
    case Dialog::Power:
      header(d, "СОН", "ПОДТВЕРДИТЬ");
      confirm(d, "Выключить пейджер?", "Переход в сон", "Разбудит кнопка", yes);
      break;
  }
}
inline void trace(DisplayDriver& d, const char* name, bool waiting, bool result, bool direct,
                  uint32_t elapsed, uint8_t hops, const int8_t* snr, const uint8_t* hashes,
                  int8_t last, uint8_t hashBytes = 1) {
  header(d, "ТРАССА", name);
  if (hashBytes < 1 || hashBytes > (direct ? 2 : 3)) {
    note(d, "Ошибка трассы", "Размер хеша");
    footer(d, "2x назад");
    return;
  }
  char value[32];
  if (waiting) {
    snprintf(value, sizeof(value), "Жду %lu с", (unsigned long)(elapsed / 1000));
    scene(d, direct ? "Замер SNR" : "Ищу путь", value);
    footer(d, "2x назад");
    return;
  }
  if (!result) {
    note(d, "НЕТ ОТВЕТА", "Маршрут неизвестен");
  } else {
    snprintf(value, sizeof(value), "%lu мс", (unsigned long)elapsed);
    pair(d, 13, direct ? "Отклик" : "Найден", value);
    if (!direct) {
      if (hops == 0) center(d, 31, "Прямая связь");
      else {
        snprintf(value, sizeof(value), "%u", (unsigned)hops);
        pair(d, 26, "Переходы", value);
        int pos = 0;
        const int shown = hashBytes == 1 ? 5 : hashBytes == 2 ? 3 : 2;
        for (int i = 0; i < hops && i < shown; ++i) {
          if (i) { value[pos++] = '-'; value[pos++] = '>'; }
          for (int j = 0; j < hashBytes; ++j)
            pos += snprintf(value + pos, sizeof(value) - pos, "%02X", hashes[i * hashBytes + j]);
        }
        if (hops > shown) strcpy(value + pos, "...");
        center(d, 40, value);
      }
    } else {
      for (int i = 0; i < hops && i < 2; ++i) {
        char label[18];
        const int pos = hops == 1 ? snprintf(label, sizeof(label), "Туда ") :
                                   snprintf(label, sizeof(label), "%02d  ", i + 1);
        for (int j = 0; j < hashBytes; ++j)
          snprintf(label + pos + 2*j, 3, "%02X", hashes[i * hashBytes + j]);
        snprintf(value, sizeof(value), "%+.1f дБ", snr[i] / 4.0);
        pair(d, 23 + 10 * i, label, value);
      }
      snprintf(value, sizeof(value), "%+.1f дБ", last / 4.0);
      pair(d, 43, hops == 1 ? "Обратно" : "На входе", value);
    }
  }
  footer(d, "Уд повтор  2x назад");
}

} // namespace cyber
