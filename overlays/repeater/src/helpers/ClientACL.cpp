#include "ClientACL.h"

#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
#include <helpers/HubStorage.h>
#include <memory>
#include <new>

namespace {
// Legacy /s_contacts layout. Keep the unaligned timestamp byte-compatible.
constexpr size_t RecordBytes = 136;
constexpr size_t Permissions = 32, SyncSince = 33, Reserved = 37;
constexpr size_t PathLen = 39, Path = 40, Secret = 104;
static_assert(PUB_KEY_SIZE == 32 && MAX_PATH_SIZE == 64, "Unexpected ACL layout");

void wipe(void* data, size_t n) {
  volatile uint8_t* p = static_cast<volatile uint8_t*>(data);
  while (n--) *p++ = 0;
}

// Keep the full table off the task stack, including during remote commands.
struct AclBuffer {
  uint8_t data[MAX_CLIENTS * RecordBytes];
  ~AclBuffer() { wipe(data, sizeof(data)); }
};
}

bool ClientACL::validRecords(const uint8_t* data, size_t n) {
  if ((!data && n) || n > MAX_CLIENTS * RecordBytes || n % RecordBytes) return false;
  const uint8_t empty[PUB_KEY_SIZE] = {};
  for (size_t i = 0; i < n; i += RecordBytes) {
    const uint8_t* row = data + i;
    if (!memcmp(row, empty, PUB_KEY_SIZE) ||
        (row[Permissions] & PERM_ACL_ROLE_MASK) == PERM_ACL_GUEST ||
        row[Reserved] || row[Reserved + 1] ||
        (row[PathLen] != OUT_PATH_UNKNOWN && !mesh::Packet::isValidPathLen(row[PathLen]))) {
      return false;
    }
    for (size_t j = 0; j < i; j += RecordBytes) {
      if (!memcmp(data + j, row, PUB_KEY_SIZE)) return false;
    }
  }
  return true;
}

bool ClientACL::load(FILESYSTEM* fs, const mesh::LocalIdentity& self_id) {
  // A failed read must neither grant a prefix of the list nor authorize a
  // later save of the resulting empty table over damaged storage.
  _fs = nullptr;
  num_clients = 0;
  wipe(clients, sizeof(clients));
  if (!fs) return false;
  std::unique_ptr<AclBuffer> buf(new (std::nothrow) AclBuffer);
  size_t n = 0;
  if (!buf || !HubStorage::read(*fs, HubStorage::Record::Acl, buf->data, sizeof(buf->data), n) ||
      !validRecords(buf->data, n)) return false;

  for (size_t i = 0; i < n; i += RecordBytes) {
    const uint8_t* row = buf->data + i;
    ClientInfo& c = clients[i / RecordBytes];
    c.id = mesh::Identity(row);
    c.permissions = row[Permissions];
    memcpy(&c.extra.room.sync_since, row + SyncSince, 4);
    c.out_path_len = row[PathLen];
    memcpy(c.out_path, row + Path, sizeof(c.out_path));
    self_id.calcSharedSecret(c.shared_secret, c.id.pub_key);
  }
  _fs = fs;
  num_clients = n / RecordBytes;
  return true;
}

bool ClientACL::save(FILESYSTEM* fs, bool (*filter)(ClientInfo*)) {
  if (!fs || fs != _fs) return false;
  std::unique_ptr<AclBuffer> buf(new (std::nothrow) AclBuffer);
  if (!buf) return false;
  size_t n = 0;
  for (int i = 0; i < num_clients; ++i) {
    ClientInfo& c = clients[i];
    if ((c.permissions & PERM_ACL_ROLE_MASK) == PERM_ACL_GUEST || (filter && !filter(&c))) continue;
    uint8_t* row = buf->data + n;
    memcpy(row, c.id.pub_key, PUB_KEY_SIZE);
    row[Permissions] = c.permissions;
    memcpy(row + SyncSince, &c.extra.room.sync_since, 4);
    row[Reserved] = row[Reserved + 1] = 0;
    row[PathLen] = c.out_path_len;
    memcpy(row + Path, c.out_path, sizeof(c.out_path));
    memcpy(row + Secret, c.shared_secret, PUB_KEY_SIZE);
    n += RecordBytes;
  }
  return validRecords(buf->data, n) && HubStorage::save(*fs, HubStorage::Record::Acl, buf->data, n);
}

