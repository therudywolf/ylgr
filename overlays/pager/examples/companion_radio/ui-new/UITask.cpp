#include "UITask.h"
#include <helpers/TxtDataHelpers.h>
#include "../MyMesh.h"
#include "target.h"
#include <algorithm>
#include <ctype.h>
#include <time.h>
#ifdef ESP32
  #include <SPIFFS.h>
#endif
#ifdef ENABLE_WIFI_INTERFACE
  #include <WiFi.h>
#endif

#ifndef AUTO_OFF_MILLIS
  #define AUTO_OFF_MILLIS     15000   // 15 seconds
#endif
#define BOOT_SCREEN_MILLIS   2800

// ---- Ylgr: время работы экрана (меню), "экран всегда включён на USB", окно BLE; хранится в /wolf_scr.bin (3 байта) ----
static const uint16_t kScrSecs[5] = { 15, 30, 60, 120, 300 };
static uint8_t g_scr_idx = 0;       // индекс в kScrSecs
static uint8_t g_scr_usb_on = 0;    // 1 = на USB экран не гаснет
static uint8_t g_ble_win_on = 1;    // 1 = после авто-сна BLE раз в 10 мин открывать окно рекламы на 30 с
static bool g_scr_loaded = false;
static void wolfScrLoad() {
  if (g_scr_loaded) return;
  g_scr_loaded = true;
  File f = SPIFFS.open("/wolf_scr.bin", "r");
  if (f) {
    uint8_t b[3] = {0, 0, 1};
    const int n = (int)f.read(b, 3);   // 2 байта писали до v8.4, третий — окно BLE
    if (n >= 2 && b[0] < 5 && b[1] < 2) { g_scr_idx = b[0]; g_scr_usb_on = b[1]; }
    if (n >= 3 && b[2] < 2) g_ble_win_on = b[2];
    f.close();
  }
}
static void wolfScrSave() {
  File f = SPIFFS.open("/wolf_scr.bin", "w");
  if (f) { uint8_t b[3] = { g_scr_idx, g_scr_usb_on, g_ble_win_on }; f.write(b, 3); f.close(); }
}
static unsigned long wolfAutoOffMs() {
  wolfScrLoad();
  return (unsigned long)kScrSecs[g_scr_idx] * 1000UL;   // «всегда на USB» держит экран в UITask::loop()
}

// ---- Ylgr: питание и батарея ------------------------------------------------------------------------------
// USB-хост виден по SOF (board.isExternalPowered()), а обычная зарядка и пауэрбанк — нет. Их ловим по напряжению батареи:
// зарядный ток за секунды поднимает его на 70+ мВ, отключение так же резко роняет. Эвристика влияет только на экран
// («На USB всегда», значок питания) и на учёт расхода; Light Sleep и авто-сон BLE зависят только от настоящего USB.
// Ограничения: зарядку, подключённую до включения пейджера или к уже полной батарее, так не увидеть.
static bool g_pwr_charger = false;
static uint16_t g_pwr_raw[5] = { 0, 0, 0, 0, 0 };      // последние замеры, шаг 5 с (новый в конце)
static uint16_t g_pwr_hist[6] = { 0, 0, 0, 0, 0, 0 };  // медианы пятёрок, шаг 5 с: [0..2] — «было» (15-30 с назад), [3..5] — «стало»
static uint8_t g_pwr_n = 0;
static uint16_t g_pwr_peak_mv = 0;                     // максимум напряжения с момента обнаружения зарядки
static unsigned long g_pwr_last_ms = 0;

static uint16_t wolfMedian5(const uint16_t* v) {
  uint16_t t[5] = { v[0], v[1], v[2], v[3], v[4] };
  for (int i = 1; i < 5; i++) {
    const uint16_t x = t[i];
    int j = i - 1;
    while (j >= 0 && t[j] > x) { t[j + 1] = t[j]; j--; }
    t[j + 1] = x;
  }
  return t[2];
}
static uint16_t wolfMin3(const uint16_t* v) { uint16_t m = v[0]; if (v[1] < m) m = v[1]; if (v[2] < m) m = v[2]; return m; }
static uint16_t wolfMax3(const uint16_t* v) { uint16_t m = v[0]; if (v[1] > m) m = v[1]; if (v[2] > m) m = v[2]; return m; }

// Вызывается раз в 5 с из UITask::loop() со свежим замером батареи (замер делается только вне передачи LoRa).
// Сравниваются два ровных уровня, а не отдельные замеры: короткая просадка под нагрузкой или возврат после неё
// не должны выглядеть как отключение или подключение зарядки. Логика прогнана симуляцией на ПК.
static void wolfPowerSample(uint16_t mv, unsigned long now) {
  if (mv == 0) return;
  g_pwr_last_ms = now;
  for (int i = 0; i < 4; i++) g_pwr_raw[i] = g_pwr_raw[i + 1];
  g_pwr_raw[4] = mv;
  if (g_pwr_n < 5) g_pwr_n++;
  if (g_pwr_n < 5) return;
  for (int i = 0; i < 5; i++) g_pwr_hist[i] = g_pwr_hist[i + 1];
  g_pwr_hist[5] = wolfMedian5(g_pwr_raw);
  if (g_pwr_hist[0] == 0) return;                      // история ещё не набралась (первые ~50 с)
  const int was_lo = wolfMin3(&g_pwr_hist[0]), was_hi = wolfMax3(&g_pwr_hist[0]);
  const int now_lo = wolfMin3(&g_pwr_hist[3]), now_hi = wolfMax3(&g_pwr_hist[3]);
  const bool flat = (was_hi - was_lo <= 35) && (now_hi - now_lo <= 35);
  if (!g_pwr_charger) {
    if (flat && now_lo - was_hi >= 70) { g_pwr_charger = true; g_pwr_peak_mv = (uint16_t)now_hi; }   // ровная ступень вверх
  } else {
    if (now_hi > (int)g_pwr_peak_mv) g_pwr_peak_mv = (uint16_t)now_hi;
    // ровная ступень вниз на 70 мВ или сползание на 40 мВ от пика: зарядку сняли
    if ((flat && now_hi - was_lo <= -70) || now_hi <= (int)g_pwr_peak_mv - 40) g_pwr_charger = false;
  }
}

static bool wolfExtPower() { return board.isExternalPowered() || g_pwr_charger; }
static uint16_t wolfBattMedianMv() { return g_pwr_hist[0] ? wolfMax3(&g_pwr_hist[3]) : 0; }   // уровень «в покое» за последние 15 с

// измеренный расход: %/ч и остаток в часах; false, пока данных мало (меньше 30 минут или заряд упал меньше чем на 2%)
static bool wolfBattRate(int p0, int p1, uint32_t secs, float& pct_per_h, int& hours_left) {
  if (secs < 1800UL || p0 - p1 < 2) return false;
  pct_per_h = (float)(p0 - p1) * 3600.0f / (float)secs;
  hours_left = (int)((float)p1 / pct_per_h + 0.5f);
  return true;
}

#ifdef PIN_STATUS_LED
#define LED_ON_MILLIS     20
#define LED_ON_MSG_MILLIS 200
#define LED_CYCLE_MILLIS  4000
#endif

#ifndef UI_RECENT_LIST_SIZE
  #define UI_RECENT_LIST_SIZE 4
#endif

#ifndef UI_MSG_PREVIEW_SIZE
  #define UI_MSG_PREVIEW_SIZE 200
#endif

#include "icons.h"
#include "MeshWolfIcon.h"
#include "CyberUI.h"
#include "../WolfDiag.h"

namespace {

// Decode one UTF-8 codepoint and fold uppercase ASCII + Russian А-Я/Ё to lowercase for @mention matching
uint32_t nextLowerCodepoint(const char*& p) {
  uint8_t b0 = (uint8_t)(*p);
  if (b0 == 0) return 0;
  p++;
  if (b0 < 0x80) {
    if (b0 >= 'A' && b0 <= 'Z') return (uint32_t)(b0 + 32);
    return b0;
  }
  if ((b0 & 0xE0) == 0xC0 && (*p & 0xC0) == 0x80) {
    uint32_t cp = ((uint32_t)(b0 & 0x1F) << 6) | (uint32_t)((uint8_t)(*p) & 0x3F);
    p++;
    if (cp >= 0x0410 && cp <= 0x042F) return cp + 0x20; // А..Я -> а..я
    if (cp == 0x0401) return 0x0451;                    // Ё -> ё
    return cp;
  }
  if ((b0 & 0xF0) == 0xE0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) {
    uint32_t cp = ((uint32_t)(b0 & 0x0F) << 12) |
                  ((uint32_t)((uint8_t)p[0] & 0x3F) << 6) |
                  (uint32_t)((uint8_t)p[1] & 0x3F);
    p += 2;
    return cp;
  }
  while ((*p & 0xC0) == 0x80) p++;
  return b0;
}

bool isWordCharByte(uint8_t c) {
  if (c == 0) return false;
  if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') return true;
  if (c >= 0x80) return true; // UTF-8 multibyte letter
  return false;
}

// Returns true ONLY if channel text mentions @<my_name> or @[my_name] (ignores self-sent messages)
bool isPersonalChannelMention(const char* text, const char* my_name) {
  if (!text || !my_name || !my_name[0]) return false;
  size_t name_len = strlen(my_name);

  // MeshCore channel text format is "SenderName: message"
  const char* body = text;
  const char* colon = strstr(text, ": ");
  if (colon != nullptr && (size_t)(colon - text) <= 36) {
    // Ignore our own echoed channel messages
    if ((size_t)(colon - text) == name_len && strncmp(text, my_name, name_len) == 0) {
      return false;
    }
    body = colon + 2;
  }

  for (const char* scan = body; *scan != 0; scan++) {
    if (*scan != '@') continue;
    // Ensure '@' isn't inside an email/word
    if (scan > body && isWordCharByte((uint8_t)scan[-1])) continue;

    const char* cand = scan + 1;
    bool bracketed = false;
    if (*cand == '[') {
      bracketed = true;
      cand++;
    }

    const char* np = my_name;
    const char* cp = cand;
    bool match = true;
    while (*np != 0) {
      uint32_t c1 = nextLowerCodepoint(np);
      uint32_t c2 = nextLowerCodepoint(cp);
      if (c1 != c2) {
        match = false;
        break;
      }
    }
    if (!match) continue;

    if (bracketed) {
      if (*cp == ']') return true;
    } else {
      if (!isWordCharByte((uint8_t)(*cp))) return true;
    }
  }
  return false;
}

static const char* kQuickTemplates[] = {
  "На связи?",
  "ОК, принял!",
  "Буду через 15 мин",
  "Я на месте / дома",
  "Выхожу",
  "Перезвони",
  "Где ты?",
  "Проверка связи",
  "SOS! Нужна помощь"
};
constexpr int kQuickTemplateCount = sizeof(kQuickTemplates) / sizeof(kQuickTemplates[0]);

// The hub: one repeater this pager watches and drives (HUB page, hub menu, its CLI replies). The build sets its public
// key prefix: scripts/build.py turns "hub_pubkey_prefix" from ylgr.local.json into -D YLGR_HUB_PREFIX=0x..,0x.. (6 bytes).
// Without it the HUB page says no hub is set. Screens show the hub's contact name, so only the key is configured.
#ifdef YLGR_HUB_PREFIX
static const uint8_t kHubPubPrefix[6] = { YLGR_HUB_PREFIX };
static constexpr bool kHubSet = true;
#else
static const uint8_t kHubPubPrefix[6] = { 0 };
static constexpr bool kHubSet = false;
#endif

// First word of a name, at most max_glyphs letters, cut on a UTF-8 boundary (a Cyrillic letter is 2 bytes)
static void firstWordOf(const char* src, char* dst, size_t dst_size, int max_glyphs) {
  size_t o = 0;
  int glyphs = 0;
  while (src && *src && *src != ' ' && glyphs < max_glyphs) {
    const uint8_t c = (uint8_t)*src;
    const size_t n = c < 0x80 ? 1 : (c >= 0xF0 ? 4 : (c >= 0xE0 ? 3 : 2));
    if (o + n >= dst_size) break;
    size_t i = 0;
    while (i < n && src[i]) { dst[o + i] = src[i]; i++; }
    if (i < n) break;   // the string ends inside a letter: drop the partial bytes
    o += n;
    src += n;
    glyphs++;
  }
  dst[o] = 0;
}

} // namespace

class SplashScreen : public UIScreen {
  UITask* _task;
  unsigned long started_at;
  unsigned long dismiss_after;

public:
  SplashScreen(UITask* task) : _task(task) {
    started_at = millis();
    dismiss_after = started_at + BOOT_SCREEN_MILLIS;
  }

  int render(DisplayDriver& display) override {
    NodePrefs* p = _task->prefs();
    char l1[40], l2[40], l3[40];
    bool mow = p && p->freq > 868.729f && p->freq < 868.733f && p->bw > 62.44f && p->bw < 62.56f && p->sf == 7 && p->cr == 7;
    if (mow) snprintf(l1, sizeof(l1), "> MOW %.3f SF%u OK", p->freq, (unsigned)p->sf);
    else snprintf(l1, sizeof(l1), "> РАДИО!! %.3f SF%u", p ? p->freq : 0.0f, p ? (unsigned)p->sf : 0u);
    snprintf(l2, sizeof(l2), "> СБРОС: %s x%lu", wolfdiag::reasonName(wolfdiag::g_rtc.reason_now),
             (unsigned long)wolfdiag::g_rtc.boot_count);
    snprintf(l3, sizeof(l3), "> КОНТАКТОВ: %d", the_mesh.getNumContacts());
    cyber::SplashView s{ kMeshWolfIcon, kMeshWolfIconW, kMeshWolfIconH, FIRMWARE_VERSION, l1, l2, l3,
                         (uint32_t)(millis() - started_at) };
    cyber::splash(display, s);
    return (millis() < dismiss_after) ? 110 : 500;
  }

  void poll() override {
    if (millis() >= dismiss_after) {
      _task->gotoHomeScreen();
    }
  }
};

class HomeScreen : public UIScreen {
  // 6-screen tactical pager carousel:
  //   1 click  = Next screen / Next item
  //   Hold     = Enter / Execute
  //   2 clicks = Always Back / Home
  enum HomePage {
    FIRST = 0,     // Clock + Battery + BLE/PA + Personal Unread / ACK status / RF
    INBOX,         // Personal DMs & @tags ONLY (16-slot archive + reply)
    CONTACTS,      // Favourites & Chat contacts: Write first / Trace / Reset path
    AIR,           // 60-bar live RSSI spectrum + recent nodes + Repeater scan
    HUB,           // the hub's full 52-byte telemetry + Coverage Walk
    SYS,           // Diagnostics (reset reason, uptime, power) + MeshCoreTel MOW profile check
    MENU,          // Settings & tools: PA, Flood Advert, MOW profile, LED DND, BLE, SOS, Sleep
    Count
  };

