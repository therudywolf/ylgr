#pragma once
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
#include "IdentityStore.h"
#include "HubCopies.h"

namespace HubStorage {
bool read(FILESYSTEM& fs, Record id, uint8_t* out, size_t cap, size_t& n);
bool save(FILESYSTEM& fs, Record id, const uint8_t* data, size_t n);
bool prepare(FILESYSTEM& fs, mesh::LocalIdentity& identity);
bool create(FILESYSTEM& fs, mesh::LocalIdentity& identity);
void finish(FILESYSTEM& fs);
bool fresh();
bool degraded();
[[noreturn]] void hold(const char* reason);
}
#endif
