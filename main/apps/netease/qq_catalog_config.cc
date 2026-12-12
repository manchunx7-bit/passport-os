#include "qq_catalog_config.h"

#include <atomic>
#include <cstring>
#include <cstddef>
#include <cstdint>
#include "freertos/FreeRTOS.h"
#include "nvs.h"

namespace netease {
namespace {
struct CatalogConfig {
    QqCatalogEndpoint endpoint;
    uint8_t slot;
    uint8_t version;
};
constexpr char kNamespace[] = "music_catalog";
constexpr char kKey[] = "endpoint_v1";
CatalogConfig current{};
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
constexpr char kLastAppKey[] = "last_app";  // u8: 1 = QQ Music, otherwise NetEase
std::atomic<bool> last_qq{false};

void set_current(const CatalogConfig &value) {
    portENTER_CRITICAL(&lock);
    current = value;
    portEXIT_CRITICAL(&lock);
}
}  // namespace

void init_qq_catalog_config() {
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK) return;
    CatalogConfig saved{};
    size_t size = sizeof(saved);
    const auto result = nvs_get_blob(handle, kKey, &saved, &size);
    uint8_t app = 0;
    if (nvs_get_u8(handle, kLastAppKey, &app) == ESP_OK) last_qq.store(app == 1);
    nvs_close(handle);
    if (size == offsetof(CatalogConfig, version)) saved.version = 1;
    if (result == ESP_OK && (size == sizeof(saved) || size == offsetof(CatalogConfig, version)) &&
        (saved.version == 1 || saved.version == 2) && saved.endpoint.host[0] &&
        !saved.endpoint.host[15] && strnlen(saved.endpoint.token, 33) == 32) set_current(saved);
}

bool qq_catalog_enabled() {
    portENTER_CRITICAL(&lock);
    const bool enabled = current.endpoint.host[0] != 0;
    portEXIT_CRITICAL(&lock);
    return enabled;
}

bool qq_catalog_endpoint(QqCatalogEndpoint &out, unsigned &version) {
    portENTER_CRITICAL(&lock);
    out = current.endpoint;
    version = current.version;
    portEXIT_CRITICAL(&lock);
    return out.host[0] != 0;
}

bool save_qq_catalog(const QqCatalogEndpoint *endpoint, int slot, unsigned version) {
    CatalogConfig next{};
    if (endpoint) {
        next.endpoint = *endpoint;
        next.slot = static_cast<uint8_t>(slot);
        next.version = static_cast<uint8_t>(version);
    }
    portENTER_CRITICAL(&lock);
    const bool unchanged = std::memcmp(&next, &current, sizeof(next)) == 0;
    portEXIT_CRITICAL(&lock);
    if (unchanged) return true;
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
    auto result = endpoint ? nvs_set_blob(handle, kKey, &next, sizeof(next)) : nvs_erase_key(handle, kKey);
    if (result == ESP_ERR_NVS_NOT_FOUND && !endpoint) result = ESP_OK;
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    if (result != ESP_OK) return false;
    set_current(next);
    return true;
}

bool qq_music_last_used() { return last_qq.load(); }

void remember_music_app(bool qq) {
    if (last_qq.exchange(qq) == qq) return;
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return;
    if (nvs_set_u8(handle, kLastAppKey, qq ? 1 : 0) == ESP_OK) nvs_commit(handle);
    nvs_close(handle);
}

void forget_qq_catalog(int slot) {
    portENTER_CRITICAL(&lock);
    const bool owned = current.endpoint.host[0] && current.slot == slot;
    portEXIT_CRITICAL(&lock);
    if (owned) save_qq_catalog(nullptr, 0);
}
}  // namespace netease
