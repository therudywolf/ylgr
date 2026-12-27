#pragma once
#include <stdint.h>

namespace ylgr {

enum Profile : uint8_t { Phone, Standalone, Coverage, ProfileCount };
enum Page : uint8_t { FIRST, INBOX, CONTACTS, AIR, HUB, SYS, MENU, CHANNELS, TOOLS, Count };
enum class Shortcut : uint8_t { Read, Contacts, Pin, Hub, Walk };

inline Profile profile(uint8_t raw) {
  return raw < ProfileCount ? static_cast<Profile>(raw) : Phone;
}

constexpr uint8_t PageCount = 7;
inline Page pageAt(Profile mode, uint8_t position) {
  static const Page pages[ProfileCount][PageCount] = {
    {FIRST, INBOX, CHANNELS, CONTACTS, AIR, TOOLS, MENU},
    {FIRST, INBOX, CONTACTS, CHANNELS, AIR, TOOLS, MENU},
    {FIRST, AIR, TOOLS, CONTACTS, INBOX, CHANNELS, MENU}
  };
  return pages[profile(mode)][position % PageCount];
}

inline uint8_t positionOf(Profile mode, uint8_t page) {
  if (page == HUB) page = TOOLS;
  if (page == SYS) page = MENU;
  for (uint8_t i = 0; i < PageCount; ++i) {
    if (pageAt(mode, i) == page) return i;
  }
  return 0;
}

inline Page nextPage(Profile mode, uint8_t page) {
  if (page == SYS) return MENU;
  if (page == HUB) return TOOLS;
  return pageAt(mode, positionOf(mode, page) + 1);
}

inline Shortcut shortcut(Profile mode, bool unread, bool pinned) {
  if (unread) return Shortcut::Read;
  if (mode == Standalone) return Shortcut::Contacts;
  if (!pinned) return Shortcut::Pin;
  return mode == Coverage ? Shortcut::Walk : Shortcut::Hub;
}

} // namespace ylgr
