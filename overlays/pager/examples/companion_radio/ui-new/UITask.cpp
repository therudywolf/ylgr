#include "UITask.h"
#include "PagerModes.h"
#include <helpers/TxtDataHelpers.h>
#include "../MyMesh.h"
#include "../YlgrMail.h"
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

// The optional fourth byte preserves the first three settings from older firmware.
static ylgr::Profile g_profile = ylgr::Phone;
static const uint16_t kScrSecs[5] = { 15, 30, 60, 120, 300 };
static uint8_t g_scr_idx = 0;       // индекс в kScrSecs
static uint8_t g_scr_usb_on = 0;    // 1 = на USB экран не гаснет
static uint8_t g_ble_win_on = 1;    // 1 = после авто-сна BLE раз в 10 мин открывать окно рекламы на 30 с
static bool g_scr_loaded = false;
static void wolfScrLoad() {
  if (g_scr_loaded) return;
  g_scr_loaded = true;
  File f = SPIFFS.open("/wolf_scr.bin", "r");
  if (!f) f = SPIFFS.open("/wolf_scr.old", "r");
  if (f) {
    uint8_t b[4] = {0, 0, 1, 0};
    const int n = (int)f.read(b, sizeof(b));
    if (n >= 2 && b[0] < 5 && b[1] < 2) { g_scr_idx = b[0]; g_scr_usb_on = b[1]; }
    if (n >= 3 && b[2] < 2) g_ble_win_on = b[2];
    if (n >= 4) g_profile = ylgr::profile(b[3]);
    f.close();
  }
}
static bool wolfScrSave() {
  File f = SPIFFS.open("/wolf_scr.tmp", "w");
  if (!f) return false;
  const uint8_t b[] = {g_scr_idx, g_scr_usb_on, g_ble_win_on, (uint8_t)g_profile};
  bool saved = f.write(b, sizeof(b)) == sizeof(b);
  f.close();
  if (!saved) return false;
  f = SPIFFS.open("/wolf_scr.tmp", "r");
  uint8_t check[sizeof(b)];
  if (!f || f.size() != sizeof(b) || f.read(check, sizeof(check)) != sizeof(b) ||
      memcmp(b, check, sizeof(b))) return false;
  f.close();
  if (SPIFFS.exists("/wolf_scr.bin")) {
    if (SPIFFS.exists("/wolf_scr.old") && !SPIFFS.remove("/wolf_scr.old")) return false;
    if (!SPIFFS.rename("/wolf_scr.bin", "/wolf_scr.old")) return false;
  }
  // Only rename commits a setting. On failure the previous record remains loadable.
  if (!SPIFFS.rename("/wolf_scr.tmp", "/wolf_scr.bin")) return false;
  if (SPIFFS.exists("/wolf_scr.old")) SPIFFS.remove("/wolf_scr.old");
  return true;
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

#ifndef UI_MSG_PREVIEW_SIZE
  #define UI_MSG_PREVIEW_SIZE 200
#endif

#include "icons.h"
#include "EclipseState.h"
#include "CyberUI.h"
#include "AirView.h"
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

using cyber::kQuickTemplateCount;
using cyber::kQuickTemplates;

// The optional build prefix is a default only. A local selection always uses a full identity.
#ifdef YLGR_HUB_PREFIX
static const uint8_t kHubPubPrefix[6] = { YLGR_HUB_PREFIX };
static constexpr bool kHubSet = true;
#else
static const uint8_t kHubPubPrefix[6] = { 0 };
static constexpr bool kHubSet = false;
#endif

static const char kPinFile[] = "/ylgr_hub.bin";
static const char kPinOld[] = "/ylgr_hub.old";
static const char kPinTmp[] = "/ylgr_hub.tmp";

static ylgr::HubPin loadHubPin() {
  ylgr::HubPin pin;
  const char* path = SPIFFS.exists(kPinFile) ? kPinFile : kPinOld;
  if (!SPIFFS.exists(path)) return pin;
  File f = SPIFFS.open(path, "r");
  uint8_t bytes[ylgr::HubPin::Size];
  if (!f || f.size() != sizeof(bytes) || !pin.decode(bytes, f.read(bytes, sizeof(bytes))))
    pin.mode = ylgr::HubPin::None;
  return pin;
}

static bool saveHubPin(const ylgr::HubPin& pin) {
  uint8_t bytes[ylgr::HubPin::Size], check[sizeof(bytes)];
  pin.encode(bytes);
  File f = SPIFFS.open(kPinTmp, "w");
  if (!f || f.write(bytes, sizeof(bytes)) != sizeof(bytes)) return false;
  f.close();
  f = SPIFFS.open(kPinTmp, "r");
  if (!f || f.size() != sizeof(bytes) || f.read(check, sizeof(check)) != sizeof(check) ||
      memcmp(bytes, check, sizeof(check))) return false;
  f.close();
  if (SPIFFS.exists(kPinFile)) {
    if (SPIFFS.exists(kPinOld) && !SPIFFS.remove(kPinOld)) return false;
    if (!SPIFFS.rename(kPinFile, kPinOld)) return false;
  }
  // On interrupted replacement the loader can still use the previous record.
  if (!SPIFFS.rename(kPinTmp, kPinFile)) return false;
  if (SPIFFS.exists(kPinOld)) SPIFFS.remove(kPinOld);
  return true;
}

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
    snprintf(l1, sizeof(l1), "%s SF%u", mow ? "MOW " : "РАДИО!", p ? (unsigned)p->sf : 0u);
    snprintf(l2, sizeof(l2), "%s x%lu", wolfdiag::reasonName(wolfdiag::g_rtc.reason_now),
             (unsigned long)wolfdiag::g_rtc.boot_count);
    snprintf(l3, sizeof(l3), "КОНТ %d", the_mesh.getNumContacts());
    cyber::splash(display, FIRMWARE_VERSION, l1, l2, l3, millis() - started_at);
    return (millis() < dismiss_after) ? 110 : 500;
  }

  void poll() override {
    if (millis() >= dismiss_after) {
      _task->gotoHomeScreen();
    }
  }
};

class HomeScreen : public UIScreen {
  // Seven-screen pager carousel:
  //   1 click  = Next screen / Next item
  //   Hold     = Enter / Execute
  //   2 clicks = Always Back / Home
  using HomePage = ylgr::Page;

  enum SubMode {
    SUB_NONE = 0,
    SUB_CHANNELS, SUB_THREAD, SUB_PIN, SUB_HEARD,
    SUB_TOOLS, SUB_MODE, SUB_MOW_INFO,
    SUB_ARCHIVE,       // Personal DMs and mentions, independent of the phone queue
    SUB_QUICK_REPLY,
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

  using Delivery = ylgr::AckWindow;

  UITask* _task;
  mesh::RTCClock* _rtc;
  SensorManager* _sensors;
  NodePrefs* _node_prefs;
  uint8_t _page = 0;
  uint8_t tool_idx = 0, mode_idx = 0, mow_info_page = 0;
  bool contacts_sampled = false;
  uint32_t contacts_sample_ms = 0;
  SubMode _sub = SUB_NONE;
  SubMode _reply_return_sub = SUB_NONE;
  bool _shutdown_init = false;
  YlgrAir::Cursor heard_cursor;

  using Mail = ylgr::MailArchive<UI_MSG_PREVIEW_SIZE>;
  using ArchiveEntry = Mail::Entry;
  static const int kArchiveMax = Mail::Capacity;
  Mail mailbox;
  ArchiveEntry (&archive)[kArchiveMax] = mailbox.entries;
  const int& archive_count = mailbox.count;
  ylgr::ArchiveWrites archive_writes;
  int archive_offset = 0, archive_page = 0, archive_total_pages = 1;

  using History = ylgr::ChannelHistory<UI_MSG_PREVIEW_SIZE>;
  History history;
  uint8_t channel_slots[MAX_GROUP_CHANNELS] = {};
  int channel_count = 0, channel_idx = 0;
  ylgr::ReplyTarget thread;
  ylgr::ReplyTarget shown_channel;
  int thread_post = -1, thread_page = 0, thread_pages = 1;

  // Quick message target & Outgoing ACK / Retry tracker
  int quick_idx = 0;
  ylgr::ReplyTarget target;
  char target_name[28] = "Контакт";

  Delivery outgoing;
  uint8_t out_key[PUB_KEY_SIZE] = {};
  char out_target_name[24] = {0};
  char out_text[48] = {0};

  // Contacts picker cache (up to 24 Favourites & recent contacts)
  struct ContactItem {
    uint8_t key[PUB_KEY_SIZE];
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
  ylgr::TraceTarget trace_target;
  char trace_target_name[24] = {0};
  uint8_t trace_hop_count = 0;
  int8_t trace_snrs_x4[10] = {0};
  uint8_t trace_hashes[MAX_PATH_SIZE] = {0};
  uint8_t trace_hash_bytes = 1;
  int8_t trace_final_snr_x4 = 0;

  // Menu
  static const int kMenuItems = cyber::kMenuItems;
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
  eclipse::Activity activity;
  eclipse::Reaction reaction;
  char noticeName[36] = {};
  bool noticeTag = false;

  // Hub: full 52-byte telemetry, coverage walk and LoRa remote CLI
  ylgr::HubPin hub_pin = loadHubPin();
  ylgr::Binding build_peer{};
  int pin_idx = 0, pin_count = 0;
  ylgr::Binding pin_candidate{};
  bool pin_drawn = false;
  bool menu_admin = false;
  ylgr::HubRequest hub_status;
  bool hub_timed_out = false;
  bool hub_has_data = false;
  ylgr::CoverageWalk walk;
  int16_t hub_local_rssi = 0;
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