  enum SubMode {
    SUB_NONE = 0,
    SUB_ARCHIVE,       // Reading 16-slot DM/@Tag archive (persisted in SPIFFS)
    SUB_QUICK_REPLY,   // Picking 1 of 9 Russian templates
    SUB_CONTACTS,      // Scrolling Favourites & Chat contacts
    SUB_CONTACT_ACT,   // Actions for selected contact (Write, Trace, Reset Path, Back)
    SUB_TRACE,         // Live Traceroute / Path Discovery results
    SUB_HUB_MENU,      // Remote LoRa control menu for the hub
    SUB_HUB_CLI,       // Live LoRa CLI reply viewer from the hub
    SUB_HUB_REBOOT_CFG,// 2-step remote hub reboot confirmation
    SUB_MENU,          // Vertical settings/tools menu
    SUB_DISCOVER,      // Nearby Repeaters scan
    SUB_SHUTDOWN_CFG,  // 2-step shutdown confirmation
    SUB_MOW_CFG,       // Confirm: apply MeshCoreTel MOW radio profile
    SUB_SOS_CFG        // Confirm: send SOS
  };

  enum OutMsgState {
    OUT_IDLE = 0,
    OUT_WAIT_ACK,
    OUT_RETRY_TURBO,
    OUT_DELIVERED,
    OUT_NO_ACK
  };

  UITask* _task;
  mesh::RTCClock* _rtc;
  SensorManager* _sensors;
  NodePrefs* _node_prefs;
  uint8_t _page = 0;
  SubMode _sub = SUB_NONE;
  SubMode _reply_return_sub = SUB_NONE;
  bool _shutdown_init = false;
  AdvertPath recent[UI_RECENT_LIST_SIZE];

  // 16-slot Archive strictly for Personal DMs & @Mentions
  struct ArchiveEntry {
    uint32_t timestamp;
    bool is_direct;
    uint8_t pub_prefix[6];
    uint8_t channel_idx;
    char sender_label[28];
    char origin[48];
    char msg[UI_MSG_PREVIEW_SIZE];
  };
  static const int kArchiveMax = 16;
  ArchiveEntry archive[kArchiveMax];
  int archive_count = 0;
  int archive_head = kArchiveMax - 1;
  int archive_offset = 0;
  int archive_page = 0;
  int archive_total_pages = 1;

  // Quick message target & Outgoing ACK / Retry tracker
  int quick_idx = 0;
  bool target_is_direct = false;
  uint8_t target_pub_prefix[6] = {0};
  uint8_t target_channel_idx = 0;
  char target_name[28] = "Контакт";

  OutMsgState out_state = OUT_IDLE;
  uint32_t out_expected_ack = 0;
  uint32_t out_prev_ack = 0;   // ACK of the first attempt, still valid after the retry replaced out_expected_ack
  unsigned long out_sent_ms = 0;
  unsigned long out_first_sent_ms = 0;
  uint32_t out_timeout_ms = 0;
  uint32_t out_rtt_ms = 0;
  unsigned long out_done_ms = 0;
  uint8_t out_pub_prefix[6] = {0};
  char out_target_name[24] = {0};
  char out_text[48] = {0};

  // Contacts picker cache (up to 24 Favourites & recent contacts)
  struct ContactItem {
    uint8_t pub_prefix[6];
    char name[28];
    uint8_t type;
    bool is_fav;
    uint8_t out_path_len;
    uint32_t last_seen;
  };
  static const int kMaxUiContacts = 24;
  ContactItem ui_contacts[kMaxUiContacts];
  int ui_contacts_count = 0;
  int contact_idx = 0;
  int contact_act_idx = 0;

  // Traceroute / Path Probe state
  bool trace_waiting = false;
  bool trace_has_result = false;
  bool trace_is_direct = true;
  uint32_t trace_tag = 0;
  unsigned long trace_sent_ms = 0;
  uint32_t trace_rtt_ms = 0;
  uint8_t trace_target_prefix[6] = {0};
  char trace_target_name[24] = {0};
  uint8_t trace_hop_count = 0;
  int8_t trace_snrs_x4[10] = {0};
  uint8_t trace_hashes[10] = {0};
  int8_t trace_final_snr_x4 = 0;

  // Menu
  static const int kMenuItems = 12;
  int menu_idx = 0;
  uint8_t _sys_view = 0;                 // SYS page: 0 diagnostics, 1 MOW profile
  SubMode _confirm_return = SUB_NONE;    // where MOW/SOS confirm dialogs go back to
  uint16_t _batt_mv = 0;                 // cached battery reading
  unsigned long _batt_ms = 0;

  // Live RF Spectrum (60 bars x 2px)
  static const int kSpecBars = 60;
  int8_t spec_rssi[kSpecBars];
  int spec_idx = 0;
  bool spec_inited = false;
  unsigned long spec_last_ms = 0;   // last spectrum sample (also tells when the AIR page was last on screen)
  int spec_cur_rssi = 0;
  uint32_t spec_last_pkts = 0;
  unsigned long spec_last_min_ms = 0;
  uint16_t spec_pkts_per_min = 0;

  // Hub (kHubPubPrefix) full 52-byte telemetry + Coverage Walk + LoRa Remote CLI
  uint32_t hub_req_tag = 0;
  unsigned long hub_req_time = 0;
  bool hub_waiting = false;
  bool hub_has_data = false;
  bool hub_auto_walk = false;
  unsigned long hub_last_auto_ms = 0;
  unsigned long hub_walk_start_ms = 0;   // coverage walk auto-stops after 30 min
  uint16_t hub_batt_mv = 0;
  uint16_t hub_queue_len = 0;
  int16_t hub_noise = 0;
  int16_t hub_rssi = 0;
  uint32_t hub_rx_pkts = 0;
  uint32_t hub_tx_pkts = 0;
  uint32_t hub_uptime = 0;
  uint32_t hub_tx_flood = 0;
  uint32_t hub_tx_direct = 0;
  uint16_t hub_errors = 0;
  float hub_snr = 0.0f;
  unsigned long hub_rx_time = 0;
  uint16_t walk_sent = 0;
  uint16_t walk_ok = 0;
  int16_t walk_min_rssi = 0;
  int16_t walk_max_rssi = -150;

  static const int kHubMenuItems = 9;
  int hub_menu_idx = 0;
  bool hub_cli_waiting = false;
  unsigned long hub_cli_sent_ms = 0;
  char hub_cli_cmd[32] = {0};
  char hub_cli_reply[160] = {0};
  int hub_cli_page = 0;
  int hub_cli_total_pages = 1;

#if UI_DISCOVER_SCREEN
  DiscoveredNode discovered[DISCOVERED_NODES_TABLE_SIZE];
  uint32_t disc_node_req_tag = 0;
  uint32_t disc_nodes_count = 0;
  uint32_t discovery_req_time = 0;
#endif

  static int lipoPercentFromMv(uint16_t mv) {
    static const uint16_t v_pts[] = { 3400, 3550, 3650, 3720, 3800, 3900, 4000, 4100, 4200 };
    static const int      p_pts[] = {    0,    5,   15,   30,   50,   68,   82,   92,  100 };
    if (mv <= v_pts[0]) return 0;
    if (mv >= v_pts[8]) return 100;
    for (int i = 0; i < 8; i++) {
      if (mv <= v_pts[i + 1]) {
        return p_pts[i] + ((int)(mv - v_pts[i]) * (p_pts[i + 1] - p_pts[i])) / (int)(v_pts[i + 1] - v_pts[i]);
      }
    }
    return 100;
  }

  static void formatAgeShort(uint32_t now_ts, uint32_t event_ts, char* out, size_t sz) {
    if (event_ts == 0 || now_ts < event_ts) {
      strcpy(out, "--");
      return;
    }
    uint32_t d = now_ts - event_ts;
    if (d < 60) snprintf(out, sz, "%luс", (unsigned long)d);
    else if (d < 3600) snprintf(out, sz, "%luм", (unsigned long)(d / 60));
    else if (d < 86400) snprintf(out, sz, "%luч", (unsigned long)(d / 3600));
    else snprintf(out, sz, "%luд", (unsigned long)(d / 86400));
  }

  void refreshContactsList() {
    ui_contacts_count = 0;
    // getContactByIdx() indexes the raw array that starts with MAX_ANON_CONTACTS reserved slots,
    // so walk it with the iterator (starts after the reserved slots) instead of 0..getNumContacts().
    ContactInfo ci;
    ContactsIterator it = the_mesh.startContactsIterator();
    while (it.hasNext(&the_mesh, ci)) {
      if (ci.isEmptySlot()) continue;
      if (ci.type == ADV_TYPE_NONE || ci.name[0] == 0) continue;

      ContactItem cand;
      memcpy(cand.pub_prefix, ci.id.pub_key, 6);
      StrHelper::strncpy(cand.name, ci.name, sizeof(cand.name));
      cand.type = ci.type;
      cand.is_fav = ci.isFav();
      cand.out_path_len = ci.out_path_len;
      cand.last_seen = (ci.lastmod > ci.last_advert_timestamp) ? ci.lastmod : ci.last_advert_timestamp;

      auto better = [](const ContactItem& a, const ContactItem& b) {
        if (a.is_fav != b.is_fav) return a.is_fav;
        bool a_chat = (a.type == ADV_TYPE_CHAT || a.type == ADV_TYPE_ROOM);
        bool b_chat = (b.type == ADV_TYPE_CHAT || b.type == ADV_TYPE_ROOM);
        if (a_chat != b_chat) return a_chat;
        return a.last_seen > b.last_seen;
      };

      if (ui_contacts_count < kMaxUiContacts) {
        ui_contacts[ui_contacts_count++] = cand;
      } else if (better(cand, ui_contacts[kMaxUiContacts - 1])) {
        ui_contacts[kMaxUiContacts - 1] = cand;
      } else {
        continue;
      }

      // Insertion sort keeps top 24 strictly ordered
      int pos = ui_contacts_count - 1;
      while (pos > 0 && better(ui_contacts[pos], ui_contacts[pos - 1])) {
        std::swap(ui_contacts[pos], ui_contacts[pos - 1]);
        pos--;
      }
    }
    if (contact_idx >= ui_contacts_count) contact_idx = 0;
  }

  void startTraceFor(const uint8_t* prefix, size_t prefix_len, const char* label) {
    uint32_t tag = 0;
    bool is_dir = true;
    memcpy(trace_target_prefix, prefix, (prefix_len >= 6) ? 6 : prefix_len);
    StrHelper::strncpy(trace_target_name, label, sizeof(trace_target_name));
    trace_has_result = false;
    trace_hop_count = 0;
    if (the_mesh.sendNodeTraceOrProbe(prefix, prefix_len, tag, is_dir)) {
      trace_tag = tag;
      trace_is_direct = is_dir;
      trace_waiting = true;
      trace_sent_ms = millis();
      _sub = SUB_TRACE;
    } else {
      _task->showAlert("Ошибка трассы", 1000);
    }
  }

  void startTrackedSend(const uint8_t* prefix, const char* name, const char* text) {
    uint32_t ack = 0, timeout_ms = 0;
    if (the_mesh.sendTrackedDirectMsg(prefix, text, 0, ack, timeout_ms)) {
      memcpy(out_pub_prefix, prefix, 6);
      StrHelper::strncpy(out_target_name, name, sizeof(out_target_name));
      StrHelper::strncpy(out_text, text, sizeof(out_text));
      out_expected_ack = ack;
      out_prev_ack = 0;
      out_sent_ms = millis();
      out_first_sent_ms = out_sent_ms;
      out_timeout_ms = (timeout_ms > 2500) ? timeout_ms : 6000;
      out_state = (ack != 0) ? OUT_WAIT_ACK : OUT_DELIVERED;
      out_rtt_ms = 0;
      _task->notify(UIEventType::ack);
      _task->showAlert("Отправлено -> жду ACK", 1000);
    } else {
      _task->showAlert("Ошибка отправки", 1100);
    }
  }

  void renderTopBar(DisplayDriver& display, const char* tab, const char* title, bool blink) {
    cyber::HeaderInfo h;
    h.tab = tab;
    h.title = title;
    h.pct = lipoPercentFromMv(battMv());
    h.usb = wolfExtPower();
    h.blink = blink;
    h.page = _page;
    h.pages = (_sub == SUB_NONE) ? (int)HomePage::Count : 0;
    cyber::header(display, h);
  }

  // Battery voltage is cached: an ADC read toggles the divider and blocks for ~7 ms, a frame may need it twice.
  uint16_t battMv() {
    unsigned long now = millis();
    if (g_pwr_raw[4] != 0 && now - g_pwr_last_ms < 7000UL) return g_pwr_raw[4];   // свежий замер из UITask::loop()
    if (_batt_mv == 0 || now - _batt_ms > 5000UL) {
      _batt_mv = _task->getBattMilliVolts();
      _batt_ms = now;
    }
    return _batt_mv;
  }

  // MeshCoreTel RU/MOW preset: 868.731018 / 62.5 / SF7 / CR7, 2-byte path hash (mode 1), UTC+3
  static bool mowFreqOk(float f) { return f > 868.729f && f < 868.733f; }
  bool mowRadioOk() const {
    return mowFreqOk(_node_prefs->freq) && _node_prefs->bw > 62.44f && _node_prefs->bw < 62.56f &&
           _node_prefs->sf == 7 && _node_prefs->cr == 7;
  }
  bool mowAllOk() const { return mowRadioOk() && _node_prefs->path_hash_mode == 1 && _node_prefs->tz_offset == 3; }

  static void fmtDur(uint32_t s, char* out, size_t sz) {
    if (s == 0) snprintf(out, sz, "?");
    else if (s < 60) snprintf(out, sz, "%luс", (unsigned long)s);
    else if (s < 3600) snprintf(out, sz, "%luм", (unsigned long)(s / 60));
    else if (s < 86400) snprintf(out, sz, "%luч%02luм", (unsigned long)(s / 3600), (unsigned long)((s % 3600) / 60));
    else snprintf(out, sz, "%luд%02luч", (unsigned long)(s / 86400), (unsigned long)((s % 86400) / 3600));   // 3д04ч: keeps the UP row short after ~100 h
  }

