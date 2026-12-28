// Offline first-boot, persistence and HTTPS identity checks. No sockets or files.
#include <helpers/web/DeviceTls.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>

#define CHECK(test) do { if (!(test)) { \
  std::fprintf(stderr, "FAIL device_tls:%d: %s\n", __LINE__, #test); std::exit(1); \
} } while (false)

namespace {
using namespace ylgr_tls;

struct Memory : Storage {
  enum Fault { None, ShortRead, LoadError, SaveError, ReadbackError, WrongReadback };
  Fault fault = None;
  Identity blob{};
  bool present = false;
  int reads = 0, writes = 0;

  Read load(Identity& out) override {
    ++reads;
    if (fault == LoadError || (fault == ReadbackError && writes)) return Read::Error;
    if (!present) return Read::Missing;
    if (fault == ShortRead) {
      std::memcpy(&out, &blob, sizeof(blob) / 2);
      return Read::Error;
    }
    out = blob;
    return Read::Present;
  }

  bool save(const Identity& in) override {
    ++writes;
    if (fault == SaveError) return false;
    if (fault != WrongReadback) blob = in;
    present = true;
    return true;
  }
};

int unavailable(void*, unsigned char*, size_t) {
  return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
}

Identity firstBoot(Memory& store) {
  mbedtls_entropy_context entropy;
  mbedtls_entropy_init(&entropy);
  Identity out{};
  CHECK(provision(store, out, mbedtls_entropy_func, &entropy) == State::Ready);
  mbedtls_entropy_free(&entropy);
  CHECK(store.reads == 2 && store.writes == 1 && store.present);
  CHECK(valid(out) && std::memcmp(&out, &store.blob, sizeof(out)) == 0);
  return out;
}

void checkClosed(const Identity& out) {
  CHECK(!valid(out) && out.keyLen == 0 && out.certLen == 0);
  for (auto byte : out.key) CHECK(byte == 0);
}

void invalidBlob(const Identity& bad, const Identity& previous) {
  char text[65];
  CHECK(!valid(bad) && !fingerprint(bad, text, sizeof(text)));
  Memory store;
  store.blob = bad;
  store.present = true;
  Identity out = previous;
  CHECK(provision(store, out, unavailable, nullptr) == State::Invalid);
  checkClosed(out);
  CHECK(store.reads == 1 && store.writes == 0);
  CHECK(std::memcmp(&store.blob, &bad, sizeof(bad)) == 0);
}

void invalidRecords(const Identity& first, const Identity& second) {
  Identity bad = first;
  bad.digest[0] ^= 1;
  invalidBlob(bad, first);
  // Keep the record checksum correct to test the identity validation itself.
  auto checkRecord = [&] {
    CHECK(mbedtls_sha256_ret(reinterpret_cast<const uint8_t*>(&bad),
                             offsetof(Identity, digest), bad.digest, 0) == 0);
    invalidBlob(bad, first);
  };
  bad = first;
  bad.version = 0;
  checkRecord();
  bad = first;
  bad.certLen = sizeof(bad.cert) + 1;
  checkRecord();
  bad = first;
  bad.keyLen = 0;
  checkRecord();
  bad = first;
  bad.keyLen = second.keyLen;
  std::memcpy(bad.key, second.key, sizeof(bad.key));
  checkRecord();
}

void failures(const Identity& previous) {
  Memory empty;
  Identity out = previous;
  CHECK(provision(empty, out, unavailable, nullptr) == State::CryptoError);
  checkClosed(out);
  CHECK(empty.reads == 1 && empty.writes == 0);

  mbedtls_entropy_context entropy;
  mbedtls_entropy_init(&entropy);
  for (auto fault : {Memory::LoadError, Memory::ShortRead, Memory::SaveError,
                     Memory::ReadbackError, Memory::WrongReadback}) {
    Memory store;
    store.fault = fault;
    const bool existing = fault == Memory::LoadError || fault == Memory::ShortRead;
    store.blob = previous;
    store.present = existing;
    out = previous;
    CHECK(provision(store, out, mbedtls_entropy_func, &entropy) == State::StorageError);
    checkClosed(out);
    const bool readback = fault == Memory::ReadbackError || fault == Memory::WrongReadback;
    CHECK(store.reads == (readback ? 2 : 1));
    CHECK(store.writes == (existing ? 0 : 1));
    if (existing) CHECK(std::memcmp(&store.blob, &previous, sizeof(previous)) == 0);
    if (fault == Memory::ReadbackError) {
      store.fault = Memory::None;
      CHECK(provision(store, out, unavailable, nullptr) == State::Ready);
      CHECK(store.writes == 1 && std::memcmp(&out, &store.blob, sizeof(out)) == 0);
    }
  }
  mbedtls_entropy_free(&entropy);
}

void checkFingerprint(const Identity& id) {
  unsigned char digest[32];
  CHECK(mbedtls_sha256_ret(id.cert, id.certLen, digest, 0) == 0);
  char text[65], expected[65];
  for (size_t i = 0; i < sizeof(digest); ++i)
    std::snprintf(expected + i * 2, 3, "%02x", static_cast<unsigned>(digest[i]));
  CHECK(!fingerprint(id, text, sizeof(text) - 1));
  std::memset(text, '?', sizeof(text));
  CHECK(fingerprint(id, text, sizeof(text)));
  CHECK(std::memcmp(text, expected, sizeof(text)) == 0);
}

using Queue = std::deque<unsigned char>;
struct Pipe {
  Queue& incoming;
  Queue& outgoing;

