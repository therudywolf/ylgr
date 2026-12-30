// The real ClientACL and Packet path validator run against an in-memory
// storage API. Keys and derived bytes are deterministic test markers only.
#include <helpers/ClientACL.h>
#include <helpers/HubStorage.h>
#include <cassert>
#include <cstdio>

namespace mesh {
Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }
LocalIdentity::LocalIdentity() = default;
void LocalIdentity::calcSharedSecret(uint8_t* out, const uint8_t* key) const {
  memset(out, key[1], PUB_KEY_SIZE);
}
}

namespace HubStorage {
bool read(FILESYSTEM& fs, Record id, uint8_t* out, size_t cap, size_t& n) {
  assert(id == Record::Acl);
  n = fs.bytes.size();
  if (n > cap) return false;
  if (n) memcpy(out, fs.bytes.data(), n);
  return fs.readOK;
}

bool save(FILESYSTEM& fs, Record id, const uint8_t* data, size_t n) {
  assert(id == Record::Acl && n <= MAX_CLIENTS * 136 && n % 136 == 0);
  ++fs.writes;
  if (!fs.writeOK) return false;
  fs.bytes.assign(data, data + n);
  return true;
}
}

using Bytes = std::vector<uint8_t>;

static void append(Bytes& bytes, uint8_t id, uint8_t perms) {
  Bytes row(136);
  row[0] = 9;
  row[1] = id;
  row[32] = perms;
  row[33] = 0x78;
  row[34] = 0x56;
  row[35] = 0x34;
  row[36] = 0x12;
  row[39] = id == 1 ? OUT_PATH_UNKNOWN : 0x60; // 32 two-byte hops
  for (int i = 0; i < 64; ++i) row[40 + i] = uint8_t(i);
  memset(row.data() + 104, id, 32);
  bytes.insert(bytes.end(), row.begin(), row.end());
}

static void roundTrip(const mesh::LocalIdentity& self) {
  fs::FS disk;
  ClientACL acl;
  assert(!acl.clear() && !acl.save(&disk) && !acl.load(nullptr, self));
  assert(acl.load(&disk, self) && acl.getNumClients() == 0);
  append(disk.bytes, 1, PERM_ACL_ADMIN);
  append(disk.bytes, 2, 0x81);
  const Bytes expected = disk.bytes;
  disk.bytes[104] = 99; // stale secret must be recalculated
  assert(acl.load(&disk, self) && acl.getNumClients() == 2);
  auto* admin = acl.getClientByIdx(0);
  assert(admin->isAdmin() && admin->shared_secret[0] == 1);
  assert(admin->extra.room.sync_since == 0x12345678);
  assert(acl.getClientByIdx(1)->out_path[63] == 63);
  uint8_t guest[PUB_KEY_SIZE] = {7};
  assert(acl.putClient(mesh::Identity(guest), PERM_ACL_GUEST));
  assert(acl.save(&disk) && disk.writes == 1 && disk.bytes == expected);
  assert(acl.save(&disk, [](ClientInfo* c) { return c->isAdmin(); }));
  assert(disk.writes == 2 && disk.bytes == Bytes(expected.begin(), expected.begin() + 136));
  disk.writeOK = false;
  assert(!acl.clear() && acl.getNumClients() == 3 && disk.bytes.size() == 136);
  disk.writeOK = true;
  assert(acl.clear() && disk.bytes.empty() && disk.writes == 4);
  assert(acl.getNumClients() == 0 && acl.load(&disk, self) && !acl.getNumClients());
}

static void rejectBadLists(const mesh::LocalIdentity& self) {
  fs::FS disk;
  ClientACL acl;
  append(disk.bytes, 1, PERM_ACL_ADMIN);
  append(disk.bytes, 2, PERM_ACL_READ_WRITE);
  const Bytes good = disk.bytes;
  auto reject = [&](const Bytes& bad, bool readOK = true) {
    disk.bytes = good;
    disk.readOK = true;
    assert(acl.load(&disk, self) && acl.getNumClients() == 2);
    disk.bytes = bad;
    disk.readOK = readOK;
    assert(!acl.load(&disk, self) && !acl.getNumClients());
    assert(!acl.getClient(good.data(), PUB_KEY_SIZE));
    assert(!acl.save(&disk) && !acl.clear() && !disk.writes);
  };
  reject(good, false);
  for (size_t tail = 1; tail < 136; ++tail) reject(Bytes(good.begin(), good.begin() + 136 + tail));
  for (int field : {32, 37, 38, 39}) {
    Bytes bad = good;
    bad[136 + field] = field == 32 ? 0 : 0x61; // path would take 66 bytes
    reject(bad);
  }
  auto bad = good;
  bad[136 + 39] = 0xc1; // reserved path width
  reject(bad);
  memset(bad.data() + 136, 0, 32);
  bad[136 + 39] = OUT_PATH_UNKNOWN;
  reject(bad);
  memcpy(bad.data() + 136, good.data(), 32); // duplicate identity
  reject(bad);
  bad.resize(136 * (MAX_CLIENTS + 1));
  assert(!ClientACL::validRecords(bad.data(), bad.size()));
  reject(bad);
}

