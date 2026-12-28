#include "DeviceTls.h"

#if defined(ESP_PLATFORM) && defined(YLGR_DEVICE_TLS) && YLGR_DEVICE_TLS
#include <atomic>
#include <string.h>
#include <bootloader_random.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mbedtls/platform_util.h>
#include <nvs.h>

namespace ylgr_tls {
namespace {
constexpr char kNamespace[] = "ylgr_https";
constexpr char kRecord[] = "identity";
Identity identity{};
std::atomic<State> result{State::Pending};

class NvsStore final : public Storage {
public:
  Read load(Identity& id) override {
    nvs_handle_t handle;
    esp_err_t rc = nvs_open(kNamespace, NVS_READONLY, &handle);
    if (rc == ESP_ERR_NVS_NOT_FOUND) return Read::Missing;
    if (rc != ESP_OK) return Read::Error;
    size_t size = sizeof(id);
    rc = nvs_get_blob(handle, kRecord, &id, &size);
    nvs_close(handle);
    if (rc == ESP_ERR_NVS_NOT_FOUND) return Read::Missing;
    return rc == ESP_OK && size == sizeof(id) ? Read::Present : Read::Error;
  }

  bool save(const Identity& id) override {
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
    const bool saved = nvs_set_blob(handle, kRecord, &id, sizeof(id)) == ESP_OK &&
                       nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return saved;
  }
};

// Seed the library DRBG from hardware noise before setup initializes the ADC
// or Wi-Fi. The worker must not enable an entropy peripheral during normal RX.
struct BootSeed {
  unsigned char data[96];
  size_t used;
} seed{};

int consumeSeed(void* context, unsigned char* dest, size_t count) {
  BootSeed& source = *static_cast<BootSeed*>(context);
  if (count > sizeof(source.data) - source.used) return -1;
  memcpy(dest, source.data + source.used, count);
  mbedtls_platform_zeroize(source.data + source.used, count);
  source.used += count;
  return 0;
}

void worker(void*) {
  NvsStore store;
  const State status = provision(store, identity, consumeSeed, &seed);
  mbedtls_platform_zeroize(&seed, sizeof(seed));
  // Once Ready, both buffers stay immutable for the life of the web server,
  // including panel restarts after Wi-Fi loss.
  result.store(status, std::memory_order_release);
  vTaskDelete(nullptr);
}
}  // namespace

void begin() {
  // Called exactly once, from setup(). Stay at idle priority so the watchdog
  // and the radio loop can run during variable-duration RSA generation.
  bootloader_random_enable();
  esp_fill_random(seed.data, sizeof(seed.data));
  bootloader_random_disable();
  if (xTaskCreatePinnedToCore(worker, "ylgr_tls", 16384, nullptr, tskIDLE_PRIORITY,
                              nullptr, 0) != pdPASS) {
    mbedtls_platform_zeroize(&seed, sizeof(seed));
    result.store(State::CryptoError, std::memory_order_release);
  }
}

State state() { return result.load(std::memory_order_acquire); }
const Identity* active() { return state() == State::Ready ? &identity : nullptr; }
}  // namespace ylgr_tls
#endif