  static const int kHubMenuItems = cyber::kHubMenuItems;
  int hub_menu_idx = 0;
  ylgr::HubRequest hub_cli;
  uint32_t cli_sequence = 0;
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
      memcpy(cand.key, ci.id.pub_key, sizeof(cand.key));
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
    if (!trace_target.select(prefix, prefix_len)) {
      _task->showAlert("Проверь адресата", 1500);
      return;
    }
    if (label != trace_target_name) StrHelper::strncpy(trace_target_name, label, sizeof(trace_target_name));
    trace_waiting = false;
    trace_has_result = false;
    trace_hop_count = 0;
    trace_hash_bytes = 1;
    if (the_mesh.sendNodeTraceOrProbe(trace_target, tag, is_dir)) {
      trace_tag = tag;
      trace_is_direct = is_dir;
      trace_waiting = true;
      trace_sent_ms = millis();
      _sub = SUB_TRACE;
    } else {
      const auto* peer = the_mesh.lookupContactByPubKey(trace_target.key, trace_target.length);
      const uint8_t path = peer ? peer->out_path_len : OUT_PATH_UNKNOWN;
      if (!peer && trace_target.length == PUB_KEY_SIZE)
        _task->showAlert("Контакт не найден", 1700);
      else if (path != OUT_PATH_UNKNOWN && (path >> 6) == 2)
        _task->showAlert("Нет трассы для 3Б", 1700);
      else if (path != OUT_PATH_UNKNOWN && (path & 63) > 8)
        _task->showAlert("Путь длиннее 8 узлов", 1700);
      else
        _task->showAlert("Ошибка трассы", 1000);
    }
  }

  static ylgr::Binding channelBinding(const ChannelDetails& ch) {
    ylgr::Binding binding{};
    if (!ch.name[0]) return binding;
    // A name alone or a slot number alone can be reused by the phone.
    mesh::Utils::sha256(binding.id, sizeof(binding.id), ch.channel.secret, sizeof(ch.channel.secret),
                        reinterpret_cast<const uint8_t*>(ch.name), strnlen(ch.name, sizeof(ch.name)));
    return binding;
  }

  bool selectArchivedReply(int idx) {
    if (!mailbox.replyAllowed(archive_offset)) return false;
    const ArchiveEntry& e = archive[idx];
    ylgr::Binding id = mailbox.bindings[idx];
    if (e.is_direct) {
      // v1 and early v2 store only a prefix. Never pick the first of several matches.
      ContactInfo* peer = id.present() ? the_mesh.resolvePeer(id.id, PUB_KEY_SIZE)
                                       : the_mesh.resolvePeer(e.pub_prefix, sizeof(e.pub_prefix));
      if (!peer || memcmp(peer->id.pub_key, e.pub_prefix, sizeof(e.pub_prefix))) return false;
      memcpy(id.id, peer->id.pub_key, sizeof(id.id));
    } else {
      ChannelDetails ch;
      if (!id.present() || !the_mesh.getChannel(e.channel_idx, ch) ||
          !id.matches(channelBinding(ch).id)) return false;
    }
    target.select(e.is_direct, e.channel_idx, id);
    StrHelper::strncpy(target_name, e.sender_label, sizeof(target_name));
    return true;
  }

  void sendSelected(const char* text) {
    if (!target.direct) {
      ChannelDetails ch;
      if (!the_mesh.getChannel(target.slot, ch) ||
          !target.channelMatches(target.slot, channelBinding(ch))) {
        _task->showAlert("Канал изменён", 1600);
        return;
      }
      bool queued = the_mesh.sendQuickChannelMsg(target.slot, text);
      if (queued) {
        thread = target;
        thread_post = history.push(target.slot, target.binding, _rtc->getCurrentTime(), text, true);
        thread_page = 0;
        _page = HomePage::CHANNELS;
        _reply_return_sub = SUB_THREAD;
      }
      _task->showAlert(queued ? "Канал: без ACK" : "Ошибка отправки", 1300);
      return;
    }
    if (outgoing.busy() || the_mesh.isSosActive()) {
      _task->showAlert("Идёт отправка", 1200);
      return;
    }
    uint32_t ack = 0, timeout_ms = 0;
    if (!target.binding.present() ||
        !the_mesh.sendTrackedDirectMsg(target.binding.id, text, 0, ack, timeout_ms, PUB_KEY_SIZE)) {
      _task->showAlert("Ошибка отправки", 1100);
      return;
    }
    memcpy(out_key, target.binding.id, sizeof(out_key));
    StrHelper::strncpy(out_target_name, target_name, sizeof(out_target_name));
    StrHelper::strncpy(out_text, text, sizeof(out_text));
    outgoing.begin(ack, millis(), timeout_ms);
    _task->showAlert(ack ? "ЛС: жду ACK" : "ЛС: нет ACK", 1100);
  }

