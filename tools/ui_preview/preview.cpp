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
#include "AirView.h"
#include "EclipseState.h"
#include "PagerModes.h"

static const char* g_out = ".";

class MockDisplay : public DisplayDriver {
public:
  uint8_t fb[64][128];
  int cx = 0, cy = 0, ts = 1;
  uint8_t col = 1;
  MockDisplay() : DisplayDriver(128, 64) { memset(fb, 0, sizeof(fb)); }

  void pixel(int x, int y, uint8_t c) { if (x < 0 || x >= 128 || y < 0 || y >= 64) {
      fprintf(stderr, "Out-of-bounds pixel %d,%d\n", x, y);
      exit(2);
    }
    fb[y][x] = c; }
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
      if (cx + 5 * ts > width()) { fprintf(stderr, "Implicit text wrap at %d,%d\n", cx, cy); exit(3); }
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
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(4); }
    for (int y = 0; y < 64; y++) {
      for (int x = 0; x < 128; x++) fputc(fb[y][x] ? '1' : '0', f);
      fputc('\n', f);
    }
    if (fclose(f)) exit(4);
  }
};

// Fixtures use synthetic data only. Coordinates, typography, animation and
// overflow handling come from the firmware. Legacy aliases feed demo_sheet.py.
using namespace cyber;
static constexpr const char* version = "Ylgr v9.0.4";
static const HomeView idle{"СВЯЗЬ",87,"RX 12с","5 пак/мин","Холм","MOW 21:47","СЕВЕР",false,UINT32_MAX,true,PaEco};
static const HomeView unread{"СВЯЗЬ",87,"ЛС 1  @0","СЕВЕР","Холм","MOW 21:47","СЕВЕР",false,UINT32_MAX,true,PaEco};

static void drawHome(MockDisplay& d, HomeView v, uint32_t elapsed = UINT32_MAX) {
  d.startFrame();
  v.elapsed = elapsed;
  home(d,v);
}

static void bootScene(MockDisplay& d, int ms, bool mismatch = false) {
  d.startFrame();
  if (ms < 0) boot(d, "> СБРОС: USB x3 z42", version);
  else splash(d,version,mismatch ? "РАДИО! SF9" : "MOW  SF7","USB x3","КОНТ 12",ms);
}

static void animate(MockDisplay& d) {
  char name[64];
  bootScene(d,-1);
  d.dump("anim_boot_00000");
  for (int ms = 0; ms <= 2800; ms += 100) {
    bootScene(d,ms);
    snprintf(name,sizeof(name),"anim_boot_%05d",500+ms);
    d.dump(name);
  }
  drawHome(d,idle);
  d.dump("anim_boot_03300");
  d.dump("anim_home_00000");
  uint32_t ms = 0;
  for (;;) {
    drawHome(d,unread,ms);
    const auto* bits = eclipse::frames[eclipse::pose(ms)];
    for (int y=0; y<62; ++y) for (int x=0; x<58; ++x) {
      if (d.fb[y+1][x+70] != !!(bits[y*8+x/8] & (128>>(x%8)))) {
        fprintf(stderr,"Wolf or text crossing x=70 at %lu ms\n",(unsigned long)ms);
        exit(5);
      }
    }
    snprintf(name,sizeof(name),"anim_home_%05lu",(unsigned long)ms+1450);
    d.dump(name);
    uint32_t delay = eclipse::nextFrame(ms);
    if (!delay) break;
    ms += delay;
  }
}