bool ClientACL::clear() {
  const uint8_t empty = 0;
  if (!_fs || !HubStorage::save(*_fs, HubStorage::Record::Acl, &empty, 0)) return false;
  num_clients = 0;
  wipe(clients, sizeof(clients));
  return true;
}

bool ClientACL::parsePermissions(const char* text, uint8_t& perms) {
  // Invalid text must not turn into a revocation or wrap to another role.
  if (!text || !*text) return false;
  unsigned value = 0;
  for (; *text; ++text) {
    if (*text < '0' || *text > '9') return false;
    value = value * 10 + (*text - '0');
    if (value > 255) return false;
  }
  perms = static_cast<uint8_t>(value);
  return true;
}

bool ClientACL::applyPermissionsAndSave(const mesh::LocalIdentity& self_id, const uint8_t* pubkey,
                                        int key_len, uint8_t perms) {
  if (!_fs || !pubkey || key_len <= 0 || key_len > PUB_KEY_SIZE) return false;
  if (key_len < PUB_KEY_SIZE) {
    // A shortened key can identify a single revocation target only.
    if ((perms & PERM_ACL_ROLE_MASK) != PERM_ACL_GUEST) return false;
    int matches = 0;
    for (int i = 0; i < num_clients; ++i) {
      if (!memcmp(pubkey, clients[i].id.pub_key, key_len)) ++matches;
    }
    if (matches != 1) return false;
  }
  // Deletion compacts the table and insertion can evict a client. Stage
  // both changes until the entire replacement has been confirmed.
  std::unique_ptr<ClientACL> next(new (std::nothrow) ClientACL(*this));
  if (!next) return false;
  const bool ok = next->applyPermissions(self_id, pubkey, key_len, perms) && next->save(_fs);
  if (ok) *this = *next;
  wipe(next->clients, sizeof(next->clients));
  return ok;
}

#else
static File openWrite(FILESYSTEM* _fs, const char* filename) {
  #if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    _fs->remove(filename);
    return _fs->open(filename, FILE_O_WRITE);
  #elif defined(RP2040_PLATFORM)
    return _fs->open(filename, "w");
  #else
    return _fs->open(filename, "w", true);
  #endif
}

void ClientACL::load(FILESYSTEM* fs, const mesh::LocalIdentity& self_id) {
  _fs = fs;
  num_clients = 0;
  if (_fs->exists("/s_contacts")) {
  #if defined(RP2040_PLATFORM)
    File file = _fs->open("/s_contacts", "r");
  #else
    File file = _fs->open("/s_contacts");
  #endif
    if (file) {
      bool full = false;
      while (!full) {
        ClientInfo c;
        uint8_t pub_key[32];
        uint8_t unused[2];

        memset(&c, 0, sizeof(c));

        bool success = (file.read(pub_key, 32) == 32);
        success = success && (file.read((uint8_t *) &c.permissions, 1) == 1);
        success = success && (file.read((uint8_t *) &c.extra.room.sync_since, 4) == 4);
        success = success && (file.read(unused, 2) == 2);
        success = success && (file.read((uint8_t *)&c.out_path_len, 1) == 1);
        success = success && (file.read(c.out_path, 64) == 64);
        success = success && (file.read(c.shared_secret, PUB_KEY_SIZE) == PUB_KEY_SIZE); // will be recalculated below

        if (!success) break; // EOF

        c.id = mesh::Identity(pub_key);
        self_id.calcSharedSecret(c.shared_secret, pub_key);  // recalculate shared secrets in case our private key changed
        if (num_clients < MAX_CLIENTS) {
          clients[num_clients++] = c;
        } else {
          full = true;
        }
      }
      file.close();
    }
  }
}

