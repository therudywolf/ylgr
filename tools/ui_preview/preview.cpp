// Host-side renderer of the REAL firmware view code (CyberUI.h) on a mock 128x64 SSD1306.
// Text engine (UTF-8 -> Win1251, 5x8 Cyrillic font, Adafruit 5x7 ASCII) is copied from SSD1306Display.cpp.
// Build/run: python tools/ui_preview/render.py
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pgmspace.h>
#include <helpers/ui/DisplayDriver.h>

ColorVal UIColor::window_bkg = 0, UIColor::title_bkg = 0, UIColor::title_txt = 1, UIColor::primary_txt = 1,
         UIColor::secondary_txt = 1, UIColor::warning_txt = 1, UIColor::popup_bkg = 0, UIColor::popup_txt = 1,
         UIColor::corp_blue = 1;

#include <helpers/ui/CyrillicFont5x7.h>
#include "glcdfont.c"
#include "CyberUI.h"
#include "MeshWolfIcon.h"

static const char* g_out = ".";

class MockDisplay : public DisplayDriver {
public:
  uint8_t fb[64][128];
  int cx = 0, cy = 0, ts = 1;
  uint8_t col = 1;
  MockDisplay() : DisplayDriver(128, 64) { memset(fb, 0, sizeof(fb)); }

  void pixel(int x, int y, uint8_t c) { if (x >= 0 && x < 128 && y >= 0 && y < 64) fb[y][x] = c; }
  bool isOn() override { return true; }
  void turnOn() override {}
  void turnOff() override {}
  void clear() override { memset(fb, 0, sizeof(fb)); }
  void startFrame(ColorVal = 0) override { clear(); col = 1; ts = 1; cx = cy = 0; }
  void setTextSize(int s) override { ts = (s < 1) ? 1 : s; }
  void setColor(ColorVal c) override { col = c ? 1 : 0; }
  void setCursor(int x, int y) override { cx = x; cy = y; }
  void endFrame() override {}