int main(int argc, char** argv) {
  if (argc > 1) g_out = argv[1];
  MockDisplay d;
  animate(d);
  auto save=[&](const char* name, const char* alias=nullptr){
    d.dump(name);
    if (alias) d.dump(alias);
    d.startFrame();
  };
  bootScene(d,-1); save("01_01_power");
  bootScene(d,250); save("01_02_reveal");
  bootScene(d,950); save("01_03_radio");
  bootScene(d,1600); save("01_04_diagnostics");
  bootScene(d,2700); save("01_05_ready");
  bootScene(d,2700,true); save("01_06_mismatch");
  storageNotice(d,version,"SPIFFS","Запуск остановлен","Проверьте память"); save("01_07_hold");
  storageNotice(d,version,"KEY","Запуск остановлен","Проверьте память"); save("01_08_key");
  storageNotice(d,version,"BACKUP","Из резерва","Проверьте память"); save("01_09_backup");
  storageNotice(d,version,"NO MIRROR","Резерв неполный","Проверьте память"); save("01_10_mirror");
  storageNotice(d,version,"ПУСТАЯ ПАМЯТЬ","Создать ключ?","PRG 5 с и отпустить"); save("01_11_empty");

  drawHome(d,idle); save("02_01_idle","03_home_idle");
  auto v=idle;
  v.bottom="MOW --:--"; v.card="Нет RX"; v.detail="0 пак/мин";
  drawHome(d,v); save("02_02_no_clock");
  v=idle; v.ble="ПОИСК"; v.lower="PIN ******";
  drawHome(d,v); save("02_03_search");
  v=idle; v.ble="ВЫКЛ";
  drawHome(d,v); save("02_04_off");
  v.ble="СОН";
  drawHome(d,v); save("02_05_sleep");
  v.ble="ОКНО";v.lower="PIN ******";
  drawHome(d,v); save("02_06_window");
  v=idle;v.lower="USB";v.pct=100;
  drawHome(d,v); save("02_07_usb");
  v.lower="ЗАР";v.pct=61;
  drawHome(d,v); save("02_08_charging");
  v=idle;v.pct=8;v.lower="! 3.54В";v.bottom="MOW! 21:47";
  drawHome(d,v); save("02_09_low");
  drawHome(d,unread); save("02_10_direct","04_home_unread");
  v=unread;v.card="ЛС 0  @1";v.sender=v.detail="#ЛЕС";v.mention=true;
  drawHome(d,v,720); save("02_11_mention");
  v=unread;v.card="ЛС 2  @1";v.detail="Северный патруль";v.lower="ACK узла";v.bottom="842 мс";
  drawHome(d,v); save("02_12_mixed");
  v=idle;v.lower="Жду ACK";v.bottom="Север";
  drawHome(d,v); save("02_13_waiting");
  v.lower="Повтор";drawHome(d,v); save("02_14_retry");
  v.lower="ACK узла";v.bottom="842 мс";drawHome(d,v); save("02_15_delivered");
  v.lower="Нет ACK";v.bottom="Ветер";drawHome(d,v); save("02_16_missing");
  drawHome(d,unread,90); save("02_17_arrival");
  drawHome(d,unread,720); save("02_18_alert");
  drawHome(d,unread,1240); save("02_19_blink");
  drawHome(d,unread,3360); save("02_20_return");

  v=unread;v.sender="Северный патруль 12";drawHome(d,v,720);save("02_21_long_name");
  v=idle;v.lower="+ Репитер";drawHome(d,v);save("02_22_no_hub");
  v=idle;v.ble="ВЫКЛ";v.card="ЛС 0  @0";v.detail="RX 12с";v.lower="* Север";
  drawHome(d,v);save("02_23_standalone");
  v.detail="Нет RX";v.lower="Нет узлов";drawHome(d,v);save("02_24_no_contacts");
  v.card="RX 12с";v.detail="-104 dBm";v.lower="SNR -12.5";v.bottom="Холм";
  drawHome(d,v);save("02_25_coverage");
  v.card="Нет RX";v.detail="RSSI --";v.lower="SNR --";v.bottom="+ Репитер";
  drawHome(d,v);save("02_26_no_packets");

  auto tab=[&](ylgr::Page page,const char* name,const char* title,ylgr::Profile mode=ylgr::Phone){
    header(d,name,title,ylgr::positionOf(mode,page));
  };
  auto inbox=[&](const char* title="Новых 1"){tab(ylgr::INBOX,"ЛС",title);};
  inbox("Архив 0"); scene(d,"Нет личных","сообщений");footer(d,"Уд к контактам");save("03_01_empty");
  inbox();message(d,"[ЛС 1х] Север","1м","Уже у моста. Ты далеко от вышки?",0,2);
  footer(d,"Уд архив 12 и ответ");save("03_02_latest");
  inbox();message(d,"[@ #Лес]","4м","Ветер: @Ёж, проверь связь на обратном пути.",0,2);
  footer(d,"Уд архив 12 и ответ");save("03_03_mention");
  const char* text="Поверни у сосны, затем по тропе вдоль реки. На развилке держись левее. Жду у смотровой вышки.";
  for(int page=0;page<2;++page){
    const int n=message(d,"[ЛС] Север","6м",text,page,3);
    if(n!=2) return 6;
    header(d,"АРХИВ",page ? "2/12  2/2":"2/12  1/2");
    footer(d,page ? "1x след. Уд ответ":"1x лист  Уд ответ");
    save(page ? "03_05_next":"03_04_archive",page ? nullptr:"17_archive");
  }
  header(d,"АРХИВ","16/16  1/1");
  message(d,"[ЛС] Северный патруль 12","8м","Ёжик, как слышно? У меня всё хорошо.",0,3);
  footer(d,"1x след. Уд ответ");save("03_06_long_name");
  replies(d,"Север",1);save("03_07_templates_a");
  replies(d,"Север",4);save("03_08_templates_b");
  replies(d,"#Лес",7);save("03_09_templates_c");
  replies(d,"#Лес",10);save("03_10_templates_d");
  replies(d,"Северный патруль 12",13);save("03_11_templates_e");
  replies(d,"#Лес",kQuickTemplateCount-1);save("03_12_sos_text");
  inbox("Архив 0");scene(d,"Ошибка архива","Новые только в RAM");footer(d,"Уд к контактам");save("03_13_ram");
  header(d,"АРХИВ","1/1  1/1");message(d,"[ЛС] Север","1м","Уже у моста.",0,3);
  footer(d,"1x далее  Без ответа");save("03_14_no_reply");

  auto nodes=[&](){tab(ylgr::CONTACTS,"УЗЛЫ","");};
  nodes();scene(d,"Контактов","пока нет");footer(d,"Уд репитеры");save("04_01_empty");
  const ListRow contacts[]={{"*Север","1х 1м"},{"*Ветер","0х 4м"},{"Туман","? 12м"}};
  nodes();list(d,contacts,3,-1);footer(d,"Уд все контакты (12)");save("04_02_overview");
  const ListRow all[]={{"*Север","1х"},{"*Ветер","0х"},{"Туман","?"},{"Северный патруль 12","12х"}};
  header(d,"КОНТ","02/04");list(d,all,4,1);footer(d,"1x:след Уд:действие");save("04_03_list","10_contacts");
  actions(d,"Ветер",0);save("04_04_actions");
  actions(d,"Северный патруль 12",3);save("04_05_back");
  int8_t snr[]={26,-4,12};uint8_t hashes[]={0xa2,0xc4,0x6e};
  auto path=[&](bool wait,bool ok,bool direct,int hops){
    trace(d,"Север",wait,ok,direct,wait?3020:842,hops,snr,hashes,16);
  };
  path(true,false,false,0);save("04_06_waiting");
  path(false,true,true,1);save("04_07_direct");
  path(false,true,true,2);save("04_08_relay");
  path(false,true,false,3);save("04_09_found");
  path(false,true,false,0);save("04_10_nearby");
  path(false,false,false,0);save("04_11_timeout");
  nodes();list(d,contacts,2,-1,2);
  fit(d,0,41,128,"Жду ACK -> Север...");footer(d,"Уд все контакты (12)");save("04_12_ack");
  header(d,"КОНТ","00/00");scene(d,"Список","пуст");footer(d,"1x:след Уд:действие");save("04_13_empty_list");

  for(int mode=0;mode<2;++mode){
    tab(ylgr::AIR,"ЭФИР","868.731",mode ? ylgr::Coverage : ylgr::Phone);
    int8_t samples[60];
    for(int i=0;i<60;i++)samples[i]=mode?-121:-113+int(51*pow(fabs(sin(i*.23)),12)+9*sin(i*1.6));
    pair(d,14,mode?"-121 dBm":"-104 dBm",mode?"0 пак/м":"9 пак/м");
    spectrum(d,samples,60,0);
    if(!mode){
      pair(d,43,"ADV FLOOD","20 с");
    } else center(d,43,"Пока нет пакетов");
    pair(d,54,mode?"SNR --":"SNR +4.5","Уд скан");
    save(mode?"05_02_silent":"05_01_spectrum",mode?nullptr:"16_air");
  }
  auto scan=[&](){header(d,"СКАН","репитеры");footer(d,"1x:скан Уд:трасса");};
  scan();scene(d,"Слушаю","эфир...");save("05_03_scan");
  scan();note(d,"ТИШИНА","Никого не найдено");save("05_04_none");
  scan();pair(d,16,"Холм","+6/+4");pair(d,28,"Лесной перевал","+4/+3");pair(d,40,"Мост","-1/+2");save("05_05_results");
  YlgrAir air;
  YlgrAir::Cursor cursor;
  const uint32_t now=7200000;
  heard(d,air,cursor,now);save("05_06_empty");
  const uint8_t flood[]={0x11,0x42,0,0,0,0,0}; // ADV, two 2-byte hops
  const uint8_t direct[]={0x0e,0,0}; // ACK
  for(int i=0;i<YlgrAir::Capacity;++i)
    if(!air.push(flood,sizeof(flood),-12.5f,-104,now-(i==YlgrAir::Capacity-1 ? 20000 : 3700000)))return 8;
  cursor.open(air);
  if(!air.push(direct,sizeof(direct),4.25f,-91,now-3000) || cursor.index(air)!=1)return 8;
  heard(d,air,cursor,now);save("05_07_packets");
  cursor.enter(air);
  heard(d,air,cursor,now);save("05_08_flood");
  cursor.enter(air);
  for(int i=2;i<YlgrAir::Capacity;++i)cursor.next(air);
  heard(d,air,cursor,now);save("05_09_last");
  cursor.next(air);cursor.enter(air);
  heard(d,air,cursor,now);save("05_10_direct");

  auto hub=[&](const char* title,const char* hint){
    tab(ylgr::HUB,"ХАБ",title);if(hint)footer(d,hint);
  };
  hub("","Уд выбрать");note(d,"НЕ ВЫБРАН","Закрепи репитер");save("06_01_unset");
  hub("Холм","Уд пульт");scene(d,"Мой хаб","Управление");save("06_02_ready");
  hub("Холм",nullptr);scene(d,"Опрос...","По LoRa");save("06_03_waiting");
  hub("Холм","Уд пульт");scene(d,"Нет ответа","за 6 с");save("06_04_timeout");
  const KvRow stats[]={{"АПТАЙМ","12д05ч Ош:1.2k",0},{"RSSI","-101 SNR-12.5",0},
                       {"ШУМ/ПИТ","-110 4.15В",0},{"RX/TX","69.3k/20.4k",0}};
  hub("Холм 12с","Уд пульт");kv(d,stats,4);save("06_05_stats","18_hub");
  auto walk=[&](bool active,const char* counts,const char* range,const char* age,const char* result){
    hub("Холм",active?"Уд стоп  2x домой":"Уд пульт");
    const KvRow rows[]={{"Ответы",counts,0},{"RX dBm",range,0},{"Ответ",age,0},
                        {active?"Тест 15с":"Итог",result,0}};
    kv(d,rows,4);
  };
  walk(true,"0/1","--","--","Нет ответа");save("06_06_walking");
  walk(true,"8/9","-105..-84","3 с","-88 dBm");save("06_07_range");
  remote(d,1,false);save("06_08_remote_a");
  remote(d,4,false);save("06_09_remote_b");
  remote(d,7,true);save("06_10_remote_c");
  auto cliHeader=[&](){header(d,"ХАБ","Wi-Fi Хаба");};
  cliHeader();note(d,"ЗАПРОС","Жду ответ 3 с");footer(d,"2x назад");save("06_11_cli_wait");
  cliHeader();note(d,"НЕТ ОТВЕТА","Прошло 8 с");footer(d,"2x назад");save("06_12_cli_timeout");
  for(int page=0;page<2;page++){
    cliHeader();
    if(cliReply(d,"Wi-Fi: connected\nRSSI: -69 dBm\nChannel: 6\nMode: STA\nReconnects: 0\nPower save: off",page)!=2)return 7;
    save(page?"06_14_cli_next":"06_13_cli_reply");
  }
  header(d,"ХАБ","Ребут Хаба");cliReply(d,"Ребут отправлен",0);save("06_15_reboot_sent");

  remote(d,1,true);save("06_16_stop");
  walk(true,"0/1","--","--","Жду...");save("06_17_test_wait");
  walk(false,"8/9","-105..-84","8 с","-88 dBm");save("06_18_result");
  walk(false,"8/9","-105..-84","8 с","Прервано");save("06_19_interrupted");
  hub("","Уд выбрать");note(d,"НЕТ УЗЛА","Проверь контакты");save("06_20_missing");
  hub("Мост","Уд пробы");scene(d,"Репитер","Гость");save("06_21_guest");
  hub("Мост 12с","Уд пробы");kv(d,stats,4);save("06_22_guest_stats");
  hub("Лес","Уд пробы");scene(d,"Репитер","Без пульта");save("06_23_unknown");
  const KvRow probe[]={{"Ответ","Получен",0},{"RX здесь","-93 dBm",0},{"Доступ","Проба",0}};
  hub("Лес 12с","Уд пробы");kv(d,probe,3);save("06_24_probe");
  remote(d,0,false,false);save("06_25_probes");
  remote(d,2,true,false);save("06_26_guest_trace");
  const ListRow pins[]={{"*Холм","AABB11"},{"Лесной перевал","CCDD22"},{"Мост","EEFF33"},
                        {"Снять закреп",nullptr},{"Вернуть исходный",nullptr},{"< Назад",nullptr}};
  header(d,"РЕПИТЕР","2/6");list(d,pins,6,1);footer(d,"1x вниз  Уд выбор");save("06_27_pinned");
  header(d,"РЕПИТЕР","5/6");list(d,pins,6,4);footer(d,"1x вниз  Уд выбор");save("06_28_restore");
  header(d,"РЕПИТЕР","1/3");list(d,pins+3,3,0);footer(d,"Нет репитеров");save("06_29_empty");

  auto systemPage=[&](const char* title,const KvRow* r,const char* hint="Удерж:вид  1x:далее"){
    tab(ylgr::SYS,"СИС",title);kv(d,r,4);footer(d,hint);
  };
  for(int bad=0;bad<=1;bad++){
    const KvRow r[]={{"СБРОС",bad?"INT_WDT x4":"USB x3",uint8_t(1+bad)},
      {"ПРЕД.",bad?"PANIC USB":"POWER",0},{"UP","3ч (был 1ч)",0},{"ПИТ.","БАТ 4.08В 182K",0}};
    systemPage("диагн.",r);
    save(bad?"07_02_reset":"07_01_diag",bad?nullptr:"11_sys_diag");
  }
  for(int bad=0;bad<=1;bad++){
    const KvRow r[]={{"ЧАСТОТА","868.731",1},{"BW SF CR","62.5 7 7",1},
      {"ХЕШ ПУТИ",bad?"1Б":"2Б",uint8_t(1+bad)},{"ПОЯС","UTC+3",1}};
    systemPage("МСК",r,bad?"Удерж:применить МСК":"Удерж:вид  1x:далее");
    save(bad?"07_04_mismatch":"07_03_mow");
  }
  for(int bad=0;bad<=1;bad++){
    const KvRow r[]={{"СОН","312 / 42",0},{"ISR пред",bad?"260017":"1336",uint8_t(bad*2)},
     {"DIO1",bad?"4 / 1":"1 / 1",uint8_t(1+bad)},{"КУЧА","182K",0}};
    systemPage("сон/ISR",r,"сейчас / прошлый");save(bad?"07_06_irq":"07_05_sleep");
  }
  const KvRow about[]={{"СОФТ",version,0},{"АВТОР","by RudyWolf",0},{"БАЗА","MeshCore 1.18.0+",0},{"ПЛАТА","Heltec V4.2 PA",0}};
  systemPage("о софте",about);save("07_07_about");
  auto battery=[&](const char* supply,const char* dur,const char* pct,const char* rate,const char* name){
    const KvRow r[]={{"ПИТАНИЕ",supply,0},{"НА БАТАРЕЕ",dur,0},{"ЗАРЯД",pct,0},{"РАСХОД",rate,0}};
    systemPage("батарея",r);save(name);
  };
  battery("БАТАРЕЯ","4ч","95% > 87%","2.0%/ч 43ч","07_08_battery");
  battery("БАТАРЕЯ","--","87%","жду 2 мин","07_09_sampling");
  battery("БАТАРЕЯ","6м","87% > 87%","мало данных","07_10_small");
  battery("USB","--","87%","--","07_11_usb");
  battery("ЗАРЯДКА","--","87%","--","07_12_charge");

  tab(ylgr::MENU,"МЕНЮ",shortVerTag(version));
  const KvRow overview[]={{"Усилитель",paName(PaNormal),0},{"LED ЛС","НОЧЬ",0},{"BLE","СВЯЗЬ",0},{"Режим",profileName(ylgr::Phone),0}};
  kv(d,overview,4);footer(d,"Удерж: открыть меню");save("08_01_overview");
  menu(d,1,PaEco,true,1,true,30,false,true);save("08_02_radio");
  menu(d,4,PaEco,true,1,true,30,false,true);save("08_03_led","07_menu_mid");
  menu(d,7,PaEco,true,1,true,30,false,true);save("08_04_screen");
  menu(d,10,PaEco,true,1,true,30,false,true);save("08_05_window");
  menu(d,5,PaTurbo,false,2,false,300,true,false);save("08_07_disabled");
  menu(d,9,PaTurbo,false,2,false,300,true,false);save("08_08_always");
  menu(d,11,PaEco,true,1,true,30,false,true);save("08_09_system");
  menu(d,12,PaEco,true,1,true,30,false,true);save("08_10_mode");
  profiles(d,ylgr::Standalone,ylgr::Phone);save("08_11_phone");
  profiles(d,ylgr::Phone,ylgr::Standalone);save("08_12_standalone");
  profiles(d,ylgr::Coverage,ylgr::Coverage);save("08_13_coverage");

  // Use stored bytes as inputs to catch accidental conversion of Normal to bool.
  struct PaCase {
    uint8_t mode, next;
    const char *name, *transition, *homeFile, *menuFile, *alertFile;
  };
  const PaCase paCases[] = {
    {0,2,"ЭКО","ЭКО > НОРМАЛ",nullptr,"08_14_eco","11_21_eco"},
    {2,1,"НОРМАЛ","НОРМАЛ > ТУРБО","02_27_normal","08_15_normal","11_22_normal"},
    {1,0,"ТУРБО","ТУРБО > ЭКО","02_28_turbo","08_06_turbo","11_20_turbo"}
  };
  for (const auto& test : paCases) {
    if (nextPaMode(test.mode) != test.next || strcmp(paName(test.mode),test.name) ||
        d.getTextWidth(paName(test.mode)) > 48 || d.getTextWidth(paAlert(test.mode)) > 118) {
      fprintf(stderr,"Invalid PA mode, cycle or width for %s\n",test.name);
      return 10;
    }
    if (test.homeFile) {
      v=idle;v.paMode=test.mode;
      drawHome(d,v);save(test.homeFile);
    }
    menu(d,0,test.mode,true,1,true,30,false,true);
    MockDisplay expected;
    band(expected,0,14,128,11);off(expected);
    expected.drawTextRightAlign(126,16,test.transition);
    for (int y=16;y<24;++y) {
      if (memcmp(&d.fb[y][20],&expected.fb[y][20],108)) {
        fprintf(stderr,"Wrong PA menu transition for %s\n",test.name);
        return 11;
      }
    }
    save(test.menuFile);
    menu(d,0,test.mode,true,1,true,30,false,true);
    alert(d,paAlert(test.mode));save(test.alertFile);
  }
  menu(d,0,PaNormal,true,1,true,30,false,true);
  alert(d,kPaError);save("11_23_pa_error");

  dialog(d,Dialog::Mow);save("09_01_mow");
  dialog(d,Dialog::Reboot);save("09_02_reboot");
  dialog(d,Dialog::Sos);save("09_03_sos");
  dialog(d,Dialog::Power);save("09_04_power");
  powerDown(d);save("09_05_release");
  flatBattery(d);save("09_06_low");
  save("09_07_dark");

  auto banner=[&](const char* text,const char* file){drawHome(d,idle);alert(d,text);save(file);};
  banner("SOS в очереди","10_01_queued");
  banner("SOS: повтор ЛС 30с","10_02_retry");
  banner("SOS: канал в очереди","10_03_channel");
  banner("SOS: ACK 1/3","10_04_partial");
  banner("SOS итог: ACK 3/3","10_05_all");
  banner("SOS: нет ACK","10_06_missing");
  banner("Ошибка SOS","10_07_failed");
  banner("SOS уже запущен","10_08_busy");
  banner("SOS: ЛС без канала","10_09_dm_only");
  banner("SOS: канал, ЛС 30с","10_10_channel_retry");
  banner("SOS: сбой ЛС","10_11_direct_error");
  banner("SOS завершается","10_12_finishing");
  banner("SOS итог: ACK 1/3","10_13_result_partial");

  // Off the home screen these use a popup, not the C3/C4 reaction.
  auto notice=[&](const char* text,const char* file){
    nodes();list(d,contacts,3,-1);footer(d,"Уд все контакты (12)");alert(d,text);save(file);
  };
  notice("[ЛС] Север","11_01_message");
  notice("[@ТЕГ] #Лес","11_02_mention");
  notice("[ЛС] Северный патруль Уральских гор","11_03_long_name");
  banner("Маяк ушёл в сеть!","11_04_success");
  banner("Ошибка отправки","11_05_failure");
  banner("Идёт отправка","11_06_busy");
  banner("Канал изменён","11_07_changed");
  banner("ACK узла: 842мс","11_08_ack");
  notice("Проверь адресата","11_09_recipient");
  notice("Запись вытеснена","11_10_evicted");
  notice("Маршрут сброшен!","11_11_reset");
  notice("Ошибка трассы","11_12_trace_error");
  notice("Канал: без ACK","11_13_channel");
  auto hubNotice=[&](const char* text,const char* file){remote(d,0,false);alert(d,text);save(file);};
  auto setting=[&](const char* text,const char* file){menu(d,4,PaEco,true,1,true,120,false,true);alert(d,text);save(file);};
  hubNotice("Запрос недоступен","11_14_hub_unavailable");
  hubNotice("Автостоп: 30 мин","11_15_stop");
  setting("МСК применён","11_16_mow");
  setting("Экран: 120 сек","11_17_screen");
  setting("LED ЛС: тихо 23-08","11_18_led");
  setting("BLE окно: ВКЛ","11_19_window");

  tab(ylgr::CHANNELS,"КАНАЛЫ","0");scene(d,"Нет каналов","в памяти");footer(d,"1x далее");save("12_01_empty");
  const ListRow channels[]={{"00 Public",nullptr},{"03 #Лес","+2"},{"12 #Северный патруль","+1"}};
  tab(ylgr::CHANNELS,"КАНАЛЫ","3");list(d,channels,3,-1);footer(d,"Уд список каналов");save("12_02_overview");
  header(d,"КАНАЛЫ","2/3");list(d,channels,3,1);footer(d,"1x вниз  Уд выбор");save("12_03_picker");
  header(d,"КАНАЛ","Public");scene(d,"Сообщений","пока нет");footer(d,"Уд писать  2x назад");save("12_04_no_posts");
  for(int page=0;page<2;++page){
    if(message(d,"#Лес","6м",text,page,3)!=2)return 9;
    header(d,"КАНАЛ",page?"1/3  2/2":"1/3  1/2");
    footer(d,page?"1x след. Уд писать":"1x лист  Уд писать");
    save(page?"12_06_next":"12_05_post");
  }
  message(d,"Я > #Лес","8м",kQuickTemplates[2],0,3);
  header(d,"КАНАЛ","2/3  1/1");footer(d,"1x след. Уд писать");save("12_07_mine");
  header(d,"КАНАЛ","");scene(d,"Канал изменён","Выбери заново");footer(d,"2x к каналам");save("12_08_changed");

  for(int bad=0;bad<=1;++bad){
    tab(ylgr::TOOLS,"СЕРВИС",bad?"MOW!":"MOW",bad?ylgr::Coverage:ylgr::Phone);
    const KvRow rows[]={{"Узел",bad?"Не выбран":"Холм",0},{"Ответ",bad?"--":"12с",0},
                        {"Профиль",bad?"Проверить":"MOW OK",uint8_t(bad*2)}};
    kv(d,rows,3);footer(d,"Уд инструменты");save(bad?"13_02_mismatch":"13_01_overview");
  }
  tools(d,1,false);save("13_03_pin");
  tools(d,2,true);save("13_04_stop");
  tools(d,4,false);save("13_05_packets");
  tools(d,7,false);save("13_06_mow");
  mowInfo(d,false,true);save("13_07_preset");
  mowInfo(d,false,false);save("13_08_check");
  mowInfo(d,true,true);save("13_09_routes");
  return 0;
}