  void renderTopBar(DisplayDriver& display, const char* tab, const char* title) {
    cyber::header(display, tab, title, _sub == SUB_NONE ? ylgr::positionOf(g_profile, _page) : -1);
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

  bool confirming() const {
    return _sub == SUB_SOS_CFG || _sub == SUB_SHUTDOWN_CFG ||
           _sub == SUB_HUB_REBOOT_CFG || _sub == SUB_MOW_CFG;
  }

  void cancelReaction() { reaction.cancel(); }

  bool startReaction(const char* label, bool tag) {
    if (!reaction.begin(millis(), _page == HomePage::FIRST && _sub == SUB_NONE,
                        _task->isDisplayOn(), the_mesh.isSosActive())) return false;
    cyber::singleLine(noticeName, sizeof(noticeName), label);
    noticeTag = tag;
    return true;
  }

  void updateUnread() {
    int dm = 0, tags = 0;
    for (int i = 0; i < archive_count; ++i) {
      if (!mailbox.reads.unread(i)) continue;
      if (archive[mailbox.index(i)].is_direct) ++dm;
      else ++tags;
    }
    _task->setPersonalUnread(dm, tags);
  }

  int firstUnreadIndex() const { return mailbox.index(mailbox.reads.first(archive_count)); }

  void addChannelPost(uint8_t slot, const ChannelDetails& ch, const char* text) {
    const int added = history.push(slot, channelBinding(ch), _rtc->getCurrentTime(), text, false);
    if (added == thread_post) {
      thread_post = -1;
      thread_page = 0;
    }
  }

  void refreshChannels(int preferred = -1) {
    channel_count = channel_idx = 0;
    ChannelDetails ch;
    bool selected = false;
    for (int i = 0; i < MAX_GROUP_CHANNELS; ++i) {
      if (!the_mesh.getChannel(i, ch) || !ch.name[0]) continue;
      if (preferred == i || (preferred < 0 && !selected && history.find(i, channelBinding(ch)))) {
        channel_idx = channel_count;
        selected = true;
      }
      channel_slots[channel_count++] = i;
    }
  }

  void renderChannels(DisplayDriver& display, bool picker) {
    if (picker) refreshChannels(channel_count ? channel_slots[channel_idx] : -1);
    shown_channel = {};
    char pos[16];
    if (picker) {
      snprintf(pos, sizeof(pos), "%d/%d", channel_count ? channel_idx + 1 : 0, channel_count);
      cyber::header(display, "КАНАЛЫ", pos);
    }
    if (!channel_count) {
      cyber::scene(display, "Нет каналов", "в памяти");
      cyber::footer(display, picker ? "2x назад" : "1x далее");
      return;
    }
    // Only copy the visible rows. Avoid 40 names on the loop task's stack.
    cyber::ListRow rows[3];
    char names[3][40], badges[3][12];
    int start = std::max<int>(0, std::min<int>(channel_idx - 1, channel_count - 3));
    int n = std::min<int>(3, channel_count - start);
    for (int i = 0; i < n; ++i) {
      const uint8_t slot = channel_slots[start + i];
      ChannelDetails ch{};
      the_mesh.getChannel(slot, ch);
      const auto binding = channelBinding(ch);
      if (start + i == channel_idx) shown_channel.select(false, slot, binding);
      snprintf(names[i], sizeof(names[i]), "%02u %.32s", (unsigned)slot, ch.name);
      const int unread = history.find(slot, binding);
      if (unread) snprintf(badges[i], sizeof(badges[i]), "+%d", unread);
      rows[i] = {names[i], unread ? badges[i] : nullptr};
    }
    cyber::list(display, rows, n, picker ? channel_idx - start : -1);
    cyber::footer(display, picker ? "1x вниз  Уд выбор" : "Уд список каналов");
  }

  bool currentThread(ChannelDetails& ch) const {
    return the_mesh.getChannel(thread.slot, ch) && thread.channelMatches(thread.slot, channelBinding(ch));
  }

  void renderThread(DisplayDriver& display) {
    ChannelDetails ch{};
    if (!currentThread(ch)) {
      cyber::header(display, "КАНАЛ", "");
      cyber::scene(display, "Канал изменён", "Выбери заново");
      cyber::footer(display, "2x к каналам");
      return;
    }
    uint8_t ids[History::Capacity];
    const int count = history.find(thread.slot, thread.binding, ids);
    if (!count) {
      ch.name[sizeof(ch.name)-1] = 0;
      cyber::header(display, "КАНАЛ", ch.name);
      cyber::scene(display, "Сообщений", "пока нет");
      cyber::footer(display, "Уд писать  2x назад");
      return;
    }
    int at = 0;
    while (at < count && ids[at] != thread_post) ++at;
    if (at == count) {
      at = 0;
      while (at < count && !history.posts[ids[at]].unread) ++at;
      if (at == count) at = 0;
      thread_post = ids[at];
      thread_page = 0;
    }
    auto& p = history.posts[thread_post];
    if (_task->messageVisible()) p.unread = false;
    char age[12], name[48], pos[20];
    formatAgeShort(_rtc->getCurrentTime(), p.timestamp, age, sizeof(age));
    snprintf(name, sizeof(name), "%s%.32s", p.mine ? "Я > " : "", ch.name);
    thread_pages = cyber::message(display, name, age, p.text, thread_page, 3);
    snprintf(pos, sizeof(pos), "%d/%d  %d/%d", at + 1, count, thread_page + 1, thread_pages);
    cyber::header(display, "КАНАЛ", pos);
    cyber::footer(display, thread_page + 1 < thread_pages ? "1x лист  Уд писать" : "1x след. Уд писать");
  }

  void openInbox() {
    if (!archive_count) return;
    _page = HomePage::INBOX;
    _sub = SUB_ARCHIVE;
    archive_offset = mailbox.reads.first(archive_count);
    archive_page = 0;
    archive_total_pages = 1;
  }

  void loadArchiveFromFlash() {
#ifdef ESP32
    mailbox.restore(SPIFFS);
    updateUnread();
#endif
  }

  bool commitArchive() {
#ifdef ESP32
    if (SPIFFS.exists(Mail::path()) && !SPIFFS.remove(Mail::path())) return false;
    if (!SPIFFS.rename(Mail::tempPath(), Mail::path())) return false;
    mailbox.staged = false;
#endif
    return true;
  }

  bool saveArchiveToFlash() {
#ifdef ESP32
    // Do not truncate the sole surviving copy after an interrupted rename.
    if (mailbox.writesBlocked || (mailbox.staged && !commitArchive())) return false;
    File f = SPIFFS.open(Mail::tempPath(), "w");
    if (!f) return false;
    const bool ok = mailbox.save(f);
    f.close();
    // Buffered writes may report success before a full volume rejects the flush.
    File check = SPIFFS.open(Mail::tempPath(), "r");
    const bool complete = ok && check && check.size() == mailbox.savedSize();
    check.close();
    if (!complete) {
      SPIFFS.remove(Mail::tempPath());
      return false;
    }
    mailbox.staged = true;
    return commitArchive();
#else
    return true;
#endif
  }

  void flushArchive(bool force) {
    if (mailbox.writesBlocked) return;
    const uint32_t now = millis();
    if (archive_writes.due(now, force)) archive_writes.finish(now, saveArchiveToFlash());
  }

  ContactInfo* hubContact() {
    if (hub_pin.mode == ylgr::HubPin::None) return nullptr;
    if (hub_pin.mode == ylgr::HubPin::Build && !build_peer.present()) {
      if (!kHubSet) return nullptr;
      ContactInfo* c = the_mesh.resolvePeer(kHubPubPrefix, sizeof(kHubPubPrefix));
      if (!c || c->type != ADV_TYPE_REPEATER) return nullptr;
      memcpy(build_peer.id, c->id.pub_key, PUB_KEY_SIZE);
    }
    const auto& binding = hub_pin.mode == ylgr::HubPin::Selected ? hub_pin.key : build_peer;
    ContactInfo* c = the_mesh.resolvePeer(binding.id, PUB_KEY_SIZE);
    return c && c->type == ADV_TYPE_REPEATER ? c : nullptr;
  }

  const char* hubName() {
    ContactInfo* c = hubContact();
    return c ? (c->name[0] ? c->name : "Репитер") : "+ Репитер";
  }

  bool hubAdmin() {
    ContactInfo* c = hubContact();
    return c && the_mesh.hubRole(c->id.pub_key) == ylgr::HubAccess::Admin;
  }

  void openHub() {
    _page = HomePage::HUB;
    _sub = SUB_NONE;
  }

  void openPinPicker() {
    stopWalk();
    pin_idx = 0;
    pin_drawn = false;
    _sub = SUB_PIN;
  }

  // Page directly through all repeaters. Never truncate this list to the chat
  // shortlist or reuse a favourite flag. Only the three visible rows need RAM.
  void renderPins(DisplayDriver& display) {
    ContactInfo ci;
    ContactsIterator it = the_mesh.startContactsIterator();
    int total = 0;
    while (it.hasNext(&the_mesh, ci))
      if (!ci.isEmptySlot() && ci.type == ADV_TYPE_REPEATER) ++total;
    pin_count = total + 2 + (kHubSet ? 1 : 0);
    if (pin_idx >= pin_count) pin_idx = 0;
    const int first = std::max<int>(0, std::min<int>(pin_idx - 1, pin_count - 3));
    cyber::ListRow rows[3]{};
    char names[3][36], suffix[3][8], page[18];
    pin_candidate = {};
    ContactInfo* selected = hubContact();
    it = the_mesh.startContactsIterator();
    int index = 0;
    while (index < first + 3 && it.hasNext(&the_mesh, ci)) {
      if (ci.isEmptySlot() || ci.type != ADV_TYPE_REPEATER) continue;
      int row = index++ - first;
      if (row < 0) continue;
      const auto* key = ci.id.pub_key;
      ci.name[sizeof(ci.name) - 1] = 0;
      snprintf(names[row], sizeof(names[row]), "%s%s",
               selected && !memcmp(selected->id.pub_key, key, PUB_KEY_SIZE) ? "*" : "",
               ci.name[0] ? ci.name : "Репитер");
      snprintf(suffix[row], sizeof(suffix[row]), "%02X%02X%02X", key[0], key[1], key[PUB_KEY_SIZE-1]);
      rows[row] = {names[row], suffix[row]};
      if (index - 1 == pin_idx) memcpy(pin_candidate.id, key, PUB_KEY_SIZE);
    }
    for (int i = total; i < pin_count && i < first + 3; ++i) {
      rows[i - first] = {i == total ? "Снять закреп" : i == pin_count - 1 ? "< Назад" : "Вернуть исходный", nullptr};
    }
    snprintf(page, sizeof(page), "%d/%d", pin_idx + 1, pin_count);
    renderTopBar(display, "РЕПИТЕР", page);
    cyber::list(display, rows, std::min<int>(3, pin_count - first), pin_idx - first);
    cyber::footer(display, total ? "1x вниз  Уд выбор" : "Нет репитеров");
    pin_drawn = true;
  }

  void applyPin() {
    // Resolve the identity that was displayed. Phone edits may reorder the table.
    if (!pin_drawn) return;
    if (pin_idx == pin_count - 1) { _sub = SUB_NONE; return; }
    ylgr::HubPin next;
    if (pin_candidate.present()) {
      ContactInfo* c = the_mesh.resolvePeer(pin_candidate.id, PUB_KEY_SIZE);
      if (!c || c->type != ADV_TYPE_REPEATER) {
        _task->showAlert("Контакт изменён", 1200);
        return;
      }
      next.mode = ylgr::HubPin::Selected;
      next.key = pin_candidate;
    } else if (pin_idx == pin_count - 2 - (kHubSet ? 1 : 0)) {
      next.mode = ylgr::HubPin::None;
    } else if (!kHubSet || pin_idx != pin_count - 2) return;
    if (next.mode != hub_pin.mode || memcmp(next.key.id, hub_pin.key.id, PUB_KEY_SIZE)) {
      if (!saveHubPin(next)) { _task->showAlert("Не сохранено", 1200); return; }
    }
    hub_pin = next;
    build_peer = {};
    hub_status.pending = hub_cli.pending = hub_timed_out = hub_has_data = false;
    hub_cli_reply[0] = 0;
    walk = {};
    openHub();
    _task->showAlert(next.mode == ylgr::HubPin::None ? "Закреп снят" :
                     hubContact() ? "Репитер выбран" : "Нет контакта", 1100);
  }

  void hubMissingAlert() { _task->showAlert(hubContact() ? "Запрос недоступен" : "Нет репитера", 1100); }

  void sendHubRemoteCmd(const char* cmd, const char* title) {
    ContactInfo* peer = hubContact();
    if (!peer) { hubMissingAlert(); return; }
    if (!hubAdmin()) { _sub = SUB_NONE; _task->showAlert("Нет прав", 1100); return; }
    if (hub_cli.pending) { _task->showAlert("Жду ответ хаба", 1000); return; }
    if (!cli_sequence) the_mesh.getRNG()->random((uint8_t*)&cli_sequence, sizeof(cli_sequence));
    const uint16_t token = ylgr::cliToken(cli_sequence++);
    char tagged[48];
    int n = snprintf(tagged, sizeof(tagged), "%c%c|%s", token >> 8, token & 255, cmd);
    if (n < 0 || (size_t)n >= sizeof(tagged) || !the_mesh.sendHubCliCommand(peer->id.pub_key, tagged)) {
      _task->showAlert("Ошибка отправки", 1100);
      return;
    }
    StrHelper::strncpy(hub_cli_cmd, title, sizeof(hub_cli_cmd));
    hub_cli_reply[0] = 0;
    hub_cli_page = 0;
    hub_cli_total_pages = 1;
    if (strcmp(cmd, "reboot") == 0) {
      StrHelper::strncpy(hub_cli_reply, "Ребут отправлен", sizeof(hub_cli_reply));
    } else {
      hub_cli.start(peer->id.pub_key, token, millis());
    }
    _reply_return_sub = SUB_HUB_MENU;
    _sub = SUB_HUB_CLI;
  }

  bool handleHubCliReply(const ContactInfo& from, const char* text) {
    const uint16_t token = ylgr::replyToken(text);
    const uint32_t now = millis();
    if (!token || !hub_cli.owns(from.id.pub_key, token, now)) return false;
    if (!hub_cli.accept(from.id.pub_key, token, now, 8000)) return true;
    if (!hubAdmin()) return true;  // role may have changed since transmission
    StrHelper::strncpy(hub_cli_reply, text + 3, sizeof(hub_cli_reply));
    hub_cli_page = 0;
    hub_cli_total_pages = 1;
    _task->notify(UIEventType::ack);
    return true;
  }

  bool sendHubPing() {
    ContactInfo* peer = hubContact();
    uint32_t tag = 0;
    if (!peer || hub_status.pending ||
        !the_mesh.requestRepeaterStatus(peer->id.pub_key, PUB_KEY_SIZE, tag)) return false;
    hub_status.start(peer->id.pub_key, tag, millis());
    hub_timed_out = false;
    if (walk.active) walk.sentAt(hub_status.started);
    else walk = {};
    return true;
  }

  bool handleHubResponse(const ContactInfo& from, uint32_t tag, const uint8_t* data, uint8_t len) {
    const uint32_t now = millis();
    if (len < 52 || !hub_status.owns(from.id.pub_key, tag, now)) return false;
    if (walk.expired(now)) { stopWalk(); return true; }
    if (!hub_status.accept(from.id.pub_key, tag, now, 6000)) return true;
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

    // A delayed inbound packet may no longer be the last packet heard.
    // Never substitute remote RSSI or another local packet for this reply.
    hub_local_rssi = _node_prefs->rx_delay_base > 0 ? 0 :
                     ylgr::CoverageWalk::localRSSI(radio_driver.getLastRSSI());
    walk.reply(now, hub_local_rssi);
    _task->notify(UIEventType::ack);
    return true;
  }

  void addPersonalMsg(bool is_direct, const uint8_t* peer_key, uint8_t ch_idx,
                      uint8_t path_len, const char* sender_or_ch, const char* msg,
                      const ChannelDetails* channel = nullptr) {
    // Keep an open archive page on the same record as the head moves.
    if (_sub == SUB_ARCHIVE || (_sub == SUB_QUICK_REPLY && _reply_return_sub == SUB_ARCHIVE)) {
      if (++archive_offset >= kArchiveMax) {
        archive_offset = archive_page = 0;
        _sub = SUB_NONE;
        _task->showAlert("Запись вытеснена", 1400);
      }
    }
    const int archive_head = mailbox.push();
    auto e = &archive[archive_head];
    e->timestamp = _rtc->getCurrentTime();
    e->is_direct = is_direct;
    e->channel_idx = ch_idx;
    auto& binding = mailbox.bindings[archive_head];
    binding = channel ? channelBinding(*channel) : ylgr::Binding{};
    if (is_direct && peer_key) memcpy(binding.id, peer_key, sizeof(binding.id));
    if (is_direct) memcpy(e->pub_prefix, binding.id, sizeof(e->pub_prefix));
    else memset(e->pub_prefix, 0, sizeof(e->pub_prefix));
    cyber::singleLine(e->sender_label, sizeof(e->sender_label), sender_or_ch, 27);

    if (is_direct) {
      if (path_len == 0xFF) {
        snprintf(e->origin, sizeof(e->origin), "[ЛС] %s", sender_or_ch);
      } else {
        snprintf(e->origin, sizeof(e->origin), "[ЛС %uх] %s", (unsigned)(path_len & 63), sender_or_ch);
      }
    } else {
      snprintf(e->origin, sizeof(e->origin), "[@ %s]", sender_or_ch);
    }
    StrHelper::strncpy(e->msg, msg, sizeof(e->msg));
    updateUnread();
    archive_writes.changed(true);
    flushArchive(false);
  }

  bool handleAckReceived(uint32_t ack_crc) {
    if (!outgoing.receive(ack_crc, millis())) return false;
    _task->notify(UIEventType::ack);
    char msg[48];
    snprintf(msg, sizeof(msg), "ACK узла: %luмс", (unsigned long)outgoing.rtt);
    _task->showAlert(msg, 1400);
    return true;
  }

  void openHeard() {
    heard_cursor.open(the_mesh.heardPackets());
    _sub = SUB_HEARD;
  }

  bool handleTraceReceived(mesh::Packet* pkt, uint32_t tag, uint8_t flags,
                           const uint8_t* path_snrs, const uint8_t* path_hashes, uint8_t path_len) {
    if (!trace_waiting || !trace_is_direct || !ylgr::traceMatches(trace_tag, tag, trace_sent_ms, millis())) return false;
    const uint8_t width = 1 << (flags & 3);
    if (width > 2 || !path_len || path_len > sizeof(trace_hashes) ||
        path_len % width || pkt->path_len != path_len / width) return false;
    trace_waiting = false;
    trace_has_result = true;
    trace_is_direct = true;
    trace_rtt_ms = millis() - trace_sent_ms;
    trace_hash_bytes = width;
    trace_hop_count = path_len / width;
    memcpy(trace_hashes, path_hashes, path_len);
    memcpy(trace_snrs_x4, path_snrs, std::min<size_t>(trace_hop_count, sizeof(trace_snrs_x4)));
    trace_final_snr_x4 = (int8_t)(pkt->getSNR() * 4.0f);
    _task->notify(UIEventType::ack);
    return true;
  }

  bool handlePathDiscovered(const ContactInfo& contact, uint32_t tag) {
    if (!trace_waiting || trace_is_direct || !ylgr::traceMatches(trace_tag, tag, trace_sent_ms, millis())) return false;
    if (!trace_target.matches(contact.id.pub_key)) return false;
    if (!mesh::Packet::isValidPathLen(contact.out_path_len)) return false;
    trace_waiting = false;
    trace_has_result = true;
    trace_rtt_ms = millis() - trace_sent_ms;
    trace_hash_bytes = (contact.out_path_len >> 6) + 1;
    trace_hop_count = contact.out_path_len & 63;
    memcpy(trace_hashes, contact.out_path, trace_hop_count * trace_hash_bytes);
    _task->notify(UIEventType::ack);
    return true;
  }

  bool isCoverageWalkActive() const { return walk.active; }

  void stopWalk() {
    if (!walk.active) return;
    walk.stop(hub_status.pending);
    hub_status.pending = false;
  }

  void toggleWalk() {
    if (walk.active) { stopWalk(); openHub(); return; }
    if (!hubContact()) { openPinPicker(); return; }
    if (hub_status.pending) { _task->showAlert("Жду ответ", 1000); return; }
    openHub();
    walk.begin(millis());
    if (!sendHubPing()) { stopWalk(); hubMissingAlert(); return; }
    hub_has_data = false;
  }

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

    activity.update(now, radio_driver.getPacketsRecv());
    flushArchive(false);
    if (outgoing.expired(now)) {
      if (outgoing.state == Delivery::Waiting) {
        uint32_t ack = 0, timeout_ms = 0;
        const bool sent = the_mesh.sendTrackedDirectMsg(out_key, out_text, 1, ack, timeout_ms, PUB_KEY_SIZE);
        outgoing.retried(sent ? ack : 0, now, timeout_ms);
      } else {
        outgoing.finish(now);
      }
    }

    if (trace_waiting && (now - trace_sent_ms > ylgr::TraceTimeoutMs)) {
      trace_waiting = false;
    }
    if (hub_cli.pending && (uint32_t)(now - hub_cli.started) >= 8000U) hub_cli.pending = false;
    if (walk.active && (_page != HomePage::HUB || _sub != SUB_NONE)) stopWalk();
    if (hub_status.pending && (uint32_t)(now - hub_status.started) >= 6000U) {
      hub_status.pending = false;
      hub_timed_out = true;
      // Do not schedule repeated floods to an unresponsive or unpaired peer.
      if (walk.active && !walk.replies) {
        stopWalk();
        _task->showAlert("Нет ответа: стоп", 1800);
      }
    }

    if (walk.expired(now)) {
      stopWalk();
      _task->showAlert("Автостоп: 30 мин", 1500);
    }
    if (walk.due(now) && !hub_status.pending) {
      if (!sendHubPing()) {
        stopWalk();
        hubMissingAlert();
      }
    }
  }