  // Compact counter for 21-glyph rows: 999, 9999, 12.3k, 123k, 1.2M (at most 5 chars)
  static void fmtCnt(uint32_t n, char* out, size_t sz) {
    if (n < 10000UL) snprintf(out, sz, "%lu", (unsigned long)n);
    else if (n < 100000UL) snprintf(out, sz, "%lu.%luk", (unsigned long)(n / 1000UL), (unsigned long)((n % 1000UL) / 100UL));
    else if (n < 1000000UL) snprintf(out, sz, "%luk", (unsigned long)(n / 1000UL));
    else if (n < 100000000UL) snprintf(out, sz, "%lu.%luM", (unsigned long)(n / 1000000UL), (unsigned long)((n % 1000000UL) / 100000UL));
    else snprintf(out, sz, "%luM", (unsigned long)(n / 1000000UL));
  }

public:
  HomeScreen(UITask* task, mesh::RTCClock* rtc, SensorManager* sensors, NodePrefs* node_prefs)
     : _task(task), _rtc(rtc), _sensors(sensors), _node_prefs(node_prefs) {
    loadArchiveFromFlash();
  }

  void loadArchiveFromFlash() {
#ifdef ESP32
    struct DiskHdr {
      uint32_t magic;
      uint16_t version;
      int16_t count;
      int16_t head;
      uint16_t entry_size;
    };
    File f = SPIFFS.open("/wolf_inbox.bin", "r");
    if (!f) f = SPIFFS.open("/wolf_inbox.tmp", "r");   // power was lost between remove and rename
    if (!f) return;
    DiskHdr hdr{};
    if (f.read((uint8_t*)&hdr, sizeof(hdr)) == sizeof(hdr) &&
        hdr.magic == 0x574F4C46UL &&
        hdr.entry_size == sizeof(ArchiveEntry) &&
        hdr.count >= 0 && hdr.count <= kArchiveMax) {
      if (hdr.version == 2) {
        size_t bytes = (size_t)hdr.count * sizeof(ArchiveEntry);
        if (bytes == 0 || f.read((uint8_t*)archive, bytes) == bytes) {
          archive_count = hdr.count;
          archive_head = (hdr.count > 0) ? (hdr.count - 1) : (kArchiveMax - 1);
        }
      } else if (hdr.version == 1 && hdr.head >= 0 && hdr.head < kArchiveMax) {
        if (f.read((uint8_t*)archive, sizeof(archive)) == sizeof(archive)) {
          archive_count = hdr.count;
          archive_head = hdr.head;
        }
      }
    }
    f.close();
#endif
  }

  void saveArchiveToFlash() {
#ifdef ESP32
    struct DiskHdr {
      uint32_t magic;
      uint16_t version;
      int16_t count;
      int16_t head;
      uint16_t entry_size;
    };
    // v2 compact format: write ONLY archive_count active entries (oldest..newest) instead of all 16 slots!
    int cnt = (archive_count < 0) ? 0 : ((archive_count > kArchiveMax) ? kArchiveMax : archive_count);
    DiskHdr hdr = { 0x574F4C46UL, 2, (int16_t)cnt, (int16_t)(cnt > 0 ? cnt - 1 : 0), (uint16_t)sizeof(ArchiveEntry) };
    File f = SPIFFS.open("/wolf_inbox.tmp", "w");
    if (f) {
      size_t n = f.write((const uint8_t*)&hdr, sizeof(hdr));
      int oldest = (archive_head - cnt + 1 + kArchiveMax) % kArchiveMax;
      for (int i = 0; i < cnt; i++) {
        int idx = (oldest + i) % kArchiveMax;
        n += f.write((const uint8_t*)&archive[idx], sizeof(ArchiveEntry));
      }
      f.close();
      if (n == sizeof(hdr) + (size_t)cnt * sizeof(ArchiveEntry)) {
        SPIFFS.remove("/wolf_inbox.bin");
        SPIFFS.rename("/wolf_inbox.tmp", "/wolf_inbox.bin");
      }
    }
#endif
  }

  // The hub's contact name for screens: "Хаб" when it is not in contacts, a notice when the build sets no hub
  const char* hubName() {
    if (!kHubSet) return "Хаб не задан";
    ContactInfo* c = the_mesh.lookupContactByPubKey(kHubPubPrefix, 6);
    return (c && c->name[0]) ? c->name : "Хаб";
  }

  void hubMissingAlert() { _task->showAlert(kHubSet ? "Хаб не в контактах" : "Хаб не задан", 1100); }

  void sendHubRemoteCmd(const char* cmd, const char* title) {
    StrHelper::strncpy(hub_cli_cmd, title, sizeof(hub_cli_cmd));
    hub_cli_reply[0] = 0;
    hub_cli_page = 0;
    hub_cli_total_pages = 1;
    if (kHubSet && the_mesh.sendHubCliCommand(kHubPubPrefix, cmd)) {
      const bool no_reply = (strcmp(cmd, "reboot") == 0);   // the hub restarts instead of answering
      hub_cli_waiting = !no_reply;
      hub_cli_sent_ms = millis();
      if (no_reply) StrHelper::strncpy(hub_cli_reply, "Ребут отправлен", sizeof(hub_cli_reply));
      _reply_return_sub = SUB_HUB_MENU;
      _sub = SUB_HUB_CLI;
    } else {
      hubMissingAlert();
    }
  }

  void handleHubCliReply(const char* reply_text) {
    hub_cli_waiting = false;
    StrHelper::strncpy(hub_cli_reply, reply_text ? reply_text : "OK", sizeof(hub_cli_reply));
    hub_cli_page = 0;
    hub_cli_total_pages = 1;
    _task->notify(UIEventType::ack);
  }

  bool sendHubPing() {
    uint32_t tag = 0;
    if (kHubSet && the_mesh.requestRepeaterStatus(kHubPubPrefix, 6, tag)) {
      hub_req_tag = tag;
      hub_req_time = millis();
      hub_waiting = true;
      if (hub_auto_walk) walk_sent++;
      return true;
    }
    return false;
  }

  bool handleHubResponse(uint32_t tag, const uint8_t* data, uint8_t len) {
    if (!hub_waiting || tag != hub_req_tag || len < 52) return false;
    hub_waiting = false;
    hub_has_data = true;
    hub_rx_time = millis();
    memcpy(&hub_batt_mv,   data + 0,  2);
    memcpy(&hub_queue_len, data + 2,  2);
    memcpy(&hub_noise,     data + 4,  2);
    memcpy(&hub_rssi,      data + 6,  2);
    memcpy(&hub_rx_pkts,   data + 8,  4);
    memcpy(&hub_tx_pkts,   data + 12, 4);
    memcpy(&hub_uptime,    data + 20, 4);
    memcpy(&hub_tx_flood,  data + 24, 4);
    memcpy(&hub_tx_direct, data + 28, 4);
    memcpy(&hub_errors,    data + 40, 2);
    int16_t snr_x4 = 0;
    memcpy(&snr_x4,        data + 42, 2);
    hub_snr = snr_x4 / 4.0f;

    // Also evaluate our local RX RSSI from the hub reply if hub_rssi is hub-side
    int16_t local_rssi = (int16_t)radio_driver.getLastRSSI();
    int16_t metric_rssi = (local_rssi < 0) ? local_rssi : hub_rssi;
    if (hub_auto_walk) {
      walk_ok++;
      if (walk_ok == 1 || metric_rssi < walk_min_rssi) walk_min_rssi = metric_rssi;
      if (walk_ok == 1 || metric_rssi > walk_max_rssi) walk_max_rssi = metric_rssi;
    }
    _task->notify(UIEventType::ack);
    return true;
  }

  void addPersonalMsg(bool is_direct, const uint8_t* pub_prefix, uint8_t ch_idx,
                      uint8_t path_len, const char* sender_or_ch, const char* msg) {
    archive_head = (archive_head + 1) % kArchiveMax;
    if (archive_count < kArchiveMax) archive_count++;
    auto e = &archive[archive_head];
    e->timestamp = _rtc->getCurrentTime();
    e->is_direct = is_direct;
    e->channel_idx = ch_idx;
    if (pub_prefix) memcpy(e->pub_prefix, pub_prefix, 6);
    else memset(e->pub_prefix, 0, 6);
    StrHelper::strncpy(e->sender_label, sender_or_ch, sizeof(e->sender_label));

    if (is_direct) {
      if (path_len == 0xFF) {
        snprintf(e->origin, sizeof(e->origin), "[ЛС] %s", sender_or_ch);
      } else {
        snprintf(e->origin, sizeof(e->origin), "[ЛС %uх] %s", (unsigned)(path_len & 63), sender_or_ch);
      }
      target_is_direct = true;
      if (pub_prefix) memcpy(target_pub_prefix, pub_prefix, 6);
      StrHelper::strncpy(target_name, sender_or_ch, sizeof(target_name));
    } else {
      snprintf(e->origin, sizeof(e->origin), "[@ %s]", sender_or_ch);
      target_is_direct = false;
      target_channel_idx = ch_idx;
      StrHelper::strncpy(target_name, sender_or_ch, sizeof(target_name));
    }
    StrHelper::strncpy(e->msg, msg, sizeof(e->msg));
    saveArchiveToFlash();
  }

  bool handleAckReceived(uint32_t ack_crc) {
    if (ack_crc == 0 || (ack_crc != out_expected_ack && ack_crc != out_prev_ack)) return false;
    if (out_state == OUT_WAIT_ACK || out_state == OUT_RETRY_TURBO) {
      out_state = OUT_DELIVERED;
      out_rtt_ms = millis() - out_first_sent_ms;
      out_done_ms = millis();
      out_expected_ack = 0;
      out_prev_ack = 0;
      _task->notify(UIEventType::ack);
      char msg[48];
      snprintf(msg, sizeof(msg), "Доставлено! (%luмс)", (unsigned long)out_rtt_ms);
      _task->showAlert(msg, 1400);
      return true;
    }
    return false;
  }

  bool handleTraceReceived(mesh::Packet* pkt, uint32_t tag, uint8_t flags,
                           const uint8_t* path_snrs, const uint8_t* path_hashes, uint8_t path_len) {
    if (!trace_waiting || tag != trace_tag) return false;
    trace_waiting = false;
    trace_has_result = true;
    trace_is_direct = true;
    trace_rtt_ms = millis() - trace_sent_ms;
    uint8_t path_sz = flags & 0x03;
    uint8_t hops = path_len >> path_sz;
    if (hops > 10) hops = 10;
    trace_hop_count = hops;
    for (uint8_t i = 0; i < hops; i++) {
      trace_snrs_x4[i] = (int8_t)path_snrs[i];
      trace_hashes[i] = path_hashes[i << path_sz];
    }
    trace_final_snr_x4 = (int8_t)(pkt->getSNR() * 4.0f);
    _task->notify(UIEventType::ack);
    return true;
  }

  bool handlePathDiscovered(const ContactInfo& contact) {
    if (!trace_waiting || trace_is_direct) return false;
    if (memcmp(contact.id.pub_key, trace_target_prefix, 6) != 0) return false;
    trace_waiting = false;
    trace_has_result = true;
    trace_rtt_ms = millis() - trace_sent_ms;
    uint8_t hsz = (contact.out_path_len >> 6) + 1;
    uint8_t hops = (contact.out_path_len == OUT_PATH_UNKNOWN) ? 0 : (contact.out_path_len & 63);
    if (hops > 10) hops = 10;
    trace_hop_count = hops;
    for (uint8_t i = 0; i < hops; i++) {
      trace_hashes[i] = contact.out_path[i * hsz];
      trace_snrs_x4[i] = 0;
    }
    _task->notify(UIEventType::ack);
    return true;
  }

  bool isCoverageWalkActive() const { return hub_auto_walk && _page == HomePage::HUB && _sub == SUB_NONE; }

#if UI_DISCOVER_SCREEN
  bool sendDiscoverRequest() {
    uint8_t cmd_bytes[6];
    cmd_bytes[0] = CTL_TYPE_NODE_DISCOVER_REQ | 1;
    cmd_bytes[1] = 0xFF;
    the_mesh.getRNG()->random((uint8_t *)&disc_node_req_tag, 4);
    memcpy(&cmd_bytes[2], &disc_node_req_tag, 4);
    disc_nodes_count = 0;
    mesh::Packet* req = the_mesh.createControlData(cmd_bytes, sizeof(cmd_bytes));
    if (req) {
      the_mesh.sendZeroHop(req);
      discovery_req_time = millis();
      return true;
    }
    return false;
  }

  void handleDiscoverResponse(const mesh::Packet* packet) {
    if (disc_nodes_count < DISCOVERED_NODES_TABLE_SIZE && memcmp(&packet->payload[2], &disc_node_req_tag, 4) == 0) {
      auto d = &discovered[disc_nodes_count++];
      memcpy(d->pubkey_prefix, &packet->payload[6], 8);
      d->type = packet->payload[0] & 0xF;
      d->snr_out = ((int8_t)packet->payload[1]) / 4.0f;
      d->snr_in = radio_driver.getLastSNR();
      ContactInfo* c = the_mesh.lookupContactByPubKey(&packet->payload[6], 8);
      if (c != NULL) strncpy(d->name, c->name, 32);
      else d->name[0] = 0;
    }
  }
#endif

  void poll() override {
    if (_shutdown_init && !_task->isButtonPressed()) {
      _task->shutdown();
    }
    unsigned long now = millis();

    // Smart 2-attempt outgoing message ACK watchdog + automatic 28 dBm Flood retry
    if (out_state == OUT_WAIT_ACK && (now - out_sent_ms >= out_timeout_ms)) {
      uint32_t ack = 0, timeout_ms = 0;
      if (the_mesh.sendTrackedDirectMsg(out_pub_prefix, out_text, 1, ack, timeout_ms) && ack != 0) {
        out_prev_ack = out_expected_ack;
        out_expected_ack = ack;
        out_sent_ms = now;
        out_timeout_ms = (timeout_ms > 3000) ? timeout_ms : 7000;
        out_state = OUT_RETRY_TURBO;
      } else {
        out_state = OUT_NO_ACK;
        out_done_ms = now;
        out_expected_ack = 0;
        out_prev_ack = 0;
      }
    } else if (out_state == OUT_RETRY_TURBO && (now - out_sent_ms >= out_timeout_ms)) {
      out_state = OUT_NO_ACK;
      out_done_ms = now;
      out_expected_ack = 0;
      out_prev_ack = 0;
    }

    if (trace_waiting && (now - trace_sent_ms > 7000UL)) {
      trace_waiting = false;
    }
    if (hub_cli_waiting && (now - hub_cli_sent_ms > 8000UL)) {
      hub_cli_waiting = false;
    }

    if (hub_auto_walk && (now - hub_walk_start_ms >= 1800000UL)) {
      hub_auto_walk = false;
      _task->showAlert("Тест покр.: авто-стоп", 1500);
    }
    if (hub_auto_walk && _page == HomePage::HUB && _sub == SUB_NONE && !hub_waiting && (now - hub_last_auto_ms >= 15000UL)) {
      hub_last_auto_ms = now;
      sendHubPing();
    }
  }