  void fillRect(int x, int y, int w, int h) override {
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) pixel(x + i, y + j, col);
  }
  void drawRect(int x, int y, int w, int h) override {
    for (int i = 0; i < w; i++) { pixel(x + i, y, col); pixel(x + i, y + h - 1, col); }
    for (int j = 0; j < h; j++) { pixel(x, y + j, col); pixel(x + w - 1, y + j, col); }
  }
  void drawXbm(int x, int y, const uint8_t* bits, int w, int h) override {
    int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++)
      for (int i = 0; i < w; i++)
        if (bits[j * stride + i / 8] & (0x80 >> (i % 8))) pixel(x + i, y + j, col);
  }

  void glyph(int x, int y, uint8_t ch, int sz) {
    const uint8_t* cols;
    if (ch < 0xA0) cols = &font[(size_t)ch * 5];
    else cols = kWin1251Font5x8[ch - 0xA0];
    for (int c = 0; c < 5; c++) {
      uint8_t line = cols[c];
      for (int r = 0; r < 8; r++, line >>= 1)
        if (line & 1) for (int j = 0; j < sz; j++) for (int i = 0; i < sz; i++) pixel(x + c * sz + i, y + r * sz + j, col);
    }
  }
  void printWin(const char* s) {
    const int advX = 6 * ts, advY = 8 * ts + (ts == 1 ? 1 : 0);
    for (size_t i = 0; s[i]; i++) {
      uint8_t ch = (uint8_t)s[i];
      if (ch == '\r') continue;
      if (ch == '\n') { cx = 0; cy += advY; continue; }
      if (cx + 5 * ts > width()) { cx = 0; cy += advY; }
      if (cy >= height()) break;
      glyph(cx, cy, ch, ts);
      cx += advX;
    }
  }
  void print(const char* str) override {
    if (!str) return;
    char w[256];
    utf8ToWin1251(w, str, sizeof(w));
    printWin(w);
  }
  uint16_t getTextWidth(const char* str) override {
    if (!str) return 0;
    char w[256];
    utf8ToWin1251(w, str, sizeof(w));
    size_t mx = 0, cur = 0;
    for (size_t i = 0; w[i]; i++) {
      if (w[i] == '\n') { if (cur > mx) mx = cur; cur = 0; }
      else if (w[i] != '\r') cur++;
    }
    if (cur > mx) mx = cur;
    return (uint16_t)(mx * 6 * ts);
  }
  void drawTextEllipsized(int x, int y, int max_width, const char* str) override {
    if (!str) return;
    char w[256];
    size_t len = utf8ToWin1251(w, str, sizeof(w));
    const int charW = 6 * ts;
    if ((int)len * charW <= max_width) { setCursor(x, y); printWin(w); return; }
    int maxChars = max_width / charW;
    if (maxChars <= 2) w[maxChars > 0 ? maxChars : 0] = 0;
    else { w[maxChars - 2] = '.'; w[maxChars - 1] = '.'; w[maxChars] = 0; }
    setCursor(x, y);
    printWin(w);
  }
  int printWordWrapPaged(const char* str, int max_width, int page_index, int max_lines) override {
    if (!str || max_lines <= 0) return 1;
    char w[256];
    utf8ToWin1251(w, str, sizeof(w));
    const int startX = cx, charW = 6 * ts, lineH = (ts == 1) ? 9 : (8 * ts + 2);
    int maxCols = (max_width > charW) ? (max_width / charW) : 1;
    size_t ls[16], le[16];
    int total = 0;
    size_t i = 0, n = strlen(w);
    while (i < n && total < 16) {
      while (i < n && w[i] == ' ') i++;
      if (i >= n) break;
      if (w[i] == '\n') { ls[total] = le[total] = i; total++; i++; continue; }
      size_t e = i, lb = 0;
      int cols = 0;
      while (e < n && w[e] != '\n' && cols < maxCols) { if (w[e] == ' ') lb = e; e++; cols++; }
      size_t take = e;
      if (e < n && w[e] != '\n' && w[e] != ' ' && lb > i) take = lb;
      ls[total] = i; le[total] = take; total++;
      i = take;
      if (i < n && w[i] == '\n') i++;
    }
    int pages = (total + max_lines - 1) / max_lines;
    if (pages < 1) pages = 1;
    if (page_index >= pages) page_index = pages - 1;
    int first = page_index * max_lines, end = first + max_lines;
    if (end > total) end = total;
    for (int l = first; l < end && cy + 7 * ts <= height(); l++) {
      int x = startX;
      for (size_t k = ls[l]; k < le[l]; k++) { glyph(x, cy, (uint8_t)w[k], ts); x += charW; }
      cx = startX;
      cy += lineH;
    }
    return pages;
  }

  void dump(const char* name) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.txt", g_out, name);
    FILE* f = fopen(path, "w");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); return; }
    for (int y = 0; y < 64; y++) {
      for (int x = 0; x < 128; x++) fputc(fb[y][x] ? '1' : '0', f);
      fputc('\n', f);
    }
    fclose(f);
  }
};

// ------------------------------------------------------------------ scenarios (sample data only; geometry comes from CyberUI.h)
static void hdr(MockDisplay& d, const char* tab, const char* title, int pct, bool usb, int page, int pages, bool blink = false) {
  cyber::HeaderInfo h{tab, title, pct, usb, blink, page, pages};
  cyber::header(d, h);
}

static void scenHome(const char* name, int pct, bool usb, uint8_t ble, bool pa, bool mow, uint8_t kind, const char* line, bool blink) {
  MockDisplay d; d.startFrame();
  hdr(d, "ДОМ", "Lynx", pct, usb, 0, 7, blink);
  cyber::HomeView v{};
  strcpy(v.time, "21:47"); strcpy(v.date, "ЧТ 26.11"); v.ble = ble; strcpy(v.pin, "123456");
  v.paTurbo = pa; v.mowOk = mow; v.kind = kind; strcpy(v.line, line);
  if (kind == 1) strcpy(v.hint, "Уд:чит");
  strcpy(v.volt, "4.12В"); strcpy(v.est, "~18ч"); v.blink = blink;
  cyber::home(d, v);
  d.dump(name);
}