  int render(DisplayDriver& display) override {
    char tmp[88];
    uint32_t now_rtc = _rtc->getCurrentTime();

    if (_sub == SUB_TOOLS) {
      cyber::tools(display, tool_idx, isCoverageWalkActive());
      return 3000;
    }
    if (_sub == SUB_MODE) {
      cyber::profiles(display, g_profile, mode_idx);
      return 3000;
    }
    if (_sub == SUB_MOW_INFO) {
      cyber::mowInfo(display, mow_info_page != 0, mowAllOk());
      return 3000;
    }

    // --- SUB-MODES ---
    if (_sub == SUB_CHANNELS) {
      renderChannels(display, true);
      return 2000;
    }
    if (_sub == SUB_THREAD) {
      renderThread(display);
      return 2000;
    }
    if (_sub == SUB_ARCHIVE) {
      if (_task->messageVisible() && mailbox.reads.open(archive_offset)) {
        updateUnread();
        archive_writes.changed(false);
      }
      int idx = mailbox.index(archive_offset);
      auto e = &archive[idx];
      char age[12];
      formatAgeShort(now_rtc, e->timestamp, age, sizeof(age));
      archive_total_pages = cyber::message(display, e->origin, age, e->msg, archive_page, 3);
      snprintf(tmp, sizeof(tmp), "%d/%d  %d/%d", archive_offset + 1, archive_count,
               archive_page + 1, archive_total_pages);
      renderTopBar(display, "АРХИВ", tmp);
      if (!mailbox.replyAllowed(archive_offset)) cyber::footer(display, "1x далее  Без ответа");
      else cyber::footer(display, archive_page + 1 < archive_total_pages ? "1x лист  Уд ответ" : "1x след. Уд ответ");
      return 3000;
    }

    if (_sub == SUB_QUICK_REPLY) {
      cyber::replies(display, target_name, quick_idx);
      return 3000;
    }

    if (_sub == SUB_CONTACTS) {
      snprintf(tmp, sizeof(tmp), "%02d/%02d", ui_contacts_count ? contact_idx + 1 : 0, ui_contacts_count);
      renderTopBar(display, "КОНТ", tmp);
      if (ui_contacts_count == 0) {
        cyber::scene(display, "Список", "пуст");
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
      cyber::actions(display, c.name, contact_act_idx);
      return 3000;
    }

    if (_sub == SUB_HEARD) {
      cyber::heard(display, the_mesh.heardPackets(), heard_cursor, millis());
      return 1000;
    }

    if (_sub == SUB_TRACE) {
      cyber::trace(display, trace_target_name, trace_waiting, trace_has_result, trace_is_direct,
                   trace_waiting ? millis() - trace_sent_ms : trace_rtt_ms, trace_hop_count,
                   trace_snrs_x4, trace_hashes, trace_final_snr_x4, trace_hash_bytes);
      return trace_waiting ? 500 : 2000;
    }

    if (_sub == SUB_PIN) {
      renderPins(display);
      return 3000;
    }

    if ((_sub == SUB_HUB_CLI || _sub == SUB_HUB_REBOOT_CFG) && !hubAdmin()) {
      hub_cli.pending = false;
      hub_cli_reply[0] = 0;
      _sub = SUB_HUB_MENU;
    }

    if (_sub == SUB_HUB_MENU) {
      const bool admin = hubAdmin();
      if (menu_admin != admin) { menu_admin = admin; hub_menu_idx = 0; }
      cyber::remote(display, hub_menu_idx, walk.active, menu_admin);
      return 3000;
    }

    if (_sub == SUB_HUB_CLI) {
      renderTopBar(display, "ХАБ", hub_cli_cmd);
      cyber::on(display);
      if (hub_cli.pending) {
        snprintf(tmp, sizeof(tmp), "Жду ответ %lu с", (unsigned long)((millis() - hub_cli.started) / 1000));
        cyber::note(display, "ЗАПРОС", tmp);
        cyber::footer(display, "2x назад");
        return 500;
      } else if (hub_cli_reply[0] == 0) {
        cyber::note(display, "НЕТ ОТВЕТА", "Прошло 8 с");
        cyber::footer(display, "2x назад");
        return 2000;
      } else {
        hub_cli_total_pages = cyber::cliReply(display, hub_cli_reply, hub_cli_page);
        return 3000;
      }
    }

    if (_sub == SUB_HUB_REBOOT_CFG) {
      cyber::dialog(display, cyber::Dialog::Reboot);
      return 2000;
    }

    if (_sub == SUB_MENU) {
      wolfScrLoad();
      cyber::menu(display, menu_idx, _node_prefs->radio_fem_txgain, mowAllOk(), _node_prefs->led_dnd_mode,
                  _task->isBluetoothEnabled(), kScrSecs[g_scr_idx], g_scr_usb_on, g_ble_win_on);
      return 3000;
    }

    if (_sub == SUB_MOW_CFG) {
      cyber::dialog(display, cyber::Dialog::Mow);
      return 2000;
    }

    if (_sub == SUB_SOS_CFG) {
      cyber::dialog(display, cyber::Dialog::Sos);
      return 2000;
    }

#if UI_DISCOVER_SCREEN
    if (_sub == SUB_DISCOVER) {
      renderTopBar(display, "СКАН", "репитеры");
      cyber::on(display);
      if (disc_nodes_count == 0) {
        if (millis() - discovery_req_time < 5000) cyber::scene(display, "Слушаю", "эфир...");
        else cyber::note(display, "ТИШИНА", "Никого не найдено");
      } else {
        int y = 16;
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
      if (_shutdown_init) cyber::powerDown(display);
      else cyber::dialog(display, cyber::Dialog::Power);
      return 1000;
    }

    // --- TOP-LEVEL 7-SCREEN CAROUSEL ---
    static const char* kTabs[HomePage::Count] = {
      "ДОМ", "ЛС", "УЗЛЫ", "ЭФИР", "ХАБ", "СИС", "МЕНЮ", "КАНАЛЫ", "СЕРВИС"
    };
    char title[24];
    title[0] = 0;
    if (_page == HomePage::CHANNELS) {
      refreshChannels();
      snprintf(title, sizeof(title), "%d", channel_count);
    } else if (_page == HomePage::INBOX) {
      int unread = _task->getPersonalUnread();
      snprintf(title, sizeof(title), unread ? "Новых %d" : "Архив %d", unread ? unread : archive_count);
    }
    else if (_page == HomePage::AIR) snprintf(title, sizeof(title), "%.3f", _node_prefs->freq);
    else if (_page == HomePage::TOOLS) snprintf(title, sizeof(title), "%s", mowAllOk() ? "MOW" : "MOW!");
    else if (_page == HomePage::HUB) {
      char hub_short[16];   // first word of the hub's name: the title fits ~8 glyphs next to the tab and battery
      firstWordOf(hubContact() ? hubName() : "", hub_short, sizeof(hub_short), 6);
      if (hub_has_data && !walk.sent) snprintf(title, sizeof(title), "%s %dс", hub_short, (int)((millis() - hub_rx_time) / 1000UL));
      else snprintf(title, sizeof(title), "%s", hub_short);
    } else if (_page == HomePage::SYS) {
      static const char* kSysTitles[5] = { "диагн.", "МСК", "сон/ISR", "о софте", "батарея" };
      snprintf(title, sizeof(title), "%s", kSysTitles[_sys_view % 5]);
    } else if (_page == HomePage::MENU) {
      snprintf(title, sizeof(title), "%s", cyber::shortVerTag(FIRMWARE_VERSION));
    }
    if (_page != HomePage::FIRST) renderTopBar(display, kTabs[_page], title);

    if (_page == HomePage::FIRST) {
      const uint32_t now = millis();
      const uint32_t age = reaction.elapsed(now);
      char card[34], detail[44], lower[48], bottom[28];
      const uint16_t mv = battMv();
      const int pct = lipoPercentFromMv(mv);
      const int dm = _task->getDmUnread(), tags = _task->getTagUnread();
      const bool unread = dm || tags;
      const auto* rx = the_mesh.lastRx();
      const uint32_t seconds = g_profile == ylgr::Coverage ?
          (rx ? (now - rx->at) / 1000u : UINT32_MAX) : activity.age(now);
      if (unread) {
        snprintf(card, sizeof(card), "ЛС %d  @%d", dm, tags);
        cyber::singleLine(detail, sizeof(detail), archive_count ? archive[firstUnreadIndex()].sender_label : "Архив");
      } else {
        if (seconds == UINT32_MAX) strcpy(card, "Нет RX");
        else if (seconds < 60) snprintf(card, sizeof(card), "RX %luс", (unsigned long)seconds);
        else if (seconds < 3600) snprintf(card, sizeof(card), "RX %luм", (unsigned long)(seconds / 60));
        else snprintf(card, sizeof(card), "RX %luч", (unsigned long)(seconds / 3600));
        if (g_profile == ylgr::Coverage) {
          if (rx) snprintf(detail, sizeof(detail), "%.0f dBm", (double)rx->rssi);
          else strcpy(detail, "RSSI --");
        } else if (g_profile == ylgr::Standalone) {
          strcpy(detail, card);
          strcpy(card, "ЛС 0  @0");
        } else {
          snprintf(detail, sizeof(detail), "%lu пак/мин", (unsigned long)activity.packets());
        }
      }

      const bool showAck = outgoing.busy() ||
        ((outgoing.state == Delivery::Delivered || outgoing.state == Delivery::Missing) &&
         (uint32_t)(now - outgoing.done) < 45000u);
      if (showAck) {
        const char* status = outgoing.state == Delivery::Delivered ? "ACK узла" :
                             outgoing.state == Delivery::Missing ? "Нет ACK" :
                             outgoing.state == Delivery::Retry ? "Повтор" : "Жду ACK";
        strcpy(lower, status);
        if (outgoing.state == Delivery::Delivered)
          snprintf(bottom, sizeof(bottom), "%lu мс", (unsigned long)outgoing.rtt);
        else cyber::singleLine(bottom, sizeof(bottom), out_target_name);
      } else {
        char time[8] = "--:--";
        if (now_rtc > 1700000000UL) {
          DateTime dt(now_rtc + (int32_t)_node_prefs->tz_offset * 3600);
          snprintf(time, sizeof(time), "%02d:%02d", dt.hour(), dt.minute());
        }
        snprintf(bottom, sizeof(bottom), "MOW%s %s", mowAllOk() ? "" : "!", time);
        if (g_profile == ylgr::Coverage && !unread)
          cyber::singleLine(bottom, sizeof(bottom), hubContact() ? hubName() : "+ Репитер");
        if (_task->isBluetoothEnabled() && !_task->phoneLinked()) {
          // Pairing must remain possible without the phone app.
          snprintf(lower, sizeof(lower), "PIN %06lu", (unsigned long)the_mesh.getBLEPin());
        } else if (pct <= 10 && !wolfExtPower()) {
          snprintf(lower, sizeof(lower), "! %.2fВ", mv / 1000.0);
        } else if (g_profile == ylgr::Coverage && !unread) {
          if (rx) snprintf(lower, sizeof(lower), "SNR %+.1f", (double)rx->snr);
          else strcpy(lower, "SNR --");
        } else if (g_profile == ylgr::Standalone) {
          if (!contacts_sampled || now - contacts_sample_ms >= 5000) {
            refreshContactsList();
            contacts_sampled = true;
            contacts_sample_ms = now;
          }
          if (ui_contacts_count) snprintf(lower, sizeof(lower), "%s%s", ui_contacts[0].is_fav ? "* " : "", ui_contacts[0].name);
          else strcpy(lower, "Нет узлов");
        } else if (wolfExtPower()) {
          strcpy(lower, board.isExternalPowered() ? "USB" : "ЗАР");
        } else {
          cyber::singleLine(lower, sizeof(lower), hubContact() ? hubName() : "+ Репитер");
        }
      }
      cyber::HomeView v{_task->bleLabel(), pct, card, detail, lower, bottom,
                        noticeName, noticeTag, age, reaction.readIntent(now), _node_prefs->radio_fem_txgain};
      cyber::home(display, v);
      const uint32_t delayMs = eclipse::nextFrame(age);
      if (delayMs) return (int)delayMs;
      return outgoing.busy() ? 800 : 1000;

    } else if (_page == HomePage::CHANNELS) {
      renderChannels(display, false);
    } else if (_page == HomePage::INBOX) {
      cyber::on(display);
      if (archive_count == 0) {
        if (mailbox.writesBlocked) cyber::scene(display, "Ошибка архива", "Новые только в RAM");
        else cyber::scene(display, "Нет личных", "сообщений");
        cyber::footer(display, "Уд к контактам");
      } else {
        auto latest = &archive[firstUnreadIndex()];
        char age[12];
        formatAgeShort(now_rtc, latest->timestamp, age, sizeof(age));
        cyber::message(display, latest->origin, age, latest->msg, 0, 2);
        if (mailbox.writesBlocked) strcpy(tmp, "Уд архив! Только RAM");
        else if (mailbox.noReply) strcpy(tmp, "Уд архив! Сбой данных");
        else snprintf(tmp, sizeof(tmp), "Уд архив %d и ответ", archive_count);
        cyber::footer(display, tmp);
      }

    } else if (_page == HomePage::CONTACTS) {
      refreshContactsList();
      if (ui_contacts_count == 0) {
        cyber::scene(display, "Контактов", "пока нет");
        cyber::footer(display, "Уд репитеры");
      } else {
        bool status = outgoing.busy() ||
                      (outgoing.state == Delivery::Delivered && (millis() - outgoing.done < 60000UL));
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
          if (outgoing.state == Delivery::Delivered) snprintf(tmp, sizeof(tmp), "ОК: %s (%luмс)", out_target_name, (unsigned long)outgoing.rtt);
          else snprintf(tmp, sizeof(tmp), "Жду ACK -> %s...", out_target_name);
          display.drawTextEllipsized(0, 41, display.width(), tmp);
        }
        snprintf(tmp, sizeof(tmp), "Уд все контакты (%d)", ui_contacts_count);
        cyber::footer(display, tmp);
      }

    } else if (_page == HomePage::AIR) {
      if (spec_inited && (millis() - spec_last_ms > 30000UL)) {   // page was away for a while: history is stale
        spec_inited = false;
      }
      if (!spec_inited) {
        spec_last_ms = 0;
        int8_t nf = (int8_t)constrain(radio_driver.getNoiseFloor(), -125, -50);
        for (int i = 0; i < kSpecBars; i++) spec_rssi[i] = nf;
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

      cyber::on(display);
      char count[18];
      snprintf(tmp, sizeof(tmp), "%d dBm", cur_rssi);
      snprintf(count, sizeof(count), "%lu пак/м", (unsigned long)activity.packets());
      cyber::pair(display, 14, tmp, count);

      cyber::spectrum(display, spec_rssi, kSpecBars, spec_idx);

      const auto* rx = the_mesh.lastRx();
      if (rx) {
        char age[16];
        cyber::airAge(age, sizeof(age), rx->age(millis()));
        snprintf(tmp, sizeof(tmp), "%s %s", rx->name(), rx->direct() ? "DIRECT" : "FLOOD");
        cyber::pair(display, 43, tmp, age);
        snprintf(tmp, sizeof(tmp), "SNR %+.1f", rx->snr);
      } else {
        cyber::center(display, 43, "Пока нет пакетов");
        strcpy(tmp, "SNR --");
      }
#if UI_DISCOVER_SCREEN
      cyber::pair(display, 54, tmp, "Уд скан");
#else
      cyber::pair(display, 54, tmp, "Уд пакеты");
#endif
      return 300;

    } else if (_page == HomePage::HUB) {
      ContactInfo* peer = hubContact();
      const auto role = peer ? the_mesh.hubRole(peer->id.pub_key) : ylgr::HubAccess::Unknown;
      const bool admin = role == ylgr::HubAccess::Admin;
      const char* hint = admin ? "Уд пульт" : "Уд пробы";
      if (walk.sent) {
        char counts[16], range[20] = "--", age[20] = "--", last[20] = "--";
        snprintf(counts, sizeof(counts), "%u/%u", (unsigned)walk.replies, (unsigned)walk.sent);
        if (walk.weakest) snprintf(range, sizeof(range), "%d..%d", walk.weakest, walk.strongest);
        if (walk.replies) snprintf(age, sizeof(age), "%lu с", (millis() - hub_rx_time) / 1000UL);
        if (walk.latest) snprintf(last, sizeof(last), "%d dBm", walk.latest);
        cyber::KvRow rows[] = {
          {"Ответы", counts, 0}, {"RX dBm", range, 0}, {"Ответ", age, 0},
          {walk.active ? "Тест 15с" : "Итог", hub_status.pending ? "Жду..." :
           walk.interrupted ? "Прервано" : hub_timed_out ? "Нет ответа" : last, 0}
        };
        cyber::kv(display, rows, 4);
        cyber::footer(display, walk.active ? "Уд стоп  2x домой" : peer ? hint : "Уд выбрать");
        return 1000;
      } else if (!peer) {
        const bool missing = hub_pin.mode == ylgr::HubPin::Selected || (hub_pin.mode == ylgr::HubPin::Build && kHubSet);
        cyber::note(display, missing ? "НЕТ УЗЛА" : "НЕ ВЫБРАН", missing ? "Проверь контакты" : "Закрепи репитер");
        cyber::footer(display, "Уд выбрать");
      } else if (hub_status.pending) {
        cyber::scene(display, "Опрос...", "По LoRa");
        return 500;
      } else if (hub_timed_out) {
        cyber::scene(display, "Нет ответа", "за 6 с");
        cyber::footer(display, hint);
      } else if (hub_has_data && role == ylgr::HubAccess::Unknown) {
        char local[16] = "--";
        if (hub_local_rssi) snprintf(local, sizeof(local), "%d dBm", hub_local_rssi);
        cyber::KvRow rows[] = {{"Ответ", "Получен", 0}, {"RX здесь", local, 0}, {"Доступ", "Проба", 0}};
        cyber::kv(display, rows, 3);
        cyber::footer(display, hint);
        return 1000;
      } else if (hub_has_data) {
        char v0[24], v1[24], v2[28], v3[28];
        char c_rx[8], c_tx[8], c_er[8], up_s[12];
        fmtDur(hub_uptime, up_s, sizeof(up_s));
        fmtCnt(hub_errors, c_er, sizeof(c_er));
        snprintf(v0, sizeof(v0), "%s Ош:%s", up_s, c_er);
        fmtCnt(hub_rx_pkts, c_rx, sizeof(c_rx));
        fmtCnt(hub_tx_pkts, c_tx, sizeof(c_tx));
        snprintf(v1, sizeof(v1), "%d SNR%+.1f", (int)hub_rssi, hub_snr);
        snprintf(v2, sizeof(v2), "%d %.2fВ", (int)hub_noise, hub_batt_mv / 1000.0f);
        snprintf(v3, sizeof(v3), "%s/%s", c_rx, c_tx);
        cyber::KvRow rows[4] = {
          { "АПТАЙМ", v0, 0 }, { "RSSI", v1, 0 }, { "ШУМ/ПИТ", v2, 0 }, { "RX/TX", v3, 0 }
        };
        cyber::kv(display, rows, 4);
        cyber::footer(display, hint);
        return 1000;
      } else {
        cyber::scene(display, admin ? "Мой хаб" : "Репитер",
                     admin ? "Управление" : role == ylgr::HubAccess::Guest ? "Гость" : "Без пульта");
        cyber::footer(display, hint);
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

    } else if (_page == HomePage::TOOLS) {
      char last[18] = "--";
      if (hub_has_data) fmtDur((millis() - hub_rx_time) / 1000UL, last, sizeof(last));
      const cyber::KvRow rows[] = {
        {"Узел", hubContact() ? hubName() : "Не выбран", 0},
        {"Ответ", last, 0}, {"Профиль", mowAllOk() ? "MOW OK" : "Проверить", uint8_t(mowAllOk() ? 0 : 2)}
      };
      cyber::kv(display, rows, 3);
      cyber::footer(display, "Уд инструменты");
    } else if (_page == HomePage::MENU) {
      static const char* kLedModes[3] = { "ВКЛ", "НОЧЬ", "ВЫКЛ" };
      cyber::KvRow rows[4] = {
        { "Усилитель", cyber::paName(_node_prefs->radio_fem_txgain), 0 },
        { "LED ЛС", kLedModes[_node_prefs->led_dnd_mode % 3], 0 },
        { "BLE", _task->bleLabel(), 0 },
        { "Режим", cyber::profileName(g_profile), 0 }
      };
      cyber::kv(display, rows, 4);
      cyber::footer(display, "Удерж: открыть меню");
    }

    return 4000;
  }

  bool handleInput(char c) override {
    // Universal Back / Home on double-click (KEY_PREV)
    if (c == KEY_PREV || c == KEY_LEFT) {
      if (_sub == SUB_MOW_INFO || _sub == SUB_HEARD || (_sub == SUB_PIN && _page == HomePage::TOOLS)) {
        _sub = SUB_TOOLS;
        return true;
      }
      if (_sub == SUB_MODE || (_page == HomePage::SYS && _sub == SUB_NONE)) {
        menu_idx = _sub == SUB_MODE ? 12 : 11;
        _page = HomePage::MENU;
        _sub = SUB_MENU;
        return true;
      }
      if (_sub == SUB_THREAD) {
        refreshChannels(thread.slot);
        _sub = SUB_CHANNELS;
        return true;
      }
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
      if (isCoverageWalkActive()) stopWalk();
      _page = HomePage::FIRST;
      return true;
    }

    if (_sub == SUB_MODE) {
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        mode_idx = (mode_idx + 1) % ylgr::ProfileCount;
      } else if (c == KEY_ENTER) {
        const auto previous = g_profile;
        g_profile = ylgr::profile(mode_idx);
        if (g_profile != previous && !wolfScrSave()) {
          g_profile = previous;
          _task->showAlert("Ошибка сохранения", 1500);
          return true;
        }
        _task->setProfileBle(g_profile == ylgr::Phone);
        contacts_sampled = false;
        _page = HomePage::FIRST;
        _sub = SUB_NONE;
        _task->showAlert(cyber::profileName(g_profile), 950);
      }
      return true;
    }
    if (_sub == SUB_MOW_INFO) {
      if (c == KEY_NEXT || c == KEY_RIGHT) mow_info_page ^= 1;
      else if (c == KEY_ENTER) { _page = HomePage::SYS; _sys_view = 1; _sub = SUB_NONE; }
      return true;
    }
    if (_sub == SUB_TOOLS) {
      if (c == KEY_NEXT || c == KEY_RIGHT) tool_idx = (tool_idx + 1) % cyber::kToolCount;
      else if (c == KEY_ENTER) {
        switch (tool_idx) {
          case 0: openHub(); break;
          case 1: openPinPicker(); break;
          case 2: toggleWalk(); break;
          case 3:
#if UI_DISCOVER_SCREEN
            _sub = SUB_DISCOVER;
            sendDiscoverRequest();
#else
            _task->showAlert("Поиск недоступен", 1000);
#endif
            break;
          case 4: openHeard(); break;
          case 5: _task->showAlert(the_mesh.advertFlood() ? "Маяк ушёл в сеть!" : "Ошибка маяка", 1200); break;
          case 6: _confirm_return = SUB_TOOLS; _sub = SUB_SOS_CFG; break;
          case 7: mow_info_page = 0; _sub = SUB_MOW_INFO; break;
          default: _page = HomePage::FIRST; _sub = SUB_NONE; break;
        }
      }
      return true;
    }

    // --- SUB-MODES ---
    if (_sub == SUB_CHANNELS) {
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        if (channel_count) channel_idx = (channel_idx + 1) % channel_count;
        return true;
      }
      if (c == KEY_ENTER) {
        ChannelDetails ch;
        if (!channel_count || !the_mesh.getChannel(channel_slots[channel_idx], ch) ||
            !shown_channel.channelMatches(channel_slots[channel_idx], channelBinding(ch))) {
          _task->showAlert(channel_count ? "Канал изменён" : "Нет каналов", 1400);
          return true;
        }
        thread = shown_channel;
        thread_post = -1;
        thread_page = 0;
        _sub = SUB_THREAD;
        return true;
      }
      return false;
    }
    if (_sub == SUB_THREAD) {
      ChannelDetails ch;
      if (!currentThread(ch)) {
        _task->showAlert("Канал изменён", 1400);
        return true;
      }
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        uint8_t ids[History::Capacity];
        const int count = history.find(thread.slot, thread.binding, ids);
        if (count && thread_post >= 0) {
          if (thread_page + 1 < thread_pages) ++thread_page;
          else {
            thread_page = 0;
            for (int i = 0; i < count; ++i) {
              if (ids[i] != thread_post) continue;
              thread_post = ids[(i + 1) % count];
              break;
            }
          }
        }
        return true;
      }
      if (c == KEY_ENTER) {
        target = thread;
        cyber::singleLine(target_name, sizeof(target_name), ch.name);
        quick_idx = 0;
        _reply_return_sub = SUB_THREAD;
        _sub = SUB_QUICK_REPLY;
        return true;
      }
      return false;
    }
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
        int idx = mailbox.index(archive_offset);
        if (!selectArchivedReply(idx)) {
          _task->showAlert("Проверь адресата", 1500);
          return true;
        }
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
        sendSelected(kQuickTemplates[quick_idx]);
        _sub = _reply_return_sub == SUB_THREAD ? SUB_THREAD : SUB_NONE;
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
          ylgr::Binding id{};
          memcpy(id.id, ct.key, sizeof(id.id));
          target.select(true, 0, id);
          StrHelper::strncpy(target_name, ct.name, sizeof(target_name));
          quick_idx = 0;
          _reply_return_sub = SUB_CONTACTS;
          _sub = SUB_QUICK_REPLY;
        } else if (contact_act_idx == 1) {
          _reply_return_sub = SUB_CONTACTS;
          startTraceFor(ct.key, PUB_KEY_SIZE, ct.name);
        } else if (contact_act_idx == 2) {
          if (the_mesh.resetContactPath(ct.key, PUB_KEY_SIZE)) {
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

    if (_sub == SUB_HEARD) {
      if (c == KEY_ENTER) heard_cursor.enter(the_mesh.heardPackets());
      else if (c == KEY_NEXT || c == KEY_RIGHT) heard_cursor.next(the_mesh.heardPackets());
      else return false;
      return true;
    }

    if (_sub == SUB_TRACE) {
      if (c == KEY_ENTER) {
        if (_reply_return_sub == SUB_HUB_MENU) {
          ContactInfo* peer = hubContact();
          if (peer && trace_target.matches(peer->id.pub_key))
            startTraceFor(peer->id.pub_key, PUB_KEY_SIZE, hubName());
          else hubMissingAlert();
        } else startTraceFor(trace_target.key, trace_target.length, trace_target_name);
        return true;
      }
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        _sub = _reply_return_sub;
        return true;
      }
      return false;
    }

    if (_sub == SUB_PIN) {
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        if (pin_count) pin_idx = (pin_idx + 1) % pin_count;
        pin_drawn = false;
      } else if (c == KEY_ENTER) applyPin();
      return true;
    }