  int render(DisplayDriver& display) override {
    char tmp[88];
    uint32_t now_rtc = _rtc->getCurrentTime();
    const bool blink = ((millis() / 500UL) & 1UL) != 0;

    // --- SUB-MODES ---
    if (_sub == SUB_ARCHIVE) {
      _task->clearPersonalUnread();
      int idx = (archive_head - archive_offset + kArchiveMax) % kArchiveMax;
      auto e = &archive[idx];
      char age[12];
      formatAgeShort(now_rtc, e->timestamp, age, sizeof(age));
      snprintf(tmp, sizeof(tmp), "%d/%d | %s", archive_offset + 1, archive_count, age);
      renderTopBar(display, "ЛС", tmp, blink);
      cyber::on(display);
      display.drawTextEllipsized(0, 15, display.width(), e->origin);
      display.setCursor(0, 25);
      archive_total_pages = display.printWordWrapPaged(e->msg, display.width(), archive_page, 3);
      cyber::footer(display, archive_total_pages > 1 ? "1x:лист Уд:ответ" : "1x:след Уд:ответ");
      return 3000;
    }

    if (_sub == SUB_QUICK_REPLY) {
      renderTopBar(display, "ОТВЕТ", target_name, blink);
      cyber::ListRow rows[kQuickTemplateCount];
      for (int i = 0; i < kQuickTemplateCount; i++) rows[i] = { kQuickTemplates[i], nullptr };
      cyber::list(display, rows, kQuickTemplateCount, quick_idx);
      cyber::footer(display, "1x:фраза Уд:слать");
      return 3000;
    }

    if (_sub == SUB_CONTACTS) {
      snprintf(tmp, sizeof(tmp), "(%d)", ui_contacts_count);
      renderTopBar(display, "КОНТ", tmp, blink);
      if (ui_contacts_count == 0) {
        cyber::empty(display, "// СПИСОК ПУСТ", "");
      } else {
        static char texts[kMaxUiContacts][34];
        static char rights[kMaxUiContacts][10];
        cyber::ListRow rows[kMaxUiContacts];
        for (int i = 0; i < ui_contacts_count; i++) {
          auto& c = ui_contacts[i];
          snprintf(texts[i], sizeof(texts[i]), "%s%s", c.is_fav ? "*" : "", c.name);
          if (c.out_path_len == OUT_PATH_UNKNOWN) snprintf(rights[i], sizeof(rights[i]), "?");
          else snprintf(rights[i], sizeof(rights[i]), "%uх", (unsigned)(c.out_path_len & 63));
          rows[i] = { texts[i], rights[i] };
        }
        cyber::list(display, rows, ui_contacts_count, contact_idx);
      }
      cyber::footer(display, "1x:след Уд:действие");
      return 3000;
    }

    if (_sub == SUB_CONTACT_ACT && contact_idx < ui_contacts_count) {
      auto& c = ui_contacts[contact_idx];
      renderTopBar(display, "КОНТ", c.name, blink);
      static const char* kActLabels[4] = {
        "Написать шаблон...",
        "Трасса / Маршрут",
        "Сбросить маршрут",
        "< К списку"
      };
      cyber::ListRow rows[4];
      for (int i = 0; i < 4; i++) rows[i] = { kActLabels[i], nullptr };
      cyber::list(display, rows, 4, contact_act_idx);
      cyber::footer(display, "1x:вниз Удерж:выбор");
      return 3000;
    }

    if (_sub == SUB_TRACE) {
      renderTopBar(display, "ТРАСС", trace_target_name, blink);
      cyber::on(display);
      if (trace_waiting) {
        display.drawTextCentered(display.width() / 2, 25,
          trace_is_direct ? "Трассировка SNR..." : "Поиск маршрута...");
        int sec = (int)((millis() - trace_sent_ms) / 1000UL);
        snprintf(tmp, sizeof(tmp), "Жду отклик (%dс)", sec);
        display.drawTextCentered(display.width() / 2, 39, tmp);
        return 500;
      } else if (!trace_has_result) {
        display.drawTextCentered(display.width() / 2, 26, "Нет ответа на трассу");
        cyber::footer(display, "Уд:повтор  2x:назад");
        return 2000;
      } else if (trace_is_direct) {
        snprintf(tmp, sizeof(tmp), "ОК за %luмс (%u пр.)",
                 (unsigned long)trace_rtt_ms, (unsigned)trace_hop_count);
        display.setCursor(0, 15);
        display.print(tmp);
        if (trace_hop_count == 1) {
          snprintf(tmp, sizeof(tmp), "Туда:    %+.1f дБ SNR", trace_snrs_x4[0] / 4.0f);
          display.setCursor(0, 27);
          display.print(tmp);
          snprintf(tmp, sizeof(tmp), "Обратно: %+.1f дБ SNR", trace_final_snr_x4 / 4.0f);
          display.setCursor(0, 39);
          display.print(tmp);
        } else {
          int y = 26;
          for (uint8_t i = 0; i < trace_hop_count && i < 2; i++, y += 10) {
            snprintf(tmp, sizeof(tmp), "%u) [%02X] SNR %+.1fдБ",
                     (unsigned)(i + 1), trace_hashes[i], trace_snrs_x4[i] / 4.0f);
            display.setCursor(0, y);
            display.print(tmp);
          }
          snprintf(tmp, sizeof(tmp), "Вход к нам: %+.1fдБ", trace_final_snr_x4 / 4.0f);
          display.setCursor(0, 45);
          display.print(tmp);
        }
        cyber::footer(display, "Уд:повтор  2x:назад");
        return 2000;
      } else {
        snprintf(tmp, sizeof(tmp), "Путь найден (%luмс):", (unsigned long)trace_rtt_ms);
        display.setCursor(0, 16);
        display.print(tmp);
        if (trace_hop_count == 0) {
          display.setCursor(0, 30);
          display.print("Прямая связь (0 хоп.)");
        } else {
          snprintf(tmp, sizeof(tmp), "Хопов: %u", (unsigned)trace_hop_count);
          display.setCursor(0, 28);
          display.print(tmp);
          int pos = 0;
          tmp[0] = 0;
          for (uint8_t i = 0; i < trace_hop_count && i < 5; i++) {
            pos += snprintf(tmp + pos, sizeof(tmp) - pos, "%s%02X", (i > 0) ? "->" : "", trace_hashes[i]);
          }
          display.setCursor(0, 40);
          display.print(tmp);
        }
        cyber::footer(display, "Уд:ещё раз  2x:назад");
        return 2000;
      }
    }

    if (_sub == SUB_HUB_MENU) {
      renderTopBar(display, "ХАБ", "пульт", blink);
      char itemBuf[kHubMenuItems][40];
      snprintf(itemBuf[0], 40, "Пинг / Сводка");
      snprintf(itemBuf[1], 40, "%s", hub_auto_walk ? "Стоп тест покр." : "Тест покр. (15с)");
      snprintf(itemBuf[2], 40, "Трасса SNR (2x)");
      snprintf(itemBuf[3], 40, "Wi-Fi статус хаба");
      snprintf(itemBuf[4], 40, "Переподкл. Wi-Fi");
      snprintf(itemBuf[5], 40, "LNA хаба: ВКЛ");
      snprintf(itemBuf[6], 40, "LNA хаба: ВЫКЛ");
      snprintf(itemBuf[7], 40, "Перезагрузить хаб");
      snprintf(itemBuf[8], 40, "< Назад");
      cyber::ListRow rows[kHubMenuItems];
      for (int i = 0; i < kHubMenuItems; i++) rows[i] = { itemBuf[i], nullptr };
      cyber::list(display, rows, kHubMenuItems, hub_menu_idx);
      cyber::footer(display, "1x:вниз Удерж:выбор");
      return 3000;
    }

    if (_sub == SUB_HUB_CLI) {
      renderTopBar(display, "ХАБ", hub_cli_cmd, blink);
      cyber::on(display);
      if (hub_cli_waiting) {
        display.drawTextCentered(display.width() / 2, 26, "Команда по LoRa...");
        int sec = (int)((millis() - hub_cli_sent_ms) / 1000UL);
        snprintf(tmp, sizeof(tmp), "Жду ответ (%dс)", sec);
        display.drawTextCentered(display.width() / 2, 40, tmp);
        return 500;
      } else if (hub_cli_reply[0] == 0) {
        display.drawTextCentered(display.width() / 2, 24, "Хаб не ответил");
        display.drawTextCentered(display.width() / 2, 38, "(8с, повтори позже)");
        cyber::footer(display, "2x: назад");
        return 2000;
      } else {
        display.setCursor(0, 15);
        hub_cli_total_pages = display.printWordWrapPaged(hub_cli_reply, display.width(), hub_cli_page, 4);
        cyber::footer(display, (hub_cli_total_pages > 1) ? "1x:лист  2x:назад" : "2x: назад");
        return 3000;
      }
    }

    if (_sub == SUB_HUB_REBOOT_CFG) {
      renderTopBar(display, "ХАБ", "ребут", blink);
      cyber::confirm(display, "РЕБУТ ХАБА?", "Хаб перезагрузится", "~1 мин без связи", "Удерж:ДА  1x:отмена");
      return 2000;
    }

    if (_sub == SUB_MENU) {
      renderTopBar(display, "МЕНЮ", "", blink);
      static const char* kLedLabels[3] = { "ВКЛ", "НОЧЬ", "ВЫКЛ" };
      char itemBuf[kMenuItems][40];
      snprintf(itemBuf[0], 40, "PA: %s", _node_prefs->radio_fem_txgain ? "ТУРБО -> ЭКО" : "ЭКО -> ТУРБО");
      snprintf(itemBuf[1], 40, "Маяк в сеть");
      snprintf(itemBuf[2], 40, "Поиск репитеров");
      snprintf(itemBuf[3], 40, "Профиль МСК: %s", mowAllOk() ? "OK" : "!!");
      snprintf(itemBuf[4], 40, "LED ЛС: %s", kLedLabels[_node_prefs->led_dnd_mode % 3]);
      snprintf(itemBuf[5], 40, "BLE: %s", _task->isBluetoothEnabled() ? "ВКЛ -> ВЫКЛ" : "ВЫКЛ -> ВКЛ");
      snprintf(itemBuf[6], 40, "SOS в канал");
      wolfScrLoad();
      snprintf(itemBuf[7], 40, "Экран: %u сек", (unsigned)kScrSecs[g_scr_idx]);
      snprintf(itemBuf[8], 40, "На USB всегда: %s", g_scr_usb_on ? "ДА" : "НЕТ");
      snprintf(itemBuf[9], 40, "BLE окно 10м: %s", g_ble_win_on ? "ВКЛ" : "ВЫКЛ");
      snprintf(itemBuf[10], 40, "Выключить (Сон)");
      snprintf(itemBuf[11], 40, "< На Главную");
      cyber::ListRow rows[kMenuItems];
      for (int i = 0; i < kMenuItems; i++) rows[i] = { itemBuf[i], nullptr };
      cyber::list(display, rows, kMenuItems, menu_idx);
      cyber::footer(display, "1x:вниз Удерж:выбор");
      return 3000;
    }

    if (_sub == SUB_MOW_CFG) {
      renderTopBar(display, "СИС", "МСК", blink);
      cyber::confirm(display, "ПРОФИЛЬ МСК?", "868.731  SF7  CR7", "BW62.5 хеш2Б UTC+3", "Удерж:ДА  1x:отмена");
      return 2000;
    }

    if (_sub == SUB_SOS_CFG) {
      renderTopBar(display, "МЕНЮ", "SOS", blink);
      cyber::confirm(display, "ОТПРАВИТЬ SOS?", "Канал0 + избранные", "ТУРБО, до 3 попыток", "Удерж:SOS  1x:отмена");
      return 2000;
    }

#if UI_DISCOVER_SCREEN
    if (_sub == SUB_DISCOVER) {
      renderTopBar(display, "СКАН", "репитеры", blink);
      cyber::on(display);
      if (disc_nodes_count == 0) {
        display.drawTextCentered(display.width() / 2, 28,
          (millis() < discovery_req_time + 5000) ? "Сканирую эфир..." : "Никого не найдено");
      } else {
        int y = 15;
        for (int i = 0; i < (int)disc_nodes_count && i < 3; i++, y += 12) {
          auto a = &discovered[i];
          char nm[24];
          if (a->name[0]) strncpy(nm, a->name, sizeof(nm) - 1);
          else mesh::Utils::toHex(nm, a->pubkey_prefix, 4);
          nm[sizeof(nm) - 1] = 0;
          snprintf(tmp, sizeof(tmp), "%+.0f/%+.0f", a->snr_out, a->snr_in);
          int sw = display.getTextWidth(tmp);
          display.drawTextEllipsized(0, y, display.width() - sw - 2, nm);
          display.setCursor(display.width() - sw - 1, y);
          display.print(tmp);
        }
      }
      cyber::footer(display, "1x:скан Уд:трасса");
      return (millis() < discovery_req_time + 5000) ? 700 : 3000;
    }
#endif

    if (_sub == SUB_SHUTDOWN_CFG) {
      renderTopBar(display, "МЕНЮ", "выкл.", blink);
      if (_shutdown_init) {
        cyber::empty(display, "Ухожу в сон...", "отпусти кнопку");
      } else {
        cyber::confirm(display, "ВЫКЛЮЧИТЬ?", "Пейджер уйдёт в сон", "Разбудит кнопка", "Удерж:ДА  1x:отмена");
      }
      return 1000;
    }

    // --- TOP-LEVEL 7-SCREEN CAROUSEL ---
    static const char* kTabs[HomePage::Count] = { "ДОМ", "ЛС", "КОНТ", "ЭФИР", "ХАБ", "СИС", "МЕНЮ" };
    char title[24];
    title[0] = 0;
    if (_page == HomePage::FIRST) snprintf(title, sizeof(title), "%s", _node_prefs->node_name);
    else if (_page == HomePage::INBOX) snprintf(title, sizeof(title), "личные+@");
    else if (_page == HomePage::AIR) snprintf(title, sizeof(title), "%.3f", _node_prefs->freq);
    else if (_page == HomePage::HUB) {
      char hub_short[16];   // first word of the hub's name: the title fits ~8 glyphs next to the tab and battery
      firstWordOf(kHubSet ? hubName() : "", hub_short, sizeof(hub_short), 6);
      if (hub_has_data) snprintf(title, sizeof(title), "%s %dс", hub_short, (int)((millis() - hub_rx_time) / 1000UL));
      else snprintf(title, sizeof(title), "%s", hub_short);
    } else if (_page == HomePage::SYS) {
      static const char* kSysTitles[5] = { "диагн.", "МСК", "сон/ISR", "о софте", "батарея" };
      snprintf(title, sizeof(title), "%s", kSysTitles[_sys_view % 5]);
    } else if (_page == HomePage::MENU) {
      snprintf(title, sizeof(title), "YLGR %s", cyber::shortVerTag(FIRMWARE_VERSION));
    }
    renderTopBar(display, kTabs[_page], title, blink);

    if (_page == HomePage::FIRST) {
      cyber::HomeView v;
      memset(&v, 0, sizeof(v));
      if (now_rtc > 1700000000UL) {
        DateTime dt(now_rtc + (int32_t)_node_prefs->tz_offset * 3600);
        static const char* kDow[7] = { "ВС", "ПН", "ВТ", "СР", "ЧТ", "ПТ", "СБ" };
        snprintf(v.time, sizeof(v.time), "%02d:%02d", dt.hour(), dt.minute());
        snprintf(v.date, sizeof(v.date), "%s %02d.%02d", kDow[dt.dayOfTheWeek() % 7], dt.day(), dt.month());
      } else {
        snprintf(v.time, sizeof(v.time), "--:--");
        snprintf(v.date, sizeof(v.date), "НЕТ ВРЕМЕНИ");
      }
      v.ble = _task->hasConnection() ? 2 : (_task->isBluetoothEnabled() ? 1 : 0);
      snprintf(v.pin, sizeof(v.pin), "%06lu", (unsigned long)the_mesh.getBLEPin());
      v.paTurbo = _node_prefs->radio_fem_txgain != 0;
      v.mowOk = mowAllOk();
      v.blink = blink;

      // Smart row: unread Personal/Tag -> outgoing ACK status -> RF noise/SNR
      int dm_u = _task->getDmUnread();
      int tg_u = _task->getTagUnread();
      bool show_out_status = (out_state == OUT_WAIT_ACK || out_state == OUT_RETRY_TURBO) ||
                             ((out_state == OUT_DELIVERED || out_state == OUT_NO_ACK) &&
                              (millis() - out_done_ms < 45000UL));
      if (dm_u > 0 || tg_u > 0) {
        v.kind = 1;
        if (dm_u > 0 && tg_u > 0) snprintf(v.line, sizeof(v.line), "ЛС:%d ТЕГ:%d", dm_u, tg_u);
        else if (dm_u > 0) snprintf(v.line, sizeof(v.line), "НОВОЕ ЛС: %d", dm_u);
        else snprintf(v.line, sizeof(v.line), "НОВЫЙ @ТЕГ: %d", tg_u);
        snprintf(v.hint, sizeof(v.hint), "Уд:чит");
      } else if (show_out_status) {
        if (out_state == OUT_WAIT_ACK) {
          v.kind = 2;
          snprintf(v.line, sizeof(v.line), "Жду ACK: %s", out_target_name);
        } else if (out_state == OUT_RETRY_TURBO) {
          v.kind = 2;
          snprintf(v.line, sizeof(v.line), "Повтор 28dB: %s", out_target_name);
        } else if (out_state == OUT_DELIVERED) {
          v.kind = 3;
          snprintf(v.line, sizeof(v.line), "ОК доставл. %luмс", (unsigned long)out_rtt_ms);
        } else {
          v.kind = 4;
          snprintf(v.line, sizeof(v.line), "Нет ACK: %s", out_target_name);
        }
      } else {
        v.kind = 0;
        snprintf(v.line, sizeof(v.line), "ШУМ %d  SNR %+.1f",
                 (int)radio_driver.getNoiseFloor(), (float)radio_driver.getLastSNR());
      }

      // Battery: volts + remaining time estimate (Light Sleep when BLE is off); on USB there is nothing to estimate
      uint16_t mv = battMv();
      int pct = lipoPercentFromMv(mv);
      snprintf(v.volt, sizeof(v.volt), "%.2fВ", mv / 1000.0f);
      float rate = 0;
      int left_h = 0;
      const uint16_t ref_mv = wolfdiag::g_rtc.batt_ref_mv;
      if (board.isExternalPowered()) {
        snprintf(v.est, sizeof(v.est), "USB");
      } else if (wolfExtPower()) {
        snprintf(v.est, sizeof(v.est), "ЗАР");
      } else if (ref_mv != 0 && wolfBattRate(lipoPercentFromMv(ref_mv), pct, wolfdiag::g_rtc.batt_secs, rate, left_h)) {
        // измеренный расход с момента отключения питания (без «~»), а не прикидка
        if (left_h >= 48) snprintf(v.est, sizeof(v.est), "%dд", (left_h + 12) / 24);
        else snprintf(v.est, sizeof(v.est), "%dч", left_h);
      } else if (!_task->isBluetoothEnabled()) {
        int est_hrs = (pct * 110) / 100;   // ~4.5 days in ESP32-S3 Light Sleep (~8 mA), not measured
        if (est_hrs >= 48) snprintf(v.est, sizeof(v.est), "~%dд", (est_hrs + 12) / 24);
        else snprintf(v.est, sizeof(v.est), "~%dч", est_hrs);
      } else {
        int est_hrs = (pct * (_node_prefs->radio_fem_txgain ? 24 : 32)) / 100;
        snprintf(v.est, sizeof(v.est), "~%dч", est_hrs);
      }
      cyber::home(display, v);
      return (out_state == OUT_WAIT_ACK || out_state == OUT_RETRY_TURBO) ? 800 : 3000;

    } else if (_page == HomePage::INBOX) {
      _task->clearPersonalUnread();
      cyber::on(display);
      if (archive_count == 0) {
        cyber::empty(display, "// НЕТ СООБЩЕНИЙ", "(каналы скрыты)");
        cyber::footer(display, "Удерж: написать конт.");
      } else {
        auto latest = &archive[archive_head];
        char age[12];
        formatAgeShort(now_rtc, latest->timestamp, age, sizeof(age));
        int aw = display.getTextWidth(age);
        display.drawTextEllipsized(0, 16, display.width() - aw - 2, latest->origin);
        display.setCursor(display.width() - aw - 1, 16);
        display.print(age);

        display.setCursor(0, 27);
        display.printWordWrapPaged(latest->msg, display.width(), 0, 2);
        snprintf(tmp, sizeof(tmp), "Уд:архив (%d) и ответ", archive_count);
        cyber::footer(display, tmp);
      }

    } else if (_page == HomePage::CONTACTS) {
      refreshContactsList();
      if (ui_contacts_count == 0) {
        cyber::empty(display, "// КОНТАКТОВ НЕТ", "");
        cyber::footer(display, "Удерж: маяк в сеть");
      } else {
        bool status = (out_state == OUT_WAIT_ACK || out_state == OUT_RETRY_TURBO) ||
                      (out_state == OUT_DELIVERED && (millis() - out_done_ms < 60000UL));
        int n = status ? 2 : 3;
        if (n > ui_contacts_count) n = ui_contacts_count;
        static char texts[3][34];
        static char rights[3][20];
        cyber::ListRow rows[3];
        for (int i = 0; i < n; i++) {
          auto& c = ui_contacts[i];
          char age[12];
          formatAgeShort(now_rtc, c.last_seen, age, sizeof(age));
          snprintf(texts[i], sizeof(texts[i]), "%s%s", c.is_fav ? "*" : "", c.name);
          if (c.out_path_len == OUT_PATH_UNKNOWN) snprintf(rights[i], sizeof(rights[i]), "? %s", age);
          else snprintf(rights[i], sizeof(rights[i]), "%uх %s", (unsigned)(c.out_path_len & 63), age);
          rows[i] = { texts[i], rights[i] };
        }
        cyber::list(display, rows, n, -1, n);
        cyber::on(display);
        if (status) {
          if (out_state == OUT_DELIVERED) snprintf(tmp, sizeof(tmp), "ОК: %s (%luмс)", out_target_name, (unsigned long)out_rtt_ms);
          else snprintf(tmp, sizeof(tmp), "Жду ACK -> %s...", out_target_name);
          display.drawTextEllipsized(0, 41, display.width(), tmp);
        }
        snprintf(tmp, sizeof(tmp), "Удерж: все конт. (%d)", ui_contacts_count);
        cyber::footer(display, tmp);
      }

    } else if (_page == HomePage::AIR) {
      if (spec_inited && (millis() - spec_last_ms > 30000UL)) {   // page was away for a while: history is stale
        spec_inited = false;
        spec_pkts_per_min = 0;
      }
      if (!spec_inited) {
        spec_last_ms = 0;
        int8_t nf = (int8_t)constrain(radio_driver.getNoiseFloor(), -125, -50);
        for (int i = 0; i < kSpecBars; i++) spec_rssi[i] = nf;
        spec_last_pkts = radio_driver.getPacketsRecv();
        spec_last_min_ms = millis();
        spec_inited = true;
      }
      if (spec_last_ms == 0 || (millis() - spec_last_ms >= 300UL)) {   // render() can be called far more often than we want samples
        int cur = (int)radio_driver.getCurrentRSSI();
        if (cur == 0 || cur < -130) cur = radio_driver.getNoiseFloor();
        spec_cur_rssi = cur;
        spec_rssi[spec_idx] = (int8_t)constrain(cur, -125, -50);
        spec_idx = (spec_idx + 1) % kSpecBars;
        spec_last_ms = millis();
        if (spec_last_ms == 0) spec_last_ms = 1;
      }
      const int cur_rssi = spec_cur_rssi;

      unsigned long elapsed = millis() - spec_last_min_ms;
      if (elapsed >= 15000UL) {
        uint32_t now_pkts = radio_driver.getPacketsRecv();
        spec_pkts_per_min = (uint16_t)(((now_pkts - spec_last_pkts) * 60000UL) / elapsed);
        spec_last_pkts = now_pkts;
        spec_last_min_ms = millis();
      }

      cyber::on(display);
      snprintf(tmp, sizeof(tmp), "Шум:%d Пак/м:%u", cur_rssi, (unsigned)spec_pkts_per_min);
      display.setCursor(0, 16);
      display.print(tmp);

      cyber::spectrum(display, spec_rssi, kSpecBars, spec_idx);

      the_mesh.getRecentlyHeard(recent, UI_RECENT_LIST_SIZE);
      for (int i = 0; i < 2; i++) {
        auto a = &recent[i];
        if (!a->name[0]) continue;
        int y = 44 + i * 10;
        char age[12];
        formatAgeShort(now_rtc, a->recv_timestamp, age, sizeof(age));
        char hp[8];
        uint8_t hops = (a->path_len == 0xFF) ? 0 : (a->path_len & 0x3F);
        snprintf(hp, sizeof(hp), "%uх ", (unsigned)hops);
        int hw = display.getTextWidth(hp);
        int tw = display.getTextWidth(age);
        display.setCursor(0, y);
        display.print(hp);
        display.drawTextEllipsized(hw, y, display.width() - hw - tw - 2, a->name);
        display.setCursor(display.width() - tw - 1, y);
        display.print(age);
      }
      return 300;

    } else if (_page == HomePage::HUB) {
      if (hub_waiting && (millis() - hub_req_time < 6000UL)) {
        cyber::empty(display, hub_auto_walk ? "Хаб [АВТО 15с]" : hubName(), "Опрос по LoRa...");
        return 500;
      } else if (hub_waiting) {
        hub_waiting = false;
        cyber::empty(display, hubName(), "Нет ответа (6с)");
        cyber::footer(display, "Удерж: повторить");
      } else if (hub_has_data) {
        char v0[24], v1[24], v2[28], v3[28];
        char c_rx[8], c_tx[8], c_er[8], up_s[12];
        const bool walk_wait = hub_auto_walk && walk_ok == 0;   // no reply yet in this walk: hub data below is from before it
        if (hub_auto_walk) {
          if (walk_ok == 0) snprintf(v0, sizeof(v0), "0/%u --", (unsigned)walk_sent);
          else snprintf(v0, sizeof(v0), "%u/%u %d..%dдБ", (unsigned)walk_ok, (unsigned)walk_sent, (int)walk_min_rssi, (int)walk_max_rssi);
        } else {
          fmtDur(hub_uptime, up_s, sizeof(up_s));
          fmtCnt(hub_errors, c_er, sizeof(c_er));
          snprintf(v0, sizeof(v0), "%s Ош:%s", up_s, c_er);
        }
        fmtCnt(hub_rx_pkts, c_rx, sizeof(c_rx));
        fmtCnt(hub_tx_pkts, c_tx, sizeof(c_tx));
        if (walk_wait) {
          snprintf(v1, sizeof(v1), "--");
          snprintf(v2, sizeof(v2), "--");
          snprintf(v3, sizeof(v3), "--");
        } else {
          snprintf(v1, sizeof(v1), "%d SNR%+.1f", (int)hub_rssi, hub_snr);
          // Real hub counters reach 5 digits within days (69k RX after 80 h), so packets get their own row:
          // 'RX/TX 69.3k/20.4k' fits 21 glyphs even at 4294M/4294M. Flood/direct split: web panel and /api/health.
          snprintf(v2, sizeof(v2), "%d %.2fВ", (int)hub_noise, hub_batt_mv / 1000.0f);
          snprintf(v3, sizeof(v3), "%s/%s", c_rx, c_tx);
        }
        cyber::KvRow rows[4] = {
          { hub_auto_walk ? "АВТО" : "АПТАЙМ", v0, 0 }, { "RSSI", v1, 0 }, { "ШУМ/ПИТ", v2, 0 }, { "RX/TX", v3, 0 }
        };
        cyber::kv(display, rows, 4);
        cyber::footer(display, hub_auto_walk ? "Удерж: пульт / стоп" : "Удерж: пульт хаба");
        return 1000;
      } else {
        cyber::empty(display, hubName(), kHubSet ? "Сводка и LoRa-пульт" : "Задаётся при сборке");
        cyber::footer(display, "Удерж: открыть пульт");
      }

    } else if (_page == HomePage::SYS) {
      char v0[24], v1[24], v2[28], v3[28];
      cyber::KvRow rows[4];
      if (_sys_view == 0) {
        uint8_t rn = wolfdiag::g_rtc.reason_now;
        snprintf(v0, sizeof(v0), "%s x%lu", wolfdiag::reasonName(rn), (unsigned long)wolfdiag::g_rtc.boot_count);
        v1[0] = 0;
        for (int i = 1; i <= 2 && i < wolfdiag::g_hist.n; i++) {
          size_t l = strlen(v1);
          snprintf(v1 + l, sizeof(v1) - l, "%s%s", l ? " " : "", wolfdiag::reasonName(wolfdiag::g_hist.r[i]));
        }
        if (!v1[0]) snprintf(v1, sizeof(v1), "--");
        char up_s[16], pv_s[16];
        fmtDur(millis() / 1000UL, up_s, sizeof(up_s));
        fmtDur(wolfdiag::g_prev_uptime_s, pv_s, sizeof(pv_s));
        snprintf(v2, sizeof(v2), "%s (был %s)", up_s, pv_s);
        snprintf(v3, sizeof(v3), "%s %.2fВ %luK", board.isExternalPowered() ? "USB" : (wolfExtPower() ? "ЗАР" : "БАТ"), battMv() / 1000.0f,
                 (unsigned long)(ESP.getFreeHeap() / 1024UL));
        rows[0] = { "СБРОС", v0, (uint8_t)(wolfdiag::reasonBad(rn) ? 2 : 1) };
        rows[1] = { "ПРЕД.", v1, 0 };
        rows[2] = { "UP", v2, 0 };
        rows[3] = { "ПИТ.", v3, 0 };
        cyber::kv(display, rows, 4);
        cyber::footer(display, "Удерж:вид  1x:далее");
      } else if (_sys_view == 2) {
        // прошлый запуск: циклов сна, вызовов ISR DIO1 (шторм = огромное число), тип прерывания DIO1 (1 фронт, 4/5 уровень)
        snprintf(v0, sizeof(v0), "%lu / %lu", (unsigned long)wolfdiag::g_rtc.sleeps, (unsigned long)wolfdiag::g_prev_sleeps);
        snprintf(v1, sizeof(v1), "%lu", (unsigned long)wolfdiag::g_prev_isr);
        snprintf(v2, sizeof(v2), "%u / %u", (unsigned)wolfdiag::g_rtc.dio1_type, (unsigned)wolfdiag::g_prev_dio1_type);
        snprintf(v3, sizeof(v3), "%luK", (unsigned long)(ESP.getFreeHeap() / 1024UL));
        rows[0] = { "СОН", v0, 0 };
        rows[1] = { "ISR пред", v1, (uint8_t)(wolfdiag::g_prev_isr > 200000UL ? 2 : 0) };
        rows[2] = { "DIO1", v2, (uint8_t)((wolfdiag::g_rtc.dio1_type == 1) ? 1 : 2) };
        rows[3] = { "КУЧА", v3, 0 };
        cyber::kv(display, rows, 4);
        cyber::footer(display, "сейчас / прошлый");
      } else if (_sys_view == 3) {
        rows[0] = { "СОФТ", FIRMWARE_VERSION, 0 };
        rows[1] = { "АВТОР", "by RudyWolf", 0 };
        rows[2] = { "БАЗА", "MeshCore 1.18.0+", 0 };
        rows[3] = { "ПЛАТА", "Heltec V4.2 PA", 0 };
        cyber::kv(display, rows, 4);
        cyber::footer(display, "Удерж:вид  1x:далее");
      } else if (_sys_view == 4) {
        // расход, измеренный самим пейджером: время на батарее и падение заряда с момента отключения питания
        const bool ext = wolfExtPower();
        const uint32_t bs = wolfdiag::g_rtc.batt_secs;
        const uint16_t ref = wolfdiag::g_rtc.batt_ref_mv;
        const int p1 = lipoPercentFromMv(battMv());
        const int p0 = ref ? lipoPercentFromMv(ref) : p1;
        char dur[16];
        fmtDur(bs, dur, sizeof(dur));
        float rate = 0;
        int left_h = 0;
        snprintf(v0, sizeof(v0), "%s", board.isExternalPowered() ? "USB" : (ext ? "ЗАРЯДКА" : "БАТАРЕЯ"));
        if (ext) {
          snprintf(v1, sizeof(v1), "--");
          snprintf(v2, sizeof(v2), "%d%%", p1);
          snprintf(v3, sizeof(v3), "--");
        } else if (!ref) {
          snprintf(v1, sizeof(v1), "--");
          snprintf(v2, sizeof(v2), "%d%%", p1);
          snprintf(v3, sizeof(v3), "жду 2 мин");
        } else {
          snprintf(v1, sizeof(v1), "%s", dur);
          snprintf(v2, sizeof(v2), "%d%% > %d%%", p0, p1);
          if (wolfBattRate(p0, p1, bs, rate, left_h)) snprintf(v3, sizeof(v3), "%.1f%%/ч %dч", rate, left_h);
          else snprintf(v3, sizeof(v3), "мало данных");
        }
        rows[0] = { "ПИТАНИЕ", v0, 0 };
        rows[1] = { "НА БАТАРЕЕ", v1, 0 };
        rows[2] = { "ЗАРЯД", v2, 0 };
        rows[3] = { "РАСХОД", v3, 0 };
        cyber::kv(display, rows, 4);
        cyber::footer(display, "Удерж:вид  1x:далее");
      } else {
        snprintf(v0, sizeof(v0), "%.3f", _node_prefs->freq);
        snprintf(v1, sizeof(v1), "%.1f %u %u", _node_prefs->bw, (unsigned)_node_prefs->sf, (unsigned)_node_prefs->cr);
        snprintf(v2, sizeof(v2), "%uБ", (unsigned)(_node_prefs->path_hash_mode + 1));
        snprintf(v3, sizeof(v3), "UTC%+d", (int)_node_prefs->tz_offset);
        rows[0] = { "ЧАСТОТА", v0, (uint8_t)(mowFreqOk(_node_prefs->freq) ? 1 : 2) };
        rows[1] = { "BW SF CR", v1, (uint8_t)((_node_prefs->bw > 62.44f && _node_prefs->bw < 62.56f && _node_prefs->sf == 7 && _node_prefs->cr == 7) ? 1 : 2) };
        rows[2] = { "ХЕШ ПУТИ", v2, (uint8_t)(_node_prefs->path_hash_mode == 1 ? 1 : 2) };
        rows[3] = { "ПОЯС", v3, (uint8_t)(_node_prefs->tz_offset == 3 ? 1 : 2) };
        cyber::kv(display, rows, 4);
        cyber::footer(display, mowAllOk() ? "Удерж:вид  1x:далее" : "Удерж:применить МСК");
      }
      return 3000;

    } else if (_page == HomePage::MENU) {
      static const char* kLedModes[3] = { "ВКЛ", "НОЧЬ", "ВЫКЛ" };
      char v0[24], v1[24], v2[24];
      snprintf(v0, sizeof(v0), "%s %ddBm", _node_prefs->radio_fem_txgain ? "ТУРБО" : "ЭКО", (int)_node_prefs->tx_power_dbm);
      snprintf(v1, sizeof(v1), "%s", kLedModes[_node_prefs->led_dnd_mode % 3]);
      snprintf(v2, sizeof(v2), "%s", _task->isBluetoothEnabled() ? "ВКЛ" : "СОН");
      cyber::KvRow rows[4] = {
        { "PA / TX", v0, 0 },
        { "LED ЛС", v1, 0 },
        { "BLE", v2, 0 },
        { "СОФТ", "Ylgr by RudyWolf", 0 }
      };
      cyber::kv(display, rows, 4);
      cyber::footer(display, "Удерж: открыть меню");
    }

    return 4000;
  }