void ClientACL::save(FILESYSTEM* fs, bool (*filter)(ClientInfo*)) {
  _fs = fs;
  File file = openWrite(_fs, "/s_contacts");
  if (file) {
    uint8_t unused[2];
    memset(unused, 0, sizeof(unused));

    for (int i = 0; i < num_clients; i++) {
      auto c = &clients[i];
      if (c->permissions == 0 || (filter && !filter(c))) continue;    // skip deleted entries, or by filter function

      bool success = (file.write(c->id.pub_key, 32) == 32);
      success = success && (file.write((uint8_t *) &c->permissions, 1) == 1);
      success = success && (file.write((uint8_t *) &c->extra.room.sync_since, 4) == 4);
      success = success && (file.write(unused, 2) == 2);
      success = success && (file.write((uint8_t *)&c->out_path_len, 1) == 1);
      success = success && (file.write(c->out_path, 64) == 64);
      success = success && (file.write(c->shared_secret, PUB_KEY_SIZE) == PUB_KEY_SIZE);

      if (!success) break; // write failed
    }
    file.close();
  }
}

bool ClientACL::clear() {
  if (!_fs) return false; // no filesystem, nothing to clear
  if (_fs->exists("/s_contacts")) {
    _fs->remove("/s_contacts");
  }
  memset(clients, 0, sizeof(clients));
  num_clients = 0;
  return true;
}
#endif

ClientInfo* ClientACL::getClient(const uint8_t* pubkey, int key_len) {
  for (int i = 0; i < num_clients; i++) {
    if (memcmp(pubkey, clients[i].id.pub_key, key_len) == 0) return &clients[i];  // already known
  }
  return NULL;  // not found
}

ClientInfo* ClientACL::putClient(const mesh::Identity& id, uint8_t init_perms) {
  uint32_t min_time = 0xFFFFFFFF;
  ClientInfo* oldest = NULL;
  for (int i = 0; i < num_clients; i++) {
    if (id.matches(clients[i].id)) return &clients[i];  // already known
    if (!clients[i].isAdmin() && clients[i].last_activity < min_time) {
      oldest = &clients[i];
      min_time = oldest->last_activity;
    }
  }

  ClientInfo* c;
  if (num_clients < MAX_CLIENTS) {
    c = &clients[num_clients++];
  } else {
    if (oldest == NULL) return NULL; // every entry is an admin, so don't evict
    c = oldest;  // evict least active contact
  }
  memset(c, 0, sizeof(*c));
  c->permissions = init_perms;
  c->id = id;
  c->out_path_len = OUT_PATH_UNKNOWN;
  return c;
}

bool ClientACL::applyPermissions(const mesh::LocalIdentity& self_id, const uint8_t* pubkey, int key_len, uint8_t perms) {
  ClientInfo* c;
  if ((perms & PERM_ACL_ROLE_MASK) == PERM_ACL_GUEST) {  // guest role is not persisted in contacts
    c = getClient(pubkey, key_len);
    if (c == NULL) return false;   // partial pubkey not found

    num_clients--;   // delete from contacts[]
    int i = c - clients;
    while (i < num_clients) {
      clients[i] = clients[i + 1];
      i++;
    }
  } else {
    if (key_len < PUB_KEY_SIZE) return false;   // need complete pubkey when adding/modifying

    mesh::Identity id(pubkey);
    c = putClient(id, 0);
    if (c == NULL) return false; // couldn't put client

    c->permissions = perms;  // update their permissions
    self_id.calcSharedSecret(c->shared_secret, pubkey);
  }
  return true;
}