    if (_sub == SUB_HUB_MENU) {
      const bool admin = hubAdmin();
      if (menu_admin != admin) {
        menu_admin = admin;
        hub_menu_idx = 0;
        return true;
      }
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        hub_menu_idx = (hub_menu_idx + 1) % (menu_admin ? kHubMenuItems : 4);
        return true;
      }
      if (c == KEY_ENTER) {
        if (hub_menu_idx == 0) {
          _sub = SUB_NONE;
          if (!sendHubPing()) hubMissingAlert();
        } else if (hub_menu_idx == 1) {
          toggleWalk();
        } else if (hub_menu_idx == 2) {
          _reply_return_sub = SUB_HUB_MENU;
          ContactInfo* peer = hubContact();
          if (peer) startTraceFor(peer->id.pub_key, PUB_KEY_SIZE, hubName());
          else hubMissingAlert();
        } else if (!menu_admin) {
          _sub = SUB_NONE;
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
          const uint8_t next = cyber::nextPaMode(_node_prefs->radio_fem_txgain);
          const char* cmd = next == cyber::PaNormal ? "set radio.fem.txgain normal" :
                            next == cyber::PaTurbo ? "set radio.fem.txgain on" : "set radio.fem.txgain off";
          // A handled command can still return an error. Verify the applied preference too.
          if (the_mesh.setPagerPa(cmd, 0, rbuf) && strncmp(rbuf, "OK", 2) == 0 &&
              (rbuf[2] == 0 || rbuf[2] == ' ') && _node_prefs->radio_fem_txgain == next) {
            _task->notify(UIEventType::ack);
            _task->showAlert(cyber::paAlert(next), 1500);
          } else {
            _task->showAlert(cyber::kPaError, 1500);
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
          _confirm_return = SUB_MENU;
          _sub = SUB_SOS_CFG;
        } else if (menu_idx == 7) {
          wolfScrLoad();
          const uint8_t before = g_scr_idx;
          g_scr_idx = (g_scr_idx + 1) % 5;
          if (!wolfScrSave()) { g_scr_idx = before; _task->showAlert("Не сохранено", 1500); return true; }
          static char scr_alert[24];
          snprintf(scr_alert, sizeof(scr_alert), "Экран: %u сек", (unsigned)kScrSecs[g_scr_idx]);
          _task->showAlert(scr_alert, 900);
        } else if (menu_idx == 8) {
          wolfScrLoad();
          g_scr_usb_on = g_scr_usb_on ? 0 : 1;
          if (!wolfScrSave()) { g_scr_usb_on ^= 1; _task->showAlert("Не сохранено", 1500); return true; }
          _task->showAlert(g_scr_usb_on ? "USB: экран всегда" : "USB: экран гаснет", 900);
        } else if (menu_idx == 9) {
          wolfScrLoad();
          g_ble_win_on = g_ble_win_on ? 0 : 1;
          if (!wolfScrSave()) { g_ble_win_on ^= 1; _task->showAlert("Не сохранено", 1500); return true; }
          _task->showAlert(g_ble_win_on ? "BLE окно: ВКЛ" : "BLE окно: ВЫКЛ", 900);
        } else if (menu_idx == 10) {
          _sub = SUB_SHUTDOWN_CFG;
        } else if (menu_idx == 11) {
          _sub = SUB_NONE;
          _page = HomePage::SYS;
          _sys_view = 0;
        } else if (menu_idx == 12) {
          mode_idx = g_profile;
          _sub = SUB_MODE;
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
          startTraceFor(d.pubkey_prefix, ylgr::TraceTarget::DiscoveryBytes, nm);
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
        _task->showAlert("МСК применён", 1400);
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
        const int n = the_mesh.sendSos();
        const auto& sos = the_mesh.sosSession();
        if (n < 0) {
          _task->showAlert(sos.active() ? "SOS уже запущен" : "SOS завершается", 1600);
        } else if (n == 0) {
          _task->showAlert(sos.active() ? "SOS: повтор ЛС 30с" : "Ошибка SOS", 2500);
        } else {
          _task->notify(UIEventType::ack);
          // A channel-only success was already reported by onSosStatus().
          if (sos.active()) {
            if (!sos.channelQueued()) _task->showAlert("SOS: ЛС без канала", 2500);
            else if (!sos.directQueued()) _task->showAlert("SOS: канал, ЛС 30с", 2500);
            else _task->showAlert("SOS в очереди", 1600);
          }
        }
        _sub = SUB_NONE;
        return true;
      }
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        _sub = _confirm_return;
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

    // Seven pages per scenario. The hub and diagnostics are reached from tools/settings.
    if (c == KEY_NEXT || c == KEY_RIGHT) {
      if (isCoverageWalkActive()) stopWalk();
      _page = ylgr::nextPage(g_profile, _page);
      return true;
    }

    if (c == KEY_ENTER) {
      if (_page == HomePage::FIRST) {
        const bool reading = archive_count > 0 && (_task->getPersonalUnread() > 0 || reaction.readIntent(millis()));
        switch (ylgr::shortcut(g_profile, reading, hubContact() != nullptr)) {
          case ylgr::Shortcut::Read: openInbox(); break;
          case ylgr::Shortcut::Pin: openPinPicker(); break;
          case ylgr::Shortcut::Hub: openHub(); break;
          case ylgr::Shortcut::Walk: toggleWalk(); break;
          case ylgr::Shortcut::Contacts:
            refreshContactsList();
            _page = HomePage::CONTACTS;
            if (ui_contacts_count) { contact_idx = 0; _sub = SUB_CONTACTS; }
            break;
        }
        return true;
      }
      if (_page == HomePage::TOOLS) {
        tool_idx = 0;
        _sub = SUB_TOOLS;
        return true;
      }
      if (_page == HomePage::CHANNELS) {
        refreshChannels();
        _sub = SUB_CHANNELS;
        return true;
      }
      if (_page == HomePage::INBOX) {
        if (archive_count > 0) {
          openInbox();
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
          openPinPicker();
        }
        return true;
      }
      if (_page == HomePage::AIR) {
#if UI_DISCOVER_SCREEN
        _sub = SUB_DISCOVER;
        sendDiscoverRequest();
#else
        openHeard();
#endif
        return true;
      }
      if (_page == HomePage::HUB) {
        if (walk.active) { stopWalk(); return true; }
        if (!hubContact()) { openPinPicker(); return true; }
        menu_admin = hubAdmin();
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

  _rescueOpen = true;
  next_batt_chck = millis();
  ui_started_at = millis();
  last_ble_activity_ms = ui_started_at;   // start the 15 min BLE auto-sleep timer at boot, not at the first phone connection
  _alert_expiry = 0;

  splash = new SplashScreen(this);
  home = new HomeScreen(this, &rtc_clock, sensors, node_prefs);
  setProfileBle(g_profile == ylgr::Phone);
  msg_preview = nullptr;
  setCurrScreen(splash);
}

void UITask::showAlert(const char* text, int duration_millis) {
  const uint32_t now = millis();
  const bool sos = strncmp(text, "SOS", 3) == 0 || strcmp(text, "Ошибка SOS") == 0;
  if (!sos && _sosAlert && (int32_t)(_alert_expiry - now) > 0) return;
  if (home) static_cast<HomeScreen*>(home)->cancelReaction();
  _sosAlert = sos;
  cyber::singleLine(_alert, sizeof(_alert), text, 38);
  _alert_expiry = now + duration_millis;
  _next_refresh = 0;
}

void UITask::incomingNotice(const char* label, bool mention) {
  // Receiving a message must not change power state, current page or auto-off.
  if (!isDisplayOn() || !home || static_cast<HomeScreen*>(home)->confirming() || the_mesh.isSosActive() ||
      (_sosAlert && (int32_t)(_alert_expiry - millis()) > 0)) return;
  if (curr == home && static_cast<HomeScreen*>(home)->startReaction(label, mention)) {
    _alert_expiry = 0;
    _sosAlert = false;
    _next_refresh = 0;
  } else {
    char toast[64];
    snprintf(toast, sizeof(toast), "%s %s", mention ? "[@ТЕГ]" : "[ЛС]", label);
    showAlert(toast, 1300);
  }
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
  if (!(txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_SIGNED_PLAIN)) return;

  uint8_t path_len = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  if (home) {
    ((HomeScreen *)home)->addPersonalMsg(true, from.id.pub_key, 0, path_len, from.name, text);
  }
  wakeBleIfAutoSlept();

  incomingNotice(from.name, false);

  if (!hasConnection()) {
    notify(UIEventType::contactMessage);
  }
}

void UITask::onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) {
  const int found_ch = the_mesh.findChannelIdx(channel_details.channel);
  if (found_ch < 0 || !channel_details.name[0] || !text) return;
  const uint8_t ch_idx = (uint8_t)found_ch;
  if (home) static_cast<HomeScreen*>(home)->addChannelPost(ch_idx, channel_details, text);
  // Ordinary traffic stays in RAM with no screen, LED, sound or BLE wake.
  const char* my_name = _node_prefs ? _node_prefs->node_name : nullptr;
  if (!isPersonalChannelMention(text, my_name)) {
    return;
  }

  uint8_t path_len = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  if (home) {
    ((HomeScreen *)home)->addPersonalMsg(false, nullptr, ch_idx, path_len, channel_details.name, text, &channel_details);
  }
  wakeBleIfAutoSlept();

  incomingNotice(channel_details.name, true);

  if (!hasConnection()) {
    notify(UIEventType::contactMessage);
  }
}

void UITask::onQueueSizeChanged(int msgcount) {
  // Companion sync is independent of which records were opened on this pager.
  _msgcount = msgcount;
}

void UITask::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
  (void)contact;
  (void)is_new;
  (void)path_len;
  (void)path;
}

void UITask::onProbePath(const ContactInfo &contact, uint32_t tag) {
  if (home && ((HomeScreen *)home)->handlePathDiscovered(contact, tag)) {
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
    snprintf(msg, sizeof(msg), "SOS: канал в очереди");
  } else if (!the_mesh.sosSession().directQueued()) {
    snprintf(msg, sizeof(msg), "%s", the_mesh.sosSession().channelQueued() ? "SOS: сбой ЛС" : "Ошибка SOS");
  } else if (acked == 0) {
    snprintf(msg, sizeof(msg), "SOS: нет ACK");
  } else {
    snprintf(msg, sizeof(msg), "SOS итог: ACK %u/%u", (unsigned)acked, (unsigned)total);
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

bool UITask::consumeHubCli(const ContactInfo& from, const char* text) {
  if (!home || !((HomeScreen *)home)->handleHubCliReply(from, text)) return false;
  _next_refresh = 0;
  return true;
}

bool UITask::onUnhandledResponse(const ContactInfo &from, uint32_t tag, const uint8_t* data, uint8_t len) {
  if (home && ((HomeScreen *)home)->handleHubResponse(from, tag, data, len)) {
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
  _next_refresh = 0;
}

void UITask::shutdown(bool restart) {
  if (home) static_cast<HomeScreen*>(home)->flushArchive(true);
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
  // Close the boot-only rescue window permanently, even across millis() wrap.
  if (_rescueOpen && (uint32_t)(millis() - ui_started_at) >= 8000U) _rescueOpen = false;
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
  // Swallow the entire press if a notice obscures the selected action.
  if (_inputOverlay && (ev != BUTTON_EVENT_NONE || user_btn.isPressed())) {
    user_btn.cancelClick();
    ev = BUTTON_EVENT_NONE;
  }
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
    if (!_inputOverlay) curr->handleInput(c);
    if (home) static_cast<HomeScreen*>(home)->cancelReaction();
    _auto_off = millis() + wolfAutoOffMs();
    _next_refresh = 0;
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
  if (phoneLinked() || board.isExternalPowered()) {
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
  } else if (isBluetoothEnabled() && (millis() - last_ble_activity_ms > 900000UL)) {
    // begin() initializes the timer. Tick zero is valid at boot and after wraparound.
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
    if (curr && (!_next_refresh || (int32_t)(millis() - _next_refresh) >= 0)) {
      updateDayNightContrast();
      _display->startFrame();
      int delay_millis = curr->render(*_display);
      // Keep confirmation text and the real action visible together.
      const bool dialog = curr == home && static_cast<HomeScreen*>(home)->confirming();
      _inputOverlay = false;
      if (_alert_expiry && (int32_t)(_alert_expiry - millis()) > 0 && (!dialog || _sosAlert)) {
        _inputOverlay = true;
        cyber::alert(*_display, _alert);
        _next_refresh = _alert_expiry;
      } else {
        _sosAlert = false;
        _alert_expiry = 0;
        _next_refresh = millis() + delay_millis;
      }
      _display->endFrame();
    }
#if AUTO_OFF_MILLIS > 0
    if (home && ((HomeScreen *)home)->isCoverageWalkActive()) {
      _auto_off = millis() + wolfAutoOffMs();
    }
    if ((int32_t)(millis() - _auto_off) >= 0) {
      if (home) static_cast<HomeScreen*>(home)->cancelReaction();
      _inputOverlay = false;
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
  if ((int32_t)(millis() - next_batt_chck) >= 0) {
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
          cyber::flatBattery(*_display);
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
  setProfileBle(!isBluetoothEnabled());
}

void UITask::setProfileBle(bool enabled) {
  // Reset both timers even if the radio is already in the requested state.
  ble_auto_slept = false;
  ble_win_open = false;
  ble_win_until_ms = ble_win_next_ms = 0;
  last_ble_activity_ms = millis();
  if (enabled == isBluetoothEnabled()) return;
  if (enabled) enableBluetooth();
  else disableBluetooth();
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
  if (_rescueOpen && (uint32_t)(millis() - ui_started_at) < 8000U) {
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