  bool handleInput(char c) override {
    // Universal Back / Home on double-click (KEY_PREV)
    if (c == KEY_PREV || c == KEY_LEFT) {
      if (_sub == SUB_QUICK_REPLY || _sub == SUB_TRACE || _sub == SUB_HUB_CLI) {
        _sub = _reply_return_sub;
        return true;
      }
      if (_sub == SUB_HUB_REBOOT_CFG) {
        _sub = SUB_HUB_MENU;
        return true;
      }
      if (_sub == SUB_CONTACT_ACT) {
        _sub = SUB_CONTACTS;
        return true;
      }
      if (_sub != SUB_NONE) {
        _sub = SUB_NONE;
        return true;
      }
      hub_auto_walk = false;
      _page = HomePage::FIRST;
      return true;
    }

    // --- SUB-MODES ---
    if (_sub == SUB_ARCHIVE) {
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        if (archive_page + 1 < archive_total_pages) {
          archive_page++;
        } else {
          archive_page = 0;
          archive_offset = (archive_offset + 1) % archive_count;
        }
        return true;
      }
      if (c == KEY_ENTER) {
        int idx = (archive_head - archive_offset + kArchiveMax) % kArchiveMax;
        auto& e = archive[idx];
        target_is_direct = e.is_direct;
        memcpy(target_pub_prefix, e.pub_prefix, 6);
        target_channel_idx = e.channel_idx;
        StrHelper::strncpy(target_name, e.sender_label, sizeof(target_name));
        quick_idx = 0;
        _reply_return_sub = SUB_ARCHIVE;
        _sub = SUB_QUICK_REPLY;
        return true;
      }
      return false;
    }

