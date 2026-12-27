#pragma once
#include "CyberUI.h"
#include "../YlgrAir.h"

namespace cyber {
inline void airAge(char* out, size_t cap, uint32_t seconds) {
  if (seconds < 60) snprintf(out, cap, "%lu с", (unsigned long)seconds);
  else if (seconds < 3600) snprintf(out, cap, "%lu мин", (unsigned long)(seconds / 60));
  else snprintf(out, cap, "%lu ч", (unsigned long)(seconds / 3600));
}

inline void heard(DisplayDriver& d, const YlgrAir& air, const YlgrAir::Cursor& cur, uint32_t now) {
  const int index = cur.index(air);
  const auto* packet = air.get(index);
  if (!packet) {
    header(d, "ПАКЕТЫ", "0/32");
    note(d, "Пока нет пакетов", "Жду приёма");
    footer(d, "2x назад");
    return;
  }
  char title[24];
  snprintf(title, sizeof(title), "%d/%d", index + 1, (int)air.size());
  if (!cur.details) {
    header(d, "ПАКЕТЫ", title);
    const int first = index / 3 * 3;
    ListRow rows[3];
    char labels[3][18], ages[3][16];
    int n = 0;
    for (; n < 3 && first + n < air.size(); ++n) {
      const auto* r = air.get(first + n);
      snprintf(labels[n], sizeof(labels[n]), "%s %s", r->name(), r->direct() ? "DIRECT" : "FLOOD");
      airAge(ages[n], sizeof(ages[n]), r->age(now));
      rows[n] = {labels[n], ages[n]};
    }
    list(d, rows, n, index - first);
    footer(d, "1x след. Уд детали");
    return;
  }
  char age[16], rssi[20], snr[20], hops[20];
  airAge(age, sizeof(age), packet->age(now));
  header(d, packet->name(), age);
  snprintf(rssi, sizeof(rssi), "%.0f dBm", packet->rssi);
  snprintf(snr, sizeof(snr), "%+.2f дБ", packet->snr);
  snprintf(hops, sizeof(hops), "%u x %uB", (unsigned)packet->hops, (unsigned)packet->hashBytes);
  const bool direct = packet->direct();
  const KvRow rows[] = {
    {"Режим", direct ? "DIRECT" : "FLOOD", 0}, {"RSSI", rssi, 0}, {"SNR", snr, 0},
    {direct ? "Маршрут" : "Переходы", direct ? "Задан" : hops, 0}
  };
  kv(d, rows, 4);
  footer(d, "1x след. Уд список");
}
} // namespace cyber