static void permissions(const mesh::LocalIdentity& self) {
  fs::FS disk;
  ClientACL acl;
  append(disk.bytes, 1, PERM_ACL_ADMIN);
  append(disk.bytes, 2, PERM_ACL_READ_ONLY);
  const Bytes old = disk.bytes;
  const uint8_t* admin = old.data();
  const uint8_t* reader = admin + 136;
  assert(acl.load(&disk, self));
  assert(!acl.applyPermissionsAndSave(self, admin, 0, 0));
  assert(!acl.applyPermissionsAndSave(self, admin, 1, 0)); // ambiguous prefix
  assert(!acl.applyPermissionsAndSave(self, admin, 2, PERM_ACL_ADMIN));
  assert(!acl.applyPermissionsAndSave(self, admin, 33, 0));
  assert(!disk.writes);
  disk.writeOK = false;
  assert(!acl.applyPermissionsAndSave(self, reader, 32, PERM_ACL_ADMIN));
  assert(!acl.getClient(reader, 32)->isAdmin());
  assert(!acl.applyPermissionsAndSave(self, admin, 2, 0));
  assert(acl.getClient(admin, 32)->isAdmin() && acl.getNumClients() == 2 && disk.bytes == old);
  disk.writeOK = true;
  assert(acl.applyPermissionsAndSave(self, admin, 2, 0));
  assert(disk.bytes == Bytes(old.begin() + 136, old.end()) && !acl.getClient(admin, 32));
  assert(acl.applyPermissionsAndSave(self, reader, 32, PERM_ACL_ADMIN));
  assert(acl.load(&disk, self) && acl.getClient(reader, 32)->isAdmin());
  assert(acl.applyPermissionsAndSave(self, reader, 32, 0));
  assert(disk.bytes.empty() && !acl.getNumClients());
  assert(acl.applyPermissionsAndSave(self, admin, 32, PERM_ACL_ADMIN));
  assert(acl.load(&disk, self) && acl.getClient(admin, 32)->isAdmin());
}

static void fullTable(const mesh::LocalIdentity& self) {
  fs::FS disk;
  ClientACL acl;
  for (int i = 0; i < MAX_CLIENTS; ++i) append(disk.bytes, i + 1, PERM_ACL_ADMIN);
  assert(acl.load(&disk, self) && acl.getNumClients() == MAX_CLIENTS);
  const uint8_t other[32] = {7};
  assert(!acl.applyPermissionsAndSave(self, other, 32, PERM_ACL_ADMIN));
  assert(!disk.writes);
  disk.bytes[32] = PERM_ACL_READ_ONLY;
  assert(acl.load(&disk, self));
  disk.writeOK = false;
  assert(!acl.applyPermissionsAndSave(self, other, 32, PERM_ACL_ADMIN));
  assert(!acl.getClient(other, 32) && acl.getClient(disk.bytes.data(), 32));
  disk.writeOK = true;
  assert(acl.applyPermissionsAndSave(self, other, 32, PERM_ACL_ADMIN));
  assert(acl.getNumClients() == MAX_CLIENTS && acl.getClient(other, 32)->isAdmin());
}

int main() {
  uint8_t parsed = 3;
  for (auto text : {"", "x", "0x03", "-1", "256", "300", "3a", "3 0"})
    assert(!ClientACL::parsePermissions(text, parsed) && parsed == 3);
  assert(ClientACL::parsePermissions("0", parsed) && parsed == 0);
  assert(ClientACL::parsePermissions("255", parsed) && parsed == 255);
  mesh::LocalIdentity self;
  roundTrip(self);
  rejectBadLists(self);
  permissions(self);
  fullTable(self);
  puts("PASS hub ACL format, filtering, all 135 short tails, invalid records, write failure, revocation and eviction");
}