    if (_sub == SUB_QUICK_REPLY) {
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        quick_idx = (quick_idx + 1) % kQuickTemplateCount;
        return true;
      }
      if (c == KEY_ENTER) {
        if (target_is_direct) {
          startTrackedSend(target_pub_prefix, target_name, kQuickTemplates[quick_idx]);
        } else {
          bool ok = the_mesh.sendQuickChannelMsg(target_channel_idx, kQuickTemplates[quick_idx]);
          _task->notify(UIEventType::ack);
          _task->showAlert(ok ? "Отправлено в канал!" : "Ошибка отправки", 1100);
        }
        _sub = SUB_NONE;
        return true;
      }
      return false;
    }

    if (_sub == SUB_CONTACTS) {
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        if (ui_contacts_count > 0) {
          contact_idx = (contact_idx + 1) % ui_contacts_count;
        }
        return true;
      }
      if (c == KEY_ENTER) {
        if (ui_contacts_count > 0) {
          contact_act_idx = 0;
          _sub = SUB_CONTACT_ACT;
        } else {
          _sub = SUB_NONE;
        }
        return true;
      }
      return false;
    }

    if (_sub == SUB_CONTACT_ACT) {
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        contact_act_idx = (contact_act_idx + 1) % 4;
        return true;
      }
      if (c == KEY_ENTER && contact_idx < ui_contacts_count) {
        auto& ct = ui_contacts[contact_idx];
        if (contact_act_idx == 0) {
          target_is_direct = true;
          memcpy(target_pub_prefix, ct.pub_prefix, 6);
          StrHelper::strncpy(target_name, ct.name, sizeof(target_name));
          quick_idx = 0;
          _reply_return_sub = SUB_CONTACTS;
          _sub = SUB_QUICK_REPLY;
        } else if (contact_act_idx == 1) {
          _reply_return_sub = SUB_CONTACTS;
          startTraceFor(ct.pub_prefix, 6, ct.name);
        } else if (contact_act_idx == 2) {
          if (the_mesh.resetContactPath(ct.pub_prefix, 6)) {
            ct.out_path_len = OUT_PATH_UNKNOWN;
            _task->showAlert("Маршрут сброшен!", 1000);
          }
          _sub = SUB_CONTACTS;
        } else {
          _sub = SUB_CONTACTS;
        }
        return true;
      }
      return false;
    }

    if (_sub == SUB_TRACE) {
      if (c == KEY_ENTER) {
        startTraceFor(trace_target_prefix, 6, trace_target_name);
        return true;
      }
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        _sub = _reply_return_sub;
        return true;
      }
      return false;
    }

    if (_sub == SUB_HUB_MENU) {
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        hub_menu_idx = (hub_menu_idx + 1) % kHubMenuItems;
        return true;
      }
      if (c == KEY_ENTER) {
        if (hub_menu_idx == 0) {
          _sub = SUB_NONE;
          if (!sendHubPing()) hubMissingAlert();
        } else if (hub_menu_idx == 1) {
          _sub = SUB_NONE;
          if (hub_auto_walk) {
            hub_auto_walk = false;
            _task->showAlert("Тест покр.: СТОП", 900);
          } else if (!kHubSet) {
            hubMissingAlert();
          } else {
            hub_auto_walk = true;
            walk_sent = 0;
            walk_ok = 0;
            walk_min_rssi = 0;
            walk_max_rssi = -150;
            hub_last_auto_ms = millis();
            hub_walk_start_ms = hub_last_auto_ms;
            _task->showAlert("Тест покр.: 15с ВКЛ", 1000);
            sendHubPing();
          }
        } else if (hub_menu_idx == 2) {
          _reply_return_sub = SUB_HUB_MENU;
          if (kHubSet) startTraceFor(kHubPubPrefix, 6, hubName());
          else hubMissingAlert();
        } else if (hub_menu_idx == 3) {
          sendHubRemoteCmd("get wifi.status", "Wi-Fi Хаба");
        } else if (hub_menu_idx == 4) {
          sendHubRemoteCmd("wifi.reconnect", "Wi-Fi Реконнект");
        } else if (hub_menu_idx == 5) {
          sendHubRemoteCmd("set radio.fem.rxgain on", "LNA Хаба ВКЛ");
        } else if (hub_menu_idx == 6) {
          sendHubRemoteCmd("set radio.fem.rxgain off", "LNA Хаба ВЫКЛ");
        } else if (hub_menu_idx == 7) {
          _sub = SUB_HUB_REBOOT_CFG;
        } else {
          _sub = SUB_NONE;
        }
        return true;
      }
      return false;
    }

    if (_sub == SUB_HUB_CLI) {
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        if (hub_cli_total_pages > 1) {
          hub_cli_page = (hub_cli_page + 1) % hub_cli_total_pages;
        } else {
          _sub = SUB_HUB_MENU;
        }
        return true;
      }
      if (c == KEY_ENTER) {
        _sub = SUB_HUB_MENU;
        return true;
      }
      return false;
    }

    if (_sub == SUB_HUB_REBOOT_CFG) {
      if (c == KEY_ENTER) {
        sendHubRemoteCmd("reboot", "Ребут Хаба");
        return true;
      }
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        _sub = SUB_HUB_MENU;
        return true;
      }
      return false;
    }

    if (_sub == SUB_MENU) {
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        menu_idx = (menu_idx + 1) % kMenuItems;
        return true;
      }
      if (c == KEY_ENTER) {
        if (menu_idx == 0) {
          char rbuf[64] = {0};
          const char* cmd = _node_prefs->radio_fem_txgain ? "set radio.fem.txgain off" : "set radio.fem.txgain on";
          if (board.handleCommand(cmd, 0, rbuf)) {
            the_mesh.savePrefs();
            _task->notify(UIEventType::ack);
            _task->showAlert(_node_prefs->radio_fem_txgain ? "PA: ТУРБО (28dBm)" : "PA: ЭКО (Bypass)", 1100);
          }
        } else if (menu_idx == 1) {
          _task->notify(UIEventType::ack);
          _task->showAlert(the_mesh.advertFlood() ? "Маяк ушёл в сеть!" : "Ошибка маяка..", 1100);
          _sub = SUB_NONE;
        } else if (menu_idx == 2) {
#if UI_DISCOVER_SCREEN
          _sub = SUB_DISCOVER;
          sendDiscoverRequest();
#endif
        } else if (menu_idx == 3) {
          _confirm_return = SUB_MENU;
          _sub = SUB_MOW_CFG;
        } else if (menu_idx == 4) {
          _node_prefs->led_dnd_mode = (_node_prefs->led_dnd_mode + 1) % 3;
          the_mesh.savePrefs();
          static const char* kAlerts[3] = {
            "LED ЛС: всегда ВКЛ",
            "LED ЛС: тихо 23-08",
            "LED ЛС: ВЫКЛ"
          };
          _task->showAlert(kAlerts[_node_prefs->led_dnd_mode], 1000);
        } else if (menu_idx == 5) {
          _task->manualBleToggle();
          _task->showAlert(_task->isBluetoothEnabled() ? "BLE: ВКЛ" : "BLE: ВЫКЛ", 900);
        } else if (menu_idx == 6) {
          _sub = SUB_SOS_CFG;
        } else if (menu_idx == 7) {
          wolfScrLoad();
          g_scr_idx = (g_scr_idx + 1) % 5;
          wolfScrSave();
          static char scr_alert[24];
          snprintf(scr_alert, sizeof(scr_alert), "Экран: %u сек", (unsigned)kScrSecs[g_scr_idx]);
          _task->showAlert(scr_alert, 900);
        } else if (menu_idx == 8) {
          wolfScrLoad();
          g_scr_usb_on = g_scr_usb_on ? 0 : 1;
          wolfScrSave();
          _task->showAlert(g_scr_usb_on ? "USB: экран всегда" : "USB: экран гаснет", 900);
        } else if (menu_idx == 9) {
          wolfScrLoad();
          g_ble_win_on = g_ble_win_on ? 0 : 1;
          wolfScrSave();
          _task->showAlert(g_ble_win_on ? "BLE окно: ВКЛ" : "BLE окно: ВЫКЛ", 900);
        } else if (menu_idx == 10) {
          _sub = SUB_SHUTDOWN_CFG;
        } else {
          _sub = SUB_NONE;
          _page = HomePage::FIRST;
        }
        return true;
      }
      return false;
    }

