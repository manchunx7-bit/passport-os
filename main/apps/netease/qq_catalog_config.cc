#include "qq_catalog_config.h"

#include <atomic>
#include <cstdint>
#include "nvs.h"

namespace netease {
namespace {
constexpr char kNamespace[] = "music_catalog";
constexpr char kLastAppKey[] = "last_app";  // u8: 1 = QQ Music, otherwise NetEase
std::atomic<bool> last_qq{false};
}  // namespace

void init_qq_catalog_config() {
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK) return;
    uint8_t app = 0;
    if (nvs_get_u8(handle, kLastAppKey, &app) == ESP_OK) last_qq.store(app == 1);
    nvs_close(handle);
}

bool qq_music_last_used() { return last_qq.load(); }

void remember_music_app(bool qq) {
    if (last_qq.exchange(qq) == qq) return;
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return;
    if (nvs_set_u8(handle, kLastAppKey, qq ? 1 : 0) == ESP_OK) nvs_commit(handle);
    nvs_close(handle);
}

}  // namespace netease
