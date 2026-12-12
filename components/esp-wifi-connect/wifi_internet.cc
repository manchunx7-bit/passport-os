#include "wifi_manager.h"
#include "wifi_configuration_ap.h"
#include "esp_http_client.h"
#include "freertos/task.h"

extern "C" void passport_internet_notice(bool captive) __attribute__((weak));

namespace {

InternetStatus probe_endpoint(const char *url) {
    esp_http_client_config_t config{};
    config.url = url;
    config.timeout_ms = 5000;
    config.disable_auto_redirect = true;
    config.buffer_size = 512;
    auto client = esp_http_client_init(&config);
    if (!client) return InternetStatus::Unconfirmed;

    auto result = InternetStatus::Unconfirmed;
    if (esp_http_client_open(client, 0) == ESP_OK && esp_http_client_fetch_headers(client) >= 0) {
        const int status = esp_http_client_get_status_code(client);
        char byte;
        result = wifi_http_status(status, status == 200 && esp_http_client_read(client, &byte, 1) > 0);
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return result;
}

InternetStatus probe_internet(const std::atomic<unsigned> &current, unsigned generation) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto result = InternetStatus::Unconfirmed;
        for (const char *url : {"http://www.qualcomm.cn/generate_204",
                                "http://connectivitycheck.gstatic.com/generate_204"}) {
            if (generation != current.load()) return InternetStatus::Unconfirmed;
            const auto state = probe_endpoint(url);
            if (state == InternetStatus::Online) return state;
            if (state == InternetStatus::CaptivePortal) result = state;
        }
        if (result == InternetStatus::CaptivePortal || attempt == 1) return result;
        // DHCP can finish before DNS is ready. Retry once on the same connection.
        if (generation == current.load()) vTaskDelay(pdMS_TO_TICKS(3000));
    }
    return InternetStatus::Unconfirmed;
}

}  // namespace

void WifiManager::InvalidateInternet() {
    std::lock_guard<std::mutex> lock(internet_mutex_);
    ++network_generation_;
    internet_status_ = InternetStatus::Offline;
}

void WifiManager::CheckInternet() {
    std::lock_guard<std::mutex> lock(internet_mutex_);
    ++network_generation_;
    internet_status_ = InternetStatus::Checking;
    if (internet_worker_) return;
    internet_worker_ = xTaskCreate(InternetWorker, "internet", 4096, this, 2, nullptr) == pdPASS;
    if (!internet_worker_) internet_status_ = InternetStatus::Unconfirmed;
}

void WifiManager::InternetWorker(void *arg) {
    auto *self = static_cast<WifiManager *>(arg);
    for (;;) {
        unsigned generation;
        {
            std::lock_guard<std::mutex> lock(self->internet_mutex_);
            if (self->internet_status_ != InternetStatus::Checking) {
                self->internet_worker_ = false;
                break;
            }
            generation = self->network_generation_.load();
        }
        const auto result = probe_internet(self->network_generation_, generation);
        {
            std::lock_guard<std::mutex> lock(self->internet_mutex_);
            if (generation != self->network_generation_) continue;
            // A blocked probe is diagnostic only. Keep the LAN and saved SSIDs usable.
            self->internet_status_ = result;
        }
        if (result != InternetStatus::Online && passport_internet_notice)
            passport_internet_notice(result == InternetStatus::CaptivePortal);
    }
    vTaskDelete(nullptr);
}

void WifiManager::SetPreferredSsid(std::function<std::string()> provider) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (station_) station_->SetPreferredSsid(std::move(provider));
}

int WifiManager::LastConfigDisconnectReason() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_ap_ ? config_ap_->LastDisconnectReason() : 0;
}