#if UI_DISCOVER_SCREEN
    if (_sub == SUB_DISCOVER) {
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        if (millis() > discovery_req_time + 4000) sendDiscoverRequest();
        return true;
      }
      if (c == KEY_ENTER) {
        if (disc_nodes_count > 0) {
          auto& d = discovered[0];
          char nm[24];
          if (d.name[0]) StrHelper::strncpy(nm, d.name, sizeof(nm));
          else mesh::Utils::toHex(nm, d.pubkey_prefix, 4);
          _reply_return_sub = SUB_DISCOVER;
          startTraceFor(d.pubkey_prefix, 6, nm);
        } else if (millis() > discovery_req_time + 4000) {
          sendDiscoverRequest();
        }
        return true;
      }
      return false;
    }
#endif

    if (_sub == SUB_MOW_CFG) {
      if (c == KEY_ENTER) {
        the_mesh.applyMowProfile();
        _task->notify(UIEventType::ack);
        _task->showAlert("Профиль МСК применён", 1400);
        _sub = _confirm_return;
        return true;
      }
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        _sub = _confirm_return;
        return true;
      }
      return false;
    }

    if (_sub == SUB_SOS_CFG) {
      if (c == KEY_ENTER) {
        // Show "queued" first: sendSos() may report a channel-only session (no favourites) synchronously
        // through onSosStatus(), and that more precise text must not be overwritten here.
        _task->showAlert("SOS в очереди", 1600);
        int n = the_mesh.sendSos();
        _task->notify(UIEventType::ack);
        if (n <= 0) _task->showAlert("Ошибка SOS", 1600);
        _sub = SUB_NONE;
        return true;
      }
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        _sub = SUB_MENU;
        return true;
      }
      return false;
    }

    if (_sub == SUB_SHUTDOWN_CFG) {
      if (c == KEY_ENTER) {
        _shutdown_init = true;
        return true;
      }
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        _sub = SUB_MENU;
        return true;
      }
      return false;
    }

    // --- TOP-LEVEL 6-SCREEN CAROUSEL ---
    if (c == KEY_NEXT || c == KEY_RIGHT) {
      if (_page == HomePage::HUB) hub_auto_walk = false;
      _page = (_page + 1) % HomePage::Count;
      return true;
    }

    if (c == KEY_ENTER) {
      if (_page == HomePage::FIRST) {
        if (archive_count > 0 && _task->getPersonalUnread() > 0) {
          _task->clearPersonalUnread();
          _page = HomePage::INBOX;
          _sub = SUB_ARCHIVE;
          archive_offset = 0;
          archive_page = 0;
        } else {
          refreshContactsList();
          if (ui_contacts_count > 0) {
            _page = HomePage::CONTACTS;
            _sub = SUB_CONTACTS;
          } else {
            _task->showAlert(the_mesh.advertFlood() ? "Маяк ушёл в сеть!" : "Ошибка маяка..", 1000);
          }
        }
        return true;
      }
      if (_page == HomePage::INBOX) {
        if (archive_count > 0) {
          _sub = SUB_ARCHIVE;
          archive_offset = 0;
          archive_page = 0;
        } else {
          refreshContactsList();
          if (ui_contacts_count > 0) {
            _page = HomePage::CONTACTS;
            _sub = SUB_CONTACTS;
          }
        }
        return true;
      }
      if (_page == HomePage::CONTACTS) {
        refreshContactsList();
        if (ui_contacts_count > 0) {
          _sub = SUB_CONTACTS;
        } else {
          _task->showAlert(the_mesh.advertFlood() ? "Маяк ушёл в сеть!" : "Ошибка маяка..", 1000);
        }
        return true;
      }
      if (_page == HomePage::AIR) {
#if UI_DISCOVER_SCREEN
        _sub = SUB_DISCOVER;
        sendDiscoverRequest();
#endif
        return true;
      }
      if (_page == HomePage::HUB) {
        hub_menu_idx = 0;
        _sub = SUB_HUB_MENU;
        return true;
      }
      if (_page == HomePage::SYS) {
        if (_sys_view == 1 && !mowAllOk()) {
          _confirm_return = SUB_NONE;
          _sub = SUB_MOW_CFG;
        } else {
          _sys_view = (_sys_view + 1) % 5;   // 0 диагностика, 1 профиль МСК, 2 сон/прерывания, 3 о софте
        }
        return true;
      }
      if (_page == HomePage::MENU) {
        _sub = SUB_MENU;
        menu_idx = 0;
        return true;
      }
    }
    return false;
  }
};

void UITask::begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs) {
  _display = display;
  _sensors = sensors;
  _auto_off = millis() + wolfAutoOffMs();
  _msgcount = 0;
  _dm_unread = 0;
  _tag_unread = 0;

#if defined(PIN_USER_BTN)
  user_btn.begin();
#endif
#if defined(PIN_USER_BTN_ANA)
  analog_btn.begin();
#endif

  _node_prefs = node_prefs;

  if (_display != NULL) {
    _display->turnOn();
  }

#ifdef PIN_BUZZER
  buzzer.begin();
  buzzer.quiet(_node_prefs->buzzer_quiet);
  buzzer.startup();
#endif

#ifdef PIN_VIBRATION
  vibration.begin();
#endif

  ui_started_at = millis();
  last_ble_activity_ms = ui_started_at;   // start the 15 min BLE auto-sleep timer at boot, not at the first phone connection
  _alert_expiry = 0;

  splash = new SplashScreen(this);
  home = new HomeScreen(this, &rtc_clock, sensors, node_prefs);
  msg_preview = nullptr;
  setCurrScreen(splash);
}

void UITask::showAlert(const char* text, int duration_millis) {
  StrHelper::strncpy(_alert, text, sizeof(_alert));
  _alert_expiry = millis() + duration_millis;
}

void UITask::notify(UIEventType t) {
#if defined(PIN_BUZZER)
  switch (t) {
    case UIEventType::contactMessage:
      buzzer.play("MsgRcv3:d=4,o=6,b=200:32e,32g,32b,16c7");
      break;
    case UIEventType::channelMessage:
      buzzer.play("kerplop:d=16,o=6,b=120:32g#,32c#");
      break;
    case UIEventType::ack:
      buzzer.play("ack:d=32,o=8,b=120:c");
      break;
    default:
      break;
  }
#endif

#ifdef PIN_VIBRATION
  if (t != UIEventType::none) {
    vibration.trigger();
  }
#endif
}

void UITask::onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) {
  (void)sender_timestamp;
  if (kHubSet && txt_type == TXT_TYPE_CLI_DATA && memcmp(from.id.pub_key, kHubPubPrefix, 6) == 0) {
    if (home) {
      ((HomeScreen *)home)->handleHubCliReply(text);
      _next_refresh = 0;
    }
    return;
  }
  if (!(txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_SIGNED_PLAIN)) return;

  uint8_t path_len = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  _dm_unread++;
  if (home) {
    ((HomeScreen *)home)->addPersonalMsg(true, from.id.pub_key, 0, path_len, from.name, text);
  }
  wakeBleIfAutoSlept();

  // NEVER auto-turn-on the display on incoming messages!
  if (_display != NULL && _display->isOn()) {
    char toast[48];
    snprintf(toast, sizeof(toast), "[ЛС] %s", from.name);
    showAlert(toast, 1300);
    _next_refresh = 0;
  }

  if (!hasConnection()) {
    notify(UIEventType::contactMessage);
  }
}

void UITask::onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) {
  // Strictly ignore all public/group channel chatter UNLESS it explicitly @tags our node name!
  const char* my_name = _node_prefs ? _node_prefs->node_name : nullptr;
  if (!isPersonalChannelMention(text, my_name)) {
    return;
  }

  uint8_t path_len = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  int found_ch = the_mesh.findChannelIdx(channel_details.channel);
  uint8_t ch_idx = (found_ch >= 0) ? (uint8_t)found_ch : 0;

  _tag_unread++;
  if (home) {
    ((HomeScreen *)home)->addPersonalMsg(false, nullptr, ch_idx, path_len, channel_details.name, text);
  }
  wakeBleIfAutoSlept();

  // NEVER auto-turn-on the display on incoming @tags!
  if (_display != NULL && _display->isOn()) {
    char toast[48];
    snprintf(toast, sizeof(toast), "[@ТЕГ] %s", channel_details.name);
    showAlert(toast, 1300);
    _next_refresh = 0;
  }

  if (!hasConnection()) {
    notify(UIEventType::contactMessage);
  }
}

void UITask::onQueueSizeChanged(int msgcount) {
  _msgcount = msgcount;
  if (msgcount == 0) {
    // Phone synced all messages over BLE -> clear unread badge on pager too
    clearPersonalUnread();
  }
}

void UITask::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
  (void)contact;
  (void)is_new;
  (void)path_len;
  (void)path;
}

void UITask::onContactPathUpdated(const ContactInfo &contact) {
  if (home && ((HomeScreen *)home)->handlePathDiscovered(contact)) {
    _next_refresh = 0;
  }
}

void UITask::onControlDataRecv(const mesh::Packet* packet) {
#if UI_DISCOVER_SCREEN
  if (packet->payload_len >= 14 && (packet->payload[0] & 0xF0) == CTL_TYPE_NODE_DISCOVER_RESP) {
    ((HomeScreen *) home)->handleDiscoverResponse(packet);
    _next_refresh = 0;
  }
#endif
}

void UITask::onACKRecv(uint32_t ack_crc) {
  if (home && ((HomeScreen *)home)->handleAckReceived(ack_crc)) {
    _next_refresh = 0;
  }
}

// SOS delivery progress from MyMesh. An SOS is an emergency, so unlike ordinary messages this alert
// wakes the screen (the result may arrive after the display auto-off) and keeps it on a bit longer.
void UITask::onSosStatus(uint8_t acked, uint8_t total, bool done) {
  char msg[48];   // bytes, not glyphs: Cyrillic is 2 bytes per letter in UTF-8
  if (!done) {
    if (acked == 0) return;
    snprintf(msg, sizeof(msg), "SOS: ACK %u/%u", (unsigned)acked, (unsigned)total);
  } else if (total == 0) {
    snprintf(msg, sizeof(msg), "SOS: ушло в канал");
  } else if (acked == 0) {
    snprintf(msg, sizeof(msg), "SOS: нет ACK");
  } else {
    snprintf(msg, sizeof(msg), "SOS: ACK %u/%u", (unsigned)acked, (unsigned)total);
  }
  if (_display != NULL && !_display->isOn()) {
    _display->turnOn();
    updateDayNightContrast();
  }
  showAlert(msg, done ? 4000 : 2000);
  const unsigned long keep_until = millis() + (done ? 6000UL : 3000UL);
  if ((long)(keep_until - _auto_off) > 0) _auto_off = keep_until;   // never shorten the normal timeout
  _next_refresh = 0;
  notify(UIEventType::ack);
}

void UITask::onTraceRecv(mesh::Packet *pkt, uint32_t tag, uint32_t auth_code, uint8_t flags,
                         const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) {
  (void)auth_code;
  if (home && ((HomeScreen *)home)->handleTraceReceived(pkt, tag, flags, path_snrs, path_hashes, path_len)) {
    _next_refresh = 0;
  }
}

bool UITask::onUnhandledResponse(const ContactInfo &from, uint32_t tag, const uint8_t* data, uint8_t len) {
  (void)from;
  if (home && ((HomeScreen *)home)->handleHubResponse(tag, data, len)) {
    _next_refresh = 0;
    return true;
  }
  return false;
}

bool UITask::isLedAllowedNow() const {
  if (!_node_prefs) return true;
  if (_node_prefs->led_dnd_mode == 2) return false; // Always OFF
  if (_node_prefs->led_dnd_mode == 1) {             // Quiet Night 23:00..07:59 local
    uint32_t now = rtc_clock.getCurrentTime();
    if (now > 1700000000UL) {
      DateTime dt(now + (int32_t)_node_prefs->tz_offset * 3600);
      uint8_t hr = dt.hour();
      if (hr >= 23 || hr < 8) return false;
    }
  }
  return true;
}

