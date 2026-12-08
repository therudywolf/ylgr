#pragma once
// Ylgr by RudyWolf ("Y L G R") cyberpunk view layer for the 128x64 1-bit OLED.
// Pure view code: depends only on DisplayDriver, so tools/ui_preview renders the REAL screens on a PC.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <helpers/ui/DisplayDriver.h>

#ifndef PROGMEM
  #define PROGMEM
#endif

namespace cyber {

constexpr int W = 128;
constexpr int H = 64;

// 8x8 icons, MSB-first (Adafruit drawBitmap format)
static const uint8_t kIconBolt[8]  PROGMEM = { 0x1C, 0x38, 0x70, 0x7E, 0x1C, 0x30, 0x60, 0x40 };
static const uint8_t kIconCheck[8] PROGMEM = { 0x00, 0x01, 0x03, 0x86, 0xCC, 0x78, 0x30, 0x00 };
static const uint8_t kIconCross[8] PROGMEM = { 0x00, 0x82, 0x44, 0x28, 0x10, 0x28, 0x44, 0x82 };

// ---------------------------------------------------------------- primitives
inline void on(DisplayDriver& d)  { d.setColor(UIColor::primary_txt); }
inline void off(DisplayDriver& d) { d.setColor(UIColor::window_bkg); }
inline void px(DisplayDriver& d, int x, int y) { d.fillRect(x, y, 1, 1); }
inline void hline(DisplayDriver& d, int x, int y, int w) { if (w > 0) d.fillRect(x, y, w, 1); }
inline void vline(DisplayDriver& d, int x, int y, int h) { if (h > 0) d.fillRect(x, y, 1, h); }

inline void dashed(DisplayDriver& d, int x, int y, int w, int on_len = 2, int off_len = 2) {
  for (int i = 0; i < w; i += on_len + off_len) {
    int seg = (i + on_len <= w) ? on_len : (w - i);
    d.fillRect(x + i, y, seg, 1);
  }
}

inline void dotted(DisplayDriver& d, int x, int y, int w, int step = 3) {
  for (int i = 0; i < w; i += step) px(d, x + i, y);
}

// filled tile with two chamfered corners (top-left, bottom-right).
// 05.12.2026: the cut is capped at 1 px — bigger cuts read as rounded corners on the 128x64 OLED
inline void fillChamfer(DisplayDriver& d, int x, int y, int w, int h, int c) {
  if (c > 1) c = 1;
  for (int r = 0; r < h; r++) {
    int l = (r < c) ? (c - r) : 0;
    int rr = (r >= h - c) ? (c - (h - 1 - r)) : 0;
    int len = w - l - rr;
    if (len > 0) d.fillRect(x + l, y + r, len, 1);
  }
}

inline void outlineChamfer(DisplayDriver& d, int x, int y, int w, int h, int c) {
  if (c > 1) c = 1;   // same 1 px cap as fillChamfer
  hline(d, x + c, y, w - c);
  hline(d, x, y + h - 1, w - c);
  vline(d, x, y + c, h - c);
  vline(d, x + w - 1, y, h - c);
  for (int k = 0; k < c; k++) {
    px(d, x + c - 1 - k, y + k);
    px(d, x + w - c + k, y + h - 1 - k);
  }
}

// ---------------------------------------------------------------- utf-8 helpers
inline int cpCount(const char* s) {
  int n = 0;
  for (; *s; s++) if (((uint8_t)*s & 0xC0) != 0x80) n++;
  return n;
}

inline void cpPrefix(const char* s, int n, char* out, size_t cap) {
  size_t j = 0;
  int c = 0;
  for (size_t i = 0; s[i] && j + 1 < cap; i++) {
    if (((uint8_t)s[i] & 0xC0) != 0x80) {
      if (c == n) break;
      c++;
    }
    out[j++] = s[i];
  }
  out[j] = 0;
}

inline uint32_t hash32(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
  return x;
}

// ---------------------------------------------------------------- header / footer
struct HeaderInfo {
  const char* tab;      // short page tag in the inverted tab
  const char* title;    // text right of the tab
  int pct;              // battery 0..100
  bool usb;             // external power (bolt icon)
  bool blink;           // phase for low-battery blink
  int page, pages;      // carousel position; pages == 0 -> dotted rule (sub-screen)
};

inline void header(DisplayDriver& d, const HeaderInfo& h) {
  d.setTextSize(1);
  const int tw = d.getTextWidth(h.tab) + 8;
  on(d);
  fillChamfer(d, 0, 0, tw, 11, 4);
  off(d);
  d.setCursor(3, 2);
  d.print(h.tab);
  on(d);

  // segmented battery: 4 cells + nub
  const int cx = W - 19;
  int pct = h.pct < 0 ? 0 : (h.pct > 100 ? 100 : h.pct);
  int n = (pct + 12) / 25;
  for (int i = 0; i < 4; i++) {
    int x = cx + i * 4;
    if (i < n) d.fillRect(x, 2, 3, 7);
    else d.fillRect(x, 8, 3, 1);
  }
  if (n == 0 && h.blink) d.drawRect(cx, 2, 3, 7);
  d.fillRect(cx + 16, 4, 2, 3);

  char buf[12];
  snprintf(buf, sizeof(buf), "%d%%", pct);
  int pw = d.getTextWidth(buf);
  d.setCursor(cx - 2 - pw, 2);
  d.print(buf);
  int limit = cx - 2 - pw - 2;
  if (h.usb) {
    d.drawXbm(limit - 8, 2, kIconBolt, 8, 8);
    limit -= 10;
  }

  const int tx = tw + 2;
  if (h.title && h.title[0] && limit - tx > 6) d.drawTextEllipsized(tx, 2, limit - tx, h.title);

  if (h.pages > 0) {
    const int step = 8, wbar = 6;
    int total = (h.pages - 1) * step + wbar;
    int x0 = (W - total) / 2;
    for (int i = 0; i < h.pages; i++) {
      int x = x0 + i * step;
      if (i == h.page) d.fillRect(x, 12, wbar, 3);
      else d.fillRect(x + 2, 12, 2, 2);
    }
  } else {
    dashed(d, 0, 12, W, 1, 2);
  }
}

inline void footer(DisplayDriver& d, const char* hint) {
  on(d);
  dashed(d, 0, 53, W, 2, 2);
  d.setTextSize(1);
  if (d.getTextWidth(hint) > W) d.drawTextEllipsized(0, 55, W, hint);   // never clip a hint at both edges
  else d.drawTextCentered(W / 2, 55, hint);
}

// ---------------------------------------------------------------- lists
struct ListRow { const char* text; const char* right; };

inline void list(DisplayDriver& d, const ListRow* rows, int count, int sel, int visible = 3) {
  if (count <= 0) return;
  d.setTextSize(1);
  int first = sel - 1;
  if (first > count - visible) first = count - visible;
  if (first < 0) first = 0;
  const int barW = (count > visible) ? 120 : 127;
  for (int r = 0; r < visible && first + r < count; r++) {
    int idx = first + r;
    int y = 16 + r * 12;
    const char* rt = rows[idx].right;
    int rw = (rt && rt[0]) ? d.getTextWidth(rt) + 3 : 0;
    if (idx == sel) {
      on(d);
      fillChamfer(d, 0, y - 1, barW, 10, 3);
      off(d);
    } else {
      on(d);
    }
    d.drawTextEllipsized(5, y, barW - 8 - rw, rows[idx].text);
    if (rw) d.drawTextRightAlign(barW - 3, y, rt);
    on(d);
  }
  if (count > visible) {
    for (int yy = 15; yy <= 48; yy += 2) px(d, 125, yy);
    int th = 34 * visible / count;
    if (th < 5) th = 5;
    int ty = 15 + (34 - th) * (sel < 0 ? 0 : sel) / (count - 1);
    d.fillRect(124, ty, 3, th);
  }
}

// ---------------------------------------------------------------- key/value rows with leader dots and marks
struct KvRow { const char* key; const char* val; uint8_t mark; };   // mark: 0 none, 1 ok, 2 bad

inline void kv(DisplayDriver& d, const KvRow* rows, int n, int y0 = 16, int step = 9) {
  d.setTextSize(1);
  on(d);
  for (int i = 0; i < n; i++) {
    int y = y0 + i * step;
    int right = W - 1;
    if (rows[i].mark) {
      d.drawXbm(W - 9, y, rows[i].mark == 1 ? kIconCheck : kIconCross, 8, 8);
      right = W - 12;
    }
    int kw = d.getTextWidth(rows[i].key);
    int vw = d.getTextWidth(rows[i].val);
    d.setCursor(0, y);
    d.print(rows[i].key);
    int gx = kw + 3;
    if (gx + vw > right) {
      // value too wide for the row: clip it with an ellipsis instead of overwriting the key
      d.drawTextEllipsized(gx, y, right - gx, rows[i].val);
      continue;
    }
    d.drawTextRightAlign(right, y, rows[i].val);
    int gw = (right - vw) - gx - 3;
    if (gw > 4) dotted(d, gx, y + 6, gw, 3);
  }
}

// ---------------------------------------------------------------- dialogs
inline void confirm(DisplayDriver& d, const char* title, const char* l1, const char* l2, const char* hint) {
  d.setTextSize(1);
  on(d);
  outlineChamfer(d, 2, 16, 124, 35, 5);
  d.drawTextCentered(W / 2, 20, title);
  dashed(d, 8, 30, 112, 2, 2);
  d.drawTextCentered(W / 2, 33, l1);
  d.drawTextCentered(W / 2, 41, l2);
  footer(d, hint);
}

inline void empty(DisplayDriver& d, const char* l1, const char* l2) {
  d.setTextSize(1);
  on(d);
  outlineChamfer(d, 6, 18, 116, 30, 5);
  // a line wider than the frame (a long contact name) gets an ellipsis instead of spilling over both edges
  auto line = [&d](int y, const char* s) {
    if (d.getTextWidth(s) > 110) d.drawTextEllipsized(9, y, 110, s);
    else d.drawTextCentered(W / 2, y, s);
  };
  line(26, l1);
  if (l2 && l2[0]) line(37, l2);
}

// 60-bar live RSSI spectrum inside a chamfered frame (bars are 2px wide)
inline void spectrum(DisplayDriver& d, const int8_t* ring, int n, int head) {
  on(d);
  outlineChamfer(d, 3, 26, 122, 16, 3);
  for (int i = 0; i < n; i++) {
    int val = ring[(head + i) % n];
    int h = ((val + 122) * 13) / 62;
    if (h < 1) h = 1;
    if (h > 13) h = 13;
    d.fillRect(4 + i * 2, 41 - h, 2, h);
  }
}

// ---------------------------------------------------------------- HOME
struct HomeView {
  char time[8];
  char date[14];
  uint8_t ble;        // 0 off/asleep, 1 advertising (pin shown), 2 connected
  char pin[10];
  bool paTurbo;
  bool mowOk;
  uint8_t kind;       // 0 RF vitals, 1 unread (inverted bar), 2 ack wait, 3 ack ok, 4 ack fail
  char line[44];
  char hint[12];      // right part of the unread bar, e.g. "Уд:чит"
  char volt[10];
  char est[10];
  bool blink;
};

inline void chip(DisplayDriver& d, int y, const char* t, bool alert, bool blink) {
  on(d);
  d.fillRect(73, y, 2, 7);
  if (alert && blink) {
    fillChamfer(d, 77, y - 1, 51, 9, 2);
    off(d);
  }
  d.setCursor(79, y);
  d.print(t);
  on(d);
}

inline void home(DisplayDriver& d, const HomeView& v) {
  on(d);
  outlineChamfer(d, 0, 15, 70, 24, 5);
  d.setTextSize(2);
  int tw = d.getTextWidth(v.time);
  d.setCursor((70 - tw) / 2, 19);
  d.print(v.time);
  d.setTextSize(1);

  char b1[16];
  if (v.ble == 2) strcpy(b1, "BLE: OK");
  else if (v.ble == 1) snprintf(b1, sizeof(b1), "#%s", v.pin);
  else strcpy(b1, "BLE: СОН");
  chip(d, 16, b1, false, v.blink);
  chip(d, 25, v.paTurbo ? "PA:ТУРБО" : "PA:ЭКО", false, v.blink);
  chip(d, 34, v.mowOk ? "МСК: OK" : "МСК: !!", !v.mowOk, v.blink);

  const int y = 41;
  if (v.kind == 1) {
    on(d);
    fillChamfer(d, 0, y, W, 10, 3);
    off(d);
    int hw = v.hint[0] ? d.getTextWidth(v.hint) + 6 : 0;
    d.drawTextEllipsized(5, y + 1, W - 10 - hw, v.line);
    if (hw) d.drawTextRightAlign(W - 5, y + 1, v.hint);
    on(d);
  } else {
    char t[52];
    snprintf(t, sizeof(t), "%s%s", (v.kind == 0) ? "" : "> ", v.line);
    d.drawTextEllipsized(1, y + 1, W - 2, t);
  }

  dashed(d, 0, 52, W, 2, 2);
  char b2[24];
  snprintf(b2, sizeof(b2), "%s %s", v.volt, v.est);
  d.setCursor(0, 55);
  d.print(b2);
  d.drawTextRightAlign(W - 1, 55, v.date);
}

// ---------------------------------------------------------------- boot frames
inline void typed(DisplayDriver& d, int x, int y, const char* s, uint32_t t, uint32_t t0, bool cursor) {
  if (t < t0 || !s) return;
  int total = cpCount(s);
  int shown = (int)((t - t0) / 24);
  bool done = shown >= total;
  if (shown > total) shown = total;
  char buf[48];
  cpPrefix(s, shown, buf, sizeof(buf));
  d.setCursor(x, y);
  d.print(buf);
  if (cursor && !done) d.fillRect(x + d.getTextWidth(buf), y, 5, 7);
}

struct SplashView {
  const uint8_t* icon;
  int iw, ih;
  const char* ver;
  const char* l1;
  const char* l2;
  const char* l3;
  uint32_t ms;
};

inline const char* shortVerTag(const char* ver) {
  if (!ver || !ver[0]) return "";
  if (strncmp(ver, "Ylgr ", 5) == 0) return ver + 5;
  return ver;
}

inline void brandBadge(DisplayDriver& d, const char* ver, uint32_t ms, bool instant) {
  if (instant || ms >= 300) {
    on(d);
    fillChamfer(d, 38, 1, 89, 11, 3);
    off(d);
    d.setCursor(53, 3);   // "Y  L  G  R" (10 знаков, 59 px) по центру плашки 89 px
    d.print("Y  L  G  R");
    on(d);
  } else {
    typed(d, 53, 3, "Y  L  G  R", ms, 0, true);
  }
  if (instant) {
    d.setCursor(40, 15);
    d.print("by RudyWolf");
  } else {
    typed(d, 40, 15, "by RudyWolf", ms, 220, ms < 480);
  }
  if ((instant || ms > 450) && ver && ver[0]) {
    char vbuf[20];
    snprintf(vbuf, sizeof(vbuf), "%s // V4.2", shortVerTag(ver));
    d.setCursor(40, 26);
    d.print(vbuf);
  }
}

inline void splash(DisplayDriver& d, const SplashView& s) {
  on(d);
  d.setTextSize(1);
  const int ix = 2, iy = 5;
  if (s.ms < 550) {                               // clean top-down reveal (the old jittery glitch-in distorted the wolf)
    int rows = (int)((s.ms * (uint32_t)s.ih) / 550u);
    if (rows > 0) d.drawXbm(ix, iy, s.icon, s.iw, rows);
  } else {
    d.drawXbm(ix, iy, s.icon, s.iw, s.ih);
  }
  brandBadge(d, s.ver, s.ms, false);
  int rw = (int)((s.ms * (uint32_t)W) / 500u);
  dashed(d, 0, 37, rw > W ? W : rw, 2, 2);
  typed(d, 0, 40, s.l1, s.ms, 450, s.ms < 1150);
  typed(d, 0, 48, s.l2, s.ms, 1150, s.ms < 1850);
  typed(d, 0, 56, s.l3, s.ms, 1850, s.ms < 2550);
}

// first frame, drawn before radio init (replaces the stock "Loading...")
inline void boot(DisplayDriver& d, const uint8_t* icon, int iw, int ih, const char* l1, const char* l2, const char* ver = "Ylgr") {
  on(d);
  d.setTextSize(1);
  d.drawXbm(2, 5, icon, iw, ih);
  brandBadge(d, ver, 9999, true);
  dashed(d, 0, 37, W, 2, 2);
  d.setCursor(0, 40);
  d.print(l1);
  d.setCursor(0, 48);
  d.print(l2);
}

}  // namespace cyber
