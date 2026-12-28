#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ylgr_tls {

// One versioned NVS value. DER buffers are zero padded; the server receives
// only the exact lengths. No pointer or library context is persisted.
struct Identity {
  uint32_t version;
  uint16_t keyLen;
  uint16_t certLen;
  uint8_t key[1280];
  uint8_t cert[1024];
  uint8_t digest[32];
};

enum class Read { Missing, Present, Error };
enum class State { Pending, Ready, StorageError, Invalid, CryptoError };

struct Storage {
  virtual Read load(Identity& identity) = 0;
  virtual bool save(const Identity& identity) = 0;
};

using Entropy = int (*)(void*, unsigned char*, size_t);
bool valid(const Identity& identity);
bool fingerprint(const Identity& identity, char* out, size_t capacity);
State provision(Storage& store, Identity& identity, Entropy entropy, void* context);

#if defined(ESP_PLATFORM)
void begin();
State state();
const Identity* active();
#endif
}  // namespace ylgr_tls