void UITask::userLedHandler() {
#ifdef PIN_STATUS_LED
  int cur_time = millis();
  if (cur_time > next_led_change) {
    if (led_state == 0) {
      led_state = 1;
      last_led_increment = (getPersonalUnread() > 0 && isLedAllowedNow()) ? LED_ON_MSG_MILLIS : LED_ON_MILLIS;
      next_led_change = cur_time + last_led_increment;
    } else {
      led_state = 0;
      next_led_change = cur_time + LED_CYCLE_MILLIS - last_led_increment;
    }
    digitalWrite(PIN_STATUS_LED, led_state == LED_STATE_ON);
  }
#elif defined(P_LORA_TX_LED)
  // Unread personal/tag indicator on Heltec V4 LED (GPIO35): brief 30ms pulse every 5s ONLY for DMs/@tags
  static unsigned long last_unread_blink = 0;
  static bool unread_led_on = false;
  unsigned long now = millis();
  if (getPersonalUnread() > 0 && isLedAllowedNow()) {
    if (!unread_led_on && (now - last_unread_blink >= 5000UL)) {
      digitalWrite(P_LORA_TX_LED, HIGH);
      unread_led_on = true;
      last_unread_blink = now;
    } else if (unread_led_on && (now - last_unread_blink >= 30UL)) {
      digitalWrite(P_LORA_TX_LED, LOW);
      unread_led_on = false;
    }
  } else if (unread_led_on) {
    digitalWrite(P_LORA_TX_LED, LOW);
    unread_led_on = false;
  }
#endif
}

void UITask::setCurrScreen(UIScreen* c) {
  curr = c;
  _next_refresh = 100;
}

void UITask::shutdown(bool restart) {
  the_mesh.flushDirtyContacts();
#ifdef PIN_BUZZER
  buzzer.shutdown();
  uint32_t buzzer_timer = millis();
  while (buzzer.isPlaying() && (millis() - 2500) < buzzer_timer)
    buzzer.loop();
#endif

  if (restart) {
    _board->reboot();
  } else {
    display.forceFullRefresh();
    display.clear();
    display.endFrame();
    _board->powerOff();
  }
}

bool UITask::isButtonPressed() const {
#ifdef PIN_USER_BTN
  return user_btn.isPressed();
#else
  return false;
#endif
}

void UITask::loop() {
  char c = 0;
#if UI_HAS_JOYSTICK
  int ev = user_btn.check();
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_ENTER);
  }
  ev = joystick_left.check();
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_LEFT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_LEFT);
  }
  ev = joystick_right.check();
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_RIGHT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_RIGHT);
  }
  ev = back_btn.check();
  if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
#elif defined(PIN_USER_BTN)
  int ev = user_btn.check();
  #ifdef UI_HAS_NAV_INPUT
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    display.turnOff();
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    c = handleDoubleClick(KEY_SELECT);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
  #else
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_NEXT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    c = handleDoubleClick(KEY_PREV);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
  #endif
#endif
#if defined(UI_HAS_ROTARY_INPUT)
  RotaryInputEvent rotaryEv = rotary_input.poll();
  if (c == 0 && _display != NULL && _display->isOn()) {
    if (rotaryEv == RotaryInputEvent::Next) {
      c = KEY_NEXT;
    } else if (rotaryEv == RotaryInputEvent::Prev) {
      c = KEY_PREV;
    }
  }
#endif
#if defined(PIN_USER_BTN_ANA)
  if (abs(millis() - _analogue_pin_read_millis) > 10) {
    int ev = analog_btn.check();
    if (ev == BUTTON_EVENT_CLICK) {
      c = checkDisplayOn(KEY_NEXT);
    } else if (ev == BUTTON_EVENT_LONG_PRESS) {
      c = handleLongPress(KEY_ENTER);
    } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
      c = handleDoubleClick(KEY_PREV);
    } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
      c = handleTripleClick(KEY_SELECT);
    }
    _analogue_pin_read_millis = millis();
  }
#endif
#if defined(BACKLIGHT_BTN)
  if (millis() > next_backlight_btn_check) {
    bool touch_state = digitalRead(PIN_BUTTON2);
#if defined(DISP_BACKLIGHT)
    digitalWrite(DISP_BACKLIGHT, !touch_state);
#elif defined(EXP_PIN_BACKLIGHT)
    expander.digitalWrite(EXP_PIN_BACKLIGHT, !touch_state);
#endif
    next_backlight_btn_check = millis() + 300;
  }
#endif

  if (c != 0 && curr) {
    curr->handleInput(c);
    _auto_off = millis() + wolfAutoOffMs();
    _next_refresh = 100;
  }

  userLedHandler();

#ifdef PIN_BUZZER
  if (buzzer.isPlaying()) buzzer.loop();
#endif

  if (curr) curr->poll();

  {  // Ylgr: раз в 5 с — замер батареи для детектора зарядки и для учёта расхода (СИС -> «батарея»)
    static unsigned long last_pwr = 0, acc_ms = 0;
    const unsigned long now = millis();
    // вне передачи: под током передатчика батарея просаживается на 100+ мВ, такой замер только мешает
    if ((last_pwr == 0 || now - last_pwr >= 5000UL) && radio_driver.isInRecvMode()) {
      const unsigned long dt = (last_pwr == 0) ? 0 : (now - last_pwr);
      last_pwr = now;
      wolfPowerSample(getBattMilliVolts(), now);
      if (wolfExtPower()) {                       // на питании учёт обнуляется: считаем с момента отключения
        wolfdiag::g_rtc.batt_secs = 0;
        wolfdiag::g_rtc.batt_ref_mv = 0;
        acc_ms = 0;
      } else {
        acc_ms += dt;
        wolfdiag::g_rtc.batt_secs += acc_ms / 1000UL;
        acc_ms %= 1000UL;
        // опорную точку берём через 2 минуты после отключения питания, когда батарея «отдохнула» от зарядки
        if (wolfdiag::g_rtc.batt_ref_mv == 0 && wolfdiag::g_rtc.batt_secs >= 120UL && wolfBattMedianMv() != 0) {
          wolfdiag::g_rtc.batt_ref_mv = wolfBattMedianMv();
          wolfdiag::g_rtc.batt_secs = 0;          // время считаем от опорной точки
        }
      }
    }
  }

  // Auto-sleep BLE after 15 minutes of no phone connected on battery -> unlocks ESP32-S3 Light Sleep (~4-5 days!)
  if (hasConnection() || board.isExternalPowered()) {
    last_ble_activity_ms = millis();
    ble_win_open = false;
    if (ble_auto_slept) wakeBleIfAutoSlept();
  } else if (ble_win_open) {
    // окно рекламы после авто-сна: телефон не подключился за 30 с — снова гасим BLE до следующего окна
    if ((long)(millis() - ble_win_until_ms) >= 0) {
      ble_win_open = false;
      if (isBluetoothEnabled()) disableBluetooth();
      ble_win_next_ms = millis() + 600000UL;
    }
  } else if (isBluetoothEnabled() && last_ble_activity_ms != 0 && (millis() - last_ble_activity_ms > 900000UL)) {
    disableBluetooth();
    ble_auto_slept = true;
    ble_win_next_ms = millis() + 600000UL;
  } else if (ble_auto_slept && g_ble_win_on && !isBluetoothEnabled() && (long)(millis() - ble_win_next_ms) >= 0) {
    // Ylgr: раз в 10 минут на 30 с включаем рекламу BLE, чтобы телефон переподключился без нажатия кнопки
    enableBluetooth();
    ble_win_open = true;
    ble_win_until_ms = millis() + 30000UL;
  }

  // "На USB всегда": проверяется постоянно, а не только в момент нажатия кнопки
  wolfScrLoad();
  const bool scr_hold = g_scr_usb_on && wolfExtPower();
  if (scr_hold && _display != NULL && !_display->isOn()) {
    _display->turnOn();
    updateDayNightContrast();
    _next_refresh = 0;
  }

  if (_display != NULL && _display->isOn()) {
    if (scr_hold) _auto_off = millis() + wolfAutoOffMs();   // после отключения USB погаснет по обычному таймауту
    if (millis() >= _next_refresh && curr) {
      updateDayNightContrast();
      _display->startFrame();
      int delay_millis = curr->render(*_display);
      if (millis() < _alert_expiry) {
        _display->setTextSize(1);
        int y = _display->height() / 3;
        int p = _display->height() / 32;
        _display->setColor(UIColor::popup_bkg);
        _display->fillRect(p, y, _display->width() - p*2, y);
        _display->setColor(UIColor::popup_txt);
        _display->drawRect(p, y, _display->width() - p*2, y);
        _display->drawTextCentered(_display->width() / 2, y + p*3, _alert);
        _next_refresh = _alert_expiry;
      } else {
        _next_refresh = millis() + delay_millis;
      }
      _display->endFrame();
    }
#if AUTO_OFF_MILLIS > 0
    if (home && ((HomeScreen *)home)->isCoverageWalkActive()) {
      _auto_off = millis() + 20000UL;
    }
    if (millis() > _auto_off) {
      _display->turnOff();
    }
#endif
  }

#ifdef PIN_VIBRATION
  vibration.loop();
#endif

  {  // MeshWolf: сторож экрана — раз в 10 с проверяем I2C и при отказе переинициализируем панель
    static unsigned long last_chk = 0;
    if (millis() - last_chk > 10000UL) {
      last_chk = millis();
      if (_display != NULL && _display->isOn() && !_display->isAlive()) {
        _display->turnOff();
        _display->turnOn();
        _next_refresh = 0;
      }
    }
  }


#ifdef AUTO_SHUTDOWN_MILLIVOLTS
  if (millis() > next_batt_chck) {
    // Decide on the resting level (median-filtered history, sampled outside LoRa TX) and require
    // 3 consecutive low checks (~24 s), so one TX voltage sag cannot power the pager off.
    static uint8_t low_batt_cnt = 0;
    const uint16_t milliVolts = wolfBattMedianMv();
    if (milliVolts > 0 && milliVolts < AUTO_SHUTDOWN_MILLIVOLTS && !board.isExternalPowered()) {
      if (low_batt_cnt < 255) low_batt_cnt++;
    } else {
      low_batt_cnt = 0;
    }
    if (low_batt_cnt >= 3 && !the_mesh.isSosActive()) {   // an SOS session (max ~150 s) gets to finish first
      {
        if (_display != NULL) {
          _display->startFrame();
          _display->setTextSize(1);
          _display->setColor(UIColor::warning_txt);
          _display->drawTextCentered(_display->width() / 2, 22, "Батарея разряжена!");
          _display->drawTextCentered(_display->width() / 2, 38, "Ухожу в сон...");
          _display->endFrame();
          if (_display->isEink() == false) { delay(3000); }
        }
        shutdown();
      }
    }
    next_batt_chck = millis() + 8000;
  }
#endif
}

void UITask::updateDayNightContrast() {
  if (!_display || !_node_prefs) return;
  uint32_t now = rtc_clock.getCurrentTime();
  if (now > 1700000000UL) {
    DateTime dt(now + (int32_t)_node_prefs->tz_offset * 3600);
    uint8_t hr = dt.hour();
    _display->setContrast((hr >= 8 && hr < 21) ? 0xCF : 0x20);
  } else {
    _display->setContrast(0x9F);
  }
}

// Menu toggle: restart the auto-sleep timer on enable, drop the auto-sleep/window state on disable
void UITask::manualBleToggle() {
  if (isBluetoothEnabled()) {
    disableBluetooth();
    ble_auto_slept = false;
    ble_win_open = false;
  } else {
    enableBluetooth();
    last_ble_activity_ms = millis();
    ble_auto_slept = false;
    ble_win_open = false;
  }
}

void UITask::wakeBleIfAutoSlept() {
  last_ble_activity_ms = millis();
  ble_win_open = false;
  if (ble_auto_slept) {
    ble_auto_slept = false;
    enableBluetooth();
  }
}

void UITask::onWakeFromLightSleepButton() {
  if (_display != NULL && !_display->isOn()) {
    _display->turnOn();
    updateDayNightContrast();
    wakeBleIfAutoSlept();
    _auto_off = millis() + wolfAutoOffMs();
    _next_refresh = 0;
  }
}

char UITask::checkDisplayOn(char c) {
  if (_display != NULL) {
    if (!_display->isOn()) {
      _display->turnOn();   // 1 click wakes display cleanly without skipping a page
      updateDayNightContrast();
      wakeBleIfAutoSlept();
      c = 0;
    }
    _auto_off = millis() + wolfAutoOffMs();
    _next_refresh = 0;
  }
  return c;
}

char UITask::handleLongPress(char c) {
  if (millis() - ui_started_at < 8000) {
    the_mesh.enterCLIRescue();
    c = 0;
  } else if (_display != NULL && !_display->isOn()) {
    // Pocket Lock: ignore accidental long presses while display is asleep!
    c = 0;
  }
  return c;
}

char UITask::handleDoubleClick(char c) {
  return checkDisplayOn(c);
}

char UITask::handleTripleClick(char c) {
  char res = checkDisplayOn(c);
#ifdef PIN_BUZZER
  toggleBuzzer();
  return 0;
#else
  return res;
#endif
}

bool UITask::getGPSState() {
  if (_sensors != NULL) {
    int num = _sensors->getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(_sensors->getSettingName(i), "gps") == 0) {
        return !strcmp(_sensors->getSettingValue(i), "1");
      }
    }
  }
  return false;
}

void UITask::toggleGPS() {
  if (_sensors != NULL) {
    int num = _sensors->getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(_sensors->getSettingName(i), "gps") == 0) {
        if (strcmp(_sensors->getSettingValue(i), "1") == 0) {
          _sensors->setSettingValue("gps", "0");
          _node_prefs->gps_enabled = 0;
          notify(UIEventType::ack);
        } else {
          _sensors->setSettingValue("gps", "1");
          _node_prefs->gps_enabled = 1;
          notify(UIEventType::ack);
        }
        the_mesh.savePrefs();
        showAlert(_node_prefs->gps_enabled ? "GPS: ВКЛ" : "GPS: ВЫКЛ", 800);
        _next_refresh = 0;
        break;
      }
    }
  }
}

void UITask::toggleBuzzer() {
#ifdef PIN_BUZZER
  if (buzzer.isQuiet()) {
    buzzer.quiet(false);
    notify(UIEventType::ack);
  } else {
    buzzer.quiet(true);
  }
  _node_prefs->buzzer_quiet = buzzer.isQuiet();
  the_mesh.savePrefs();
  showAlert(buzzer.isQuiet() ? "Звук: ВЫКЛ" : "Звук: ВКЛ", 800);
  _next_refresh = 0;
#endif
}