  static int send(void* context, const unsigned char* buf, size_t size) {
    auto& q = static_cast<Pipe*>(context)->outgoing;
    q.insert(q.end(), buf, buf + size);
    return static_cast<int>(size);
  }
  static int receive(void* context, unsigned char* buf, size_t size) {
    auto& q = static_cast<Pipe*>(context)->incoming;
    if (q.empty()) return MBEDTLS_ERR_SSL_WANT_READ;
    size = std::min(size, q.size());
    std::copy_n(q.begin(), size, buf);
    q.erase(q.begin(), q.begin() + size);
    return static_cast<int>(size);
  }
};

struct Endpoint {
  mbedtls_ssl_config config;
  mbedtls_ssl_context ssl;
  Endpoint(int role, mbedtls_ctr_drbg_context& rng) {
    static const int suites[] = {MBEDTLS_TLS_RSA_WITH_AES_128_GCM_SHA256, 0};
    mbedtls_ssl_config_init(&config);
    mbedtls_ssl_init(&ssl);
    CHECK(mbedtls_ssl_config_defaults(&config, role, MBEDTLS_SSL_TRANSPORT_STREAM,
                                      MBEDTLS_SSL_PRESET_DEFAULT) == 0);
    mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &rng);
    mbedtls_ssl_conf_ciphersuites(&config, suites);
  }
  void connect(Pipe& pipe) {
    CHECK(mbedtls_ssl_setup(&ssl, &config) == 0);
    mbedtls_ssl_set_bio(&ssl, &pipe, Pipe::send, Pipe::receive, nullptr);
  }
  bool handshake() {
    const int rc = mbedtls_ssl_handshake(&ssl);
    if (rc == 0) return true;
    if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) return false;
    std::fprintf(stderr, "FAIL TLS handshake (%d)\n", rc);
    std::exit(1);
  }
  ~Endpoint() {
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&config);
  }
};

void handshake(const Identity& id) {
  mbedtls_entropy_context entropy;
  mbedtls_ctr_drbg_context rng;
  mbedtls_x509_crt cert;
  mbedtls_pk_context key;
  mbedtls_entropy_init(&entropy);
  mbedtls_ctr_drbg_init(&rng);
  mbedtls_x509_crt_init(&cert);
  mbedtls_pk_init(&key);
  CHECK(mbedtls_ctr_drbg_seed(&rng, mbedtls_entropy_func, &entropy, nullptr, 0) == 0);
  CHECK(mbedtls_x509_crt_parse_der(&cert, id.cert, id.certLen) == 0);
  CHECK(mbedtls_pk_parse_key(&key, id.key, id.keyLen, nullptr, 0) == 0);
  CHECK(mbedtls_pk_check_pair(&cert.pk, &key) == 0);
  {
    Queue requests, replies;
    Pipe toServer{replies, requests}, toClient{requests, replies};
    Endpoint client(MBEDTLS_SSL_IS_CLIENT, rng), server(MBEDTLS_SSL_IS_SERVER, rng);
    CHECK(mbedtls_ssl_conf_own_cert(&server.config, &cert, &key) == 0);
    mbedtls_ssl_conf_ca_chain(&client.config, &cert, nullptr);
    mbedtls_ssl_conf_authmode(&client.config, MBEDTLS_SSL_VERIFY_REQUIRED);
    server.connect(toClient);
    client.connect(toServer);
    CHECK(mbedtls_ssl_set_hostname(&client.ssl, "ylgr.local") == 0);
    bool clientDone = false, serverDone = false;
    for (int i = 0; i < 32 && !(clientDone && serverDone); ++i) {
      if (!clientDone) clientDone = client.handshake();
      if (!serverDone) serverDone = server.handshake();
    }
    CHECK(clientDone && serverDone && mbedtls_ssl_get_verify_result(&client.ssl) == 0);
    const auto* peer = mbedtls_ssl_get_peer_cert(&client.ssl);
    CHECK(peer && peer->raw.len == id.certLen && std::memcmp(peer->raw.p, id.cert, id.certLen) == 0);
    const unsigned char request[] = "ping";
    unsigned char received[4];
    CHECK(mbedtls_ssl_write(&client.ssl, request, 4) == 4);
    CHECK(mbedtls_ssl_read(&server.ssl, received, sizeof(received)) == 4);
    CHECK(std::memcmp(received, request, sizeof(received)) == 0);
  }
  mbedtls_pk_free(&key);
  mbedtls_x509_crt_free(&cert);
  mbedtls_ctr_drbg_free(&rng);
  mbedtls_entropy_free(&entropy);
}
}  // namespace

int main() {
  Memory a, b;
  const auto first = firstBoot(a);
  const auto second = firstBoot(b);
  CHECK(std::memcmp(first.key, second.key, sizeof(first.key)) != 0);
  CHECK(std::memcmp(first.cert, second.cert, sizeof(first.cert)) != 0);
  Identity restored{};
  CHECK(provision(a, restored, unavailable, nullptr) == State::Ready);
  CHECK(a.reads == 3 && a.writes == 1 && std::memcmp(&restored, &first, sizeof(first)) == 0);
  checkFingerprint(restored);
  checkFingerprint(second);
  std::puts("PASS first boot, distinct identities, reboot without rewrite, SHA-256 fingerprints");
  handshake(restored);
  std::puts("PASS in-memory TLS 1.2 handshake, pinned certificate, hostname and application data");
  invalidRecords(first, second);
  failures(first);
  std::puts("PASS mismatched key, invalid records, short read, storage and entropy errors fail closed");
  std::puts("LIMIT Host Mbed TLS and memory storage only. No board, NVS or network.");
}
