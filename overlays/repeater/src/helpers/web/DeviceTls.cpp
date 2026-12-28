#include "DeviceTls.h"

#if (defined(YLGR_DEVICE_TLS) && YLGR_DEVICE_TLS) || defined(YLGR_TLS_HOST_TEST)
#include <string.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/pk.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/rsa.h>
#include <mbedtls/sha256.h>
#include <mbedtls/x509_crt.h>

namespace ylgr_tls {
namespace {
constexpr uint32_t kVersion = 0x594C4701;
static_assert(sizeof(Identity) == 2344, "Unexpected TLS record layout");

struct Writer {
  mbedtls_ctr_drbg_context random;
  mbedtls_pk_context key;
  mbedtls_mpi serial;
  mbedtls_x509write_cert crt;

  Writer() {
    mbedtls_ctr_drbg_init(&random);
    mbedtls_pk_init(&key);
    mbedtls_mpi_init(&serial);
    mbedtls_x509write_crt_init(&crt);
  }
  ~Writer() {
    mbedtls_x509write_crt_free(&crt);
    mbedtls_mpi_free(&serial);
    mbedtls_pk_free(&key);
    mbedtls_ctr_drbg_free(&random);
  }

  bool create(Identity& out, Entropy entropy, void* context) {
    const unsigned char personalization[] = "ylgr/web-panel/v1";
    if (!entropy || mbedtls_ctr_drbg_seed(&random, entropy, context, personalization,
                                           sizeof(personalization) - 1) != 0) return false;
    const auto* type = mbedtls_pk_info_from_type(MBEDTLS_PK_RSA);
    if (!type || mbedtls_pk_setup(&key, type) != 0) return false;
    if (mbedtls_rsa_gen_key(mbedtls_pk_rsa(key), mbedtls_ctr_drbg_random,
                            &random, 2048, 65537) != 0) return false;

    unsigned char number[16];
    if (mbedtls_ctr_drbg_random(&random, number, sizeof(number)) != 0) return false;
    number[0] = (number[0] & 0x7f) | 1;
    if (mbedtls_mpi_read_binary(&serial, number, sizeof(number)) != 0) return false;
    mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&crt, &key);
    mbedtls_x509write_crt_set_issuer_key(&crt, &key);
    // Initial setup must also work without Wi-Fi, NTP or an external RTC.
    if (mbedtls_x509write_crt_set_serial(&crt, &serial) != 0 ||
        mbedtls_x509write_crt_set_subject_name(&crt, "CN=ylgr.local") != 0 ||
        mbedtls_x509write_crt_set_issuer_name(&crt, "CN=ylgr.local") != 0 ||
        mbedtls_x509write_crt_set_validity(&crt, "20250101000000", "20491231235959") != 0 ||
        mbedtls_x509write_crt_set_basic_constraints(&crt, 0, -1) != 0 ||
        mbedtls_x509write_crt_set_key_usage(&crt, MBEDTLS_X509_KU_DIGITAL_SIGNATURE |
                                                  MBEDTLS_X509_KU_KEY_ENCIPHERMENT) != 0) return false;

    // Mbed TLS writes DER backwards from the end of each buffer.
    const int certLen = mbedtls_x509write_crt_der(&crt, out.cert, sizeof(out.cert),
                                                  mbedtls_ctr_drbg_random, &random);
    const int keyLen = mbedtls_pk_write_key_der(&key, out.key, sizeof(out.key));
    if (certLen <= 0 || keyLen <= 0) return false;
    out.version = kVersion;
    out.certLen = static_cast<uint16_t>(certLen);
    out.keyLen = static_cast<uint16_t>(keyLen);
    memmove(out.cert, out.cert + sizeof(out.cert) - certLen, certLen);
    memset(out.cert + certLen, 0, sizeof(out.cert) - certLen);
    memmove(out.key, out.key + sizeof(out.key) - keyLen, keyLen);
    mbedtls_platform_zeroize(out.key + keyLen, sizeof(out.key) - keyLen);
    return mbedtls_sha256_ret(reinterpret_cast<const uint8_t*>(&out),
                              offsetof(Identity, digest), out.digest, 0) == 0;
  }
};

bool intact(const Identity& id) {
  if (id.version != kVersion || !id.certLen || !id.keyLen ||
      id.certLen > sizeof(id.cert) || id.keyLen > sizeof(id.key)) return false;
  unsigned char digest[32];
  return mbedtls_sha256_ret(reinterpret_cast<const uint8_t*>(&id),
                            offsetof(Identity, digest), digest, 0) == 0 &&
         memcmp(id.digest, digest, sizeof(digest)) == 0;
}

State failed(Identity& id, State reason) {
  mbedtls_platform_zeroize(&id, sizeof(id));
  return reason;
}
}  // namespace

bool valid(const Identity& id) {
  if (!intact(id)) return false;
  mbedtls_x509_crt crt;
  mbedtls_pk_context key;
  mbedtls_x509_crt_init(&crt);
  mbedtls_pk_init(&key);
  const bool ok = mbedtls_x509_crt_parse_der(&crt, id.cert, id.certLen) == 0 &&
                  mbedtls_pk_parse_key(&key, id.key, id.keyLen, nullptr, 0) == 0 &&
                  mbedtls_pk_can_do(&key, MBEDTLS_PK_RSA) &&
                  mbedtls_pk_get_bitlen(&key) == 2048 &&
                  mbedtls_pk_check_pair(&crt.pk, &key) == 0;
  mbedtls_pk_free(&key);
  mbedtls_x509_crt_free(&crt);
  return ok;
}

bool fingerprint(const Identity& id, char* out, size_t capacity) {
  if (!out || !capacity) return false;
  out[0] = 0;
  unsigned char hash[32];
  if (capacity < 65 || !valid(id) || mbedtls_sha256_ret(id.cert, id.certLen, hash, 0) != 0)
    return false;
  constexpr char digits[] = "0123456789abcdef";
  for (size_t i = 0; i < sizeof(hash); ++i) {
    out[i * 2] = digits[hash[i] >> 4];
    out[i * 2 + 1] = digits[hash[i] & 15];
  }
  out[64] = 0;
  return true;
}

State provision(Storage& store, Identity& id, Entropy entropy, void* context) {
  mbedtls_platform_zeroize(&id, sizeof(id));
  const auto status = store.load(id);
  if (status == Read::Error) return failed(id, State::StorageError);
  if (status == Read::Present) {
    // Never quietly replace a previously trusted certificate on a read error.
    return valid(id) ? State::Ready : failed(id, State::Invalid);
  }

  {
    Writer writer;
    if (!writer.create(id, entropy, context)) return failed(id, State::CryptoError);
  }
  if (!valid(id)) return failed(id, State::CryptoError);
  unsigned char expected[sizeof(id.digest)];
  memcpy(expected, id.digest, sizeof(expected));
  if (!store.save(id)) return failed(id, State::StorageError);
  mbedtls_platform_zeroize(&id, sizeof(id));
  if (store.load(id) != Read::Present || !intact(id) ||
      memcmp(expected, id.digest, sizeof(expected)) != 0) return failed(id, State::StorageError);
  return State::Ready;
}
}  // namespace ylgr_tls
#endif