int main(int argc, char** argv) {
  if (argc > 1) g_out = argv[1];
  char buf[64];

  { MockDisplay d; d.startFrame(); cyber::boot(d, kMeshWolfIcon, kMeshWolfIconW, kMeshWolfIconH, "> ЗАГРУЗКА...", "> СБРОС: ПУСК x1 z0", "Ylgr v8.4.5"); d.dump("01_boot"); }
  const uint32_t ts[] = { 150, 450, 900, 1500, 2400 };
  for (int i = 0; i < 5; i++) {
    MockDisplay d; d.startFrame();
    cyber::SplashView s{kMeshWolfIcon, kMeshWolfIconW, kMeshWolfIconH, "Ylgr v8.4.5",
                        "> MOW 868.731 SF7 OK", "> СБРОС: ПУСК x1", "> КОНТАКТОВ: 24", ts[i]};
    cyber::splash(d, s);
    snprintf(buf, sizeof(buf), "02_splash_%d", i); d.dump(buf);
  }

  scenHome("03_home_idle",   87, false, 1, false, true,  0, "ШУМ -92  SNR +11.5", false);
  scenHome("04_home_unread", 100, true, 2, false, true,  1, "НОВОЕ ЛС: 2", false);
  scenHome("05_home_ack",    42, false, 0, true,  false, 2, "Жду ACK: Алиса К.", true);
  scenHome("06_home_low",    8,  false, 0, false, true,  4, "Нет ACK: Алиса К.", true);

  { // menu list
    static const char* items[9] = { "PA: ЭКО -> ТУРБО", "Маяк в сеть", "Поиск репитеров", "Профиль МСК: OK",
                                    "LED ЛС: НОЧЬ", "BLE: ВКЛ -> ВЫКЛ", "SOS в канал", "Выключить (Сон)", "< На Главную" };
    cyber::ListRow rows[9];
    for (int i = 0; i < 9; i++) rows[i] = { items[i], nullptr };
    for (int s = 0; s < 2; s++) {
      MockDisplay d; d.startFrame();
      hdr(d, "МЕНЮ", "", 87, false, 0, 0);
      cyber::list(d, rows, 9, s == 0 ? 3 : 8);
      cyber::footer(d, "1x:вниз Удерж:выбор");
      d.dump(s == 0 ? "07_menu_mid" : "08_menu_end");
    }
  }
  { // hub menu, last-but-one item
    static const char* items[9] = { "Пинг / Сводка", "Тест покр. (15с)", "Трасса SNR (2x)", "Wi-Fi статус хаба", "Переподкл. Wi-Fi",
                                    "LNA хаба: ВКЛ", "LNA хаба: ВЫКЛ", "Перезагрузить хаб", "< Назад" };
    cyber::ListRow rows[9];
    for (int i = 0; i < 9; i++) rows[i] = { items[i], nullptr };
    MockDisplay d; d.startFrame();
    hdr(d, "ХАБ", "пульт", 87, true, 0, 0);
    cyber::list(d, rows, 9, 7);
    cyber::footer(d, "1x:вниз Удерж:выбор");
    d.dump("09_hub_menu");
  }
  { // contacts list with right-aligned hops
    cyber::ListRow rows[5] = { {"*Алиса К.", "1х 2м"}, {"*Demo Hub", "0х 5с"}, {"MSK-Repeater-4", "3х 1ч"}, {"Боб", "? 2д"}, {"Test", "2х 9м"} };
    MockDisplay d; d.startFrame();
    hdr(d, "КОНТ", "(5)", 87, false, 0, 0);
    cyber::list(d, rows, 5, 1);
    cyber::footer(d, "1x:след Уд:действие");
    d.dump("10_contacts");
  }
  { // SYS diagnostics + MOW check
    cyber::KvRow a[4] = { {"СБРОС", "BROWN x3", 2}, {"ПРЕД.", "DSLEEP PANIC", 0}, {"UP", "3ч12м (был 14м)", 0}, {"ПИТ.", "USB 4.19В 182K", 0} };
    MockDisplay d; d.startFrame();
    hdr(d, "СИС", "диагн.", 100, true, 5, 7);
    cyber::kv(d, a, 4);
    cyber::footer(d, "Удерж:вид  1x:далее");
    d.dump("11_sys_diag");
    cyber::KvRow b[4] = { {"ЧАСТОТА", "868.731", 1}, {"BW SF CR", "62.5 7 7", 1}, {"ХЕШ ПУТИ", "1 байт", 2}, {"ПОЯС", "UTC+3", 1} };
    MockDisplay e; e.startFrame();
    hdr(e, "СИС", "МСК", 87, false, 5, 7);
    cyber::kv(e, b, 4);
    cyber::footer(e, "Удерж:применить МСК");
    e.dump("12_sys_mow");
  }
  { MockDisplay d; d.startFrame();   // top-level MENU summary page
    hdr(d, "МЕНЮ", "YLGR v8.4.5", 87, false, 6, 7);
    cyber::KvRow r[4] = { {"PA / TX", "ЭКО 16dBm", 0}, {"LED ЛС", "НОЧЬ", 0}, {"BLE", "ВКЛ", 0}, {"СОФТ", "Ylgr by RudyWolf", 0} };
    cyber::kv(d, r, 4);
    cyber::footer(d, "Удерж: открыть меню");
    d.dump("19_menu_page"); }
  { MockDisplay d; d.startFrame();   // SYS about page (_sys_view == 3)
    hdr(d, "СИС", "о софте", 100, true, 5, 7);
    cyber::KvRow r[4] = { {"СОФТ", "Ylgr v8.4.5", 0}, {"АВТОР", "by RudyWolf", 0}, {"БАЗА", "MeshCore 1.18.0+", 0}, {"ПЛАТА", "Heltec V4.2 PA", 0} };
    cyber::kv(d, r, 4);
    cyber::footer(d, "Удерж:вид  1x:далее");
    d.dump("21_sys_about"); }
  { MockDisplay d; d.startFrame();   // SYS battery page (_sys_view == 4): measured discharge
    hdr(d, "СИС", "батарея", 71, false, 5, 7);
    cyber::KvRow r[4] = { {"ПИТАНИЕ", "БАТАРЕЯ", 0}, {"НА БАТАРЕЕ", "5ч12м", 0}, {"ЗАРЯД", "87% > 71%", 0}, {"РАСХОД", "3.1%/ч 23ч", 0} };
    cyber::kv(d, r, 4);
    cyber::footer(d, "Удерж:вид  1x:далее");
    d.dump("22_sys_batt"); }
  { MockDisplay d; d.startFrame();   // SYS battery page right after unplugging / on a charger
    hdr(d, "СИС", "батарея", 100, true, 5, 7);
    cyber::KvRow r[4] = { {"ПИТАНИЕ", "ЗАРЯДКА", 0}, {"НА БАТАРЕЕ", "--", 0}, {"ЗАРЯД", "100%", 0}, {"РАСХОД", "--", 0} };
    cyber::kv(d, r, 4);
    cyber::footer(d, "Удерж:вид  1x:далее");
    d.dump("23_sys_batt_chg"); }
  { MockDisplay d; d.startFrame();
    hdr(d, "МЕНЮ", "выкл.", 87, false, 0, 0);
    cyber::confirm(d, "ВЫКЛЮЧИТЬ?", "Пейджер уйдёт в сон", "Разбудит кнопка", "Удерж:ДА  1x:отмена");
    d.dump("20_confirm_off"); }
  { MockDisplay d; d.startFrame();
    hdr(d, "СИС", "МСК", 87, false, 0, 0);
    cyber::confirm(d, "ПРОФИЛЬ МСК?", "868.731  SF7  CR7", "BW62.5 хеш2Б UTC+3", "Удерж:ДА  1x:отмена");
    d.dump("13_confirm_mow"); }
  { MockDisplay d; d.startFrame();
    hdr(d, "МЕНЮ", "профиль МСК", 87, false, 0, 0);
    cyber::confirm(d, "ПРОФИЛЬ МСК?", "868.731  SF7  CR7", "BW62.5 хеш2Б UTC+3", "Удерж:ДА  1x:отмена");
    d.dump("13_confirm_mow"); }
  { MockDisplay d; d.startFrame();
    hdr(d, "МЕНЮ", "SOS", 87, false, 0, 0);
    cyber::confirm(d, "ОТПРАВИТЬ SOS?", "Канал0 + избранные", "ТУРБО, до 3 попыток", "Удерж:SOS  1x:отмена");
    d.dump("14_confirm_sos"); }
  { MockDisplay d; d.startFrame();
    hdr(d, "ЛС", "личные+@", 87, false, 1, 7);
    cyber::empty(d, "// НЕТ СООБЩЕНИЙ", "(каналы скрыты)");
    cyber::footer(d, "Удерж: написать конт.");
    d.dump("15_inbox_empty"); }
  { // air page: text + spectrum + recents (composition mirrors UITask AIR page)
    int8_t ring[60];
    for (int i = 0; i < 60; i++) ring[i] = (int8_t)(-108 + (int)(14 * sin(i * 0.35)) + ((i % 11 == 0) ? 22 : 0));
    MockDisplay d; d.startFrame();
    hdr(d, "ЭФИР", "868.731", 87, false, 3, 7);
    d.setCursor(0, 17); d.print("Шум:-107 Пак/м:14");
    cyber::spectrum(d, ring, 60, 0);
    d.setCursor(0, 44); d.print("0х Demo Hub        5с");
    d.setCursor(0, 54); d.print("2х MSK-Repeater-4  1м");
    d.dump("16_air"); }
  { MockDisplay d; d.startFrame();
    hdr(d, "ЛС", "2/7 | 3м", 87, false, 0, 0);
    d.drawTextEllipsized(0, 15, 128, "[ЛС 1х] Алиса К.");
    d.setCursor(0, 25);
    d.printWordWrapPaged("Привет! Буду через 15 минут, выхожу из дома сейчас. Встретимся у входа, ок?", 128, 0, 3);
    cyber::footer(d, "1x:лист Уд:ответ");
    d.dump("17_archive"); }
  { MockDisplay d; d.startFrame();
    hdr(d, "ХАБ", "Demo 12с", 87, false, 4, 7);
    cyber::KvRow r[4] = { {"АПТАЙМ", "3ч12м Ош:0", 0}, {"RSSI", "-35 SNR+12.5", 0}, {"ШУМ/ПИТ", "-86 4.15В", 0}, {"RX/TX", "235/51", 0} };
    cyber::kv(d, r, 4);
    cyber::footer(d, "Удерж: пульт хаба");
    d.dump("18_hub"); }
  { MockDisplay d; d.startFrame();   // worst case: long uptime and compact 5-digit/6-digit counters
    hdr(d, "ХАБ", "Demo 12с", 87, false, 4, 7);
    cyber::KvRow r[4] = { {"АПТАЙМ", "12д05ч Ош:1.2k", 0}, {"RSSI", "-101 SNR-12.5", 0}, {"ШУМ/ПИТ", "-110 4.15В", 0}, {"RX/TX", "1.2M/456k", 0} };
    cyber::kv(d, r, 4);
    cyber::footer(d, "Удерж: пульт хаба");
    d.dump("18b_hub_big"); }
  { MockDisplay d; d.startFrame();   // coverage walk before the first reply
    hdr(d, "ХАБ", "Demo 12с", 87, false, 4, 7);
    cyber::KvRow r[4] = { {"АВТО", "0/1 --", 0}, {"RSSI", "--", 0}, {"ШУМ/ПИТ", "--", 0}, {"RX/TX", "--", 0} };
    cyber::kv(d, r, 4);
    cyber::footer(d, "Удерж: пульт / стоп");
    d.dump("18c_hub_walk"); }
  return 0;
}
