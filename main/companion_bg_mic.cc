#include "companion_voice_auth.h"
#include "companion_bg_mic.h"

#include "apps/reminders/reminder_service.h"
#include "apps/voice/audio_streamer.h"
#include "apps/voice/udp_audio.h"
#include "boot_chime.h"
#include "bsp_audio.h"
#include "bsp_display.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "launcher/app_registry.h"
#include "launcher/system_overlay.h"
#include "lwip/sockets.h"
#include "wifi_manager.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace {

constexpr const char *TAG = "bg_mic";
constexpr size_t kAdpcmBlockMax = 804;
constexpr size_t kTxBufBytes = 3 + kAdpcmBlockMax + VOICE_AUTH_TRAILER;  // [0x01][seq][0x80] + 804B
constexpr int64_t kPcRecentWindowMs = 20000;
constexpr int64_t kHwPttCapMs = 180000;

std::atomic<bool> s_active{false};
std::atomic<bool> s_hw_ptt{false};
int s_sock = -1;
struct sockaddr_in s_peer{};
uint8_t *s_tx_buf = nullptr;
uint8_t s_seq = 0;
int64_t s_deadline_ms = 0;
uint32_t s_last_pc_ip = 0;
int64_t s_last_pc_ms = 0;
bool s_pc_fast_ps = false;

void restore_idle_ps(void) {
    if (!bg_mic_allowed_app(app_registry_get_active())) return;
    const bool keep_fast = bg_mic_pc_recent() && WifiManager::GetInstance().IsConnected();
    s_pc_fast_ps = keep_fast;
    WifiManager::GetInstance().SetPowerSaveLevel(
        keep_fast ? WifiPowerSaveLevel::BALANCED : WifiPowerSaveLevel::LOW_POWER);
}

int64_t now_ms() {
    return esp_timer_get_time() / 1000;
}

void send_voice_event(const char *json_line) {
    if (s_sock < 0 || !json_line) return;
    const size_t len = std::strlen(json_line);
    uint8_t pkt[128 + VOICE_AUTH_TRAILER];
    if (len == 0 || 1 + len + VOICE_AUTH_TRAILER > sizeof(pkt)) return;
    pkt[0] = VOICE_UDP_T_EVENT;
    std::memcpy(pkt + 1, json_line, len);
    const size_t wire = voice_auth_seal(s_peer.sin_addr.s_addr, now_ms(), pkt, 1 + len, sizeof(pkt));
    if (!wire) return;
    lwip_sendto(s_sock, pkt, wire, 0,
                reinterpret_cast<const struct sockaddr *>(&s_peer), sizeof(s_peer));
}

int bg_mic_send_audio(const uint8_t *frame, size_t len) {
    if (s_sock < 0 || !s_tx_buf || !frame || len == 0 || len > kAdpcmBlockMax) {
        return -1;
    }
    s_tx_buf[0] = VOICE_UDP_T_AUDIO;
    s_tx_buf[1] = s_seq++;
    s_tx_buf[2] = 0x80;
    std::memcpy(s_tx_buf + 3, frame, len);
    // The Wi-Fi TX queue (8 dynamic buffers) fills while the radio dozes in
    // power save; lwIP then fails fast with ENOMEM. Measured 2-5% of blocks
    // lost that way, each 100 ms of speech. Back off briefly and retry: the
    // capture ring holds 200 ms, so <=14 ms here never stalls recording.
    const size_t wire = voice_auth_seal(s_peer.sin_addr.s_addr, now_ms(), s_tx_buf, 3 + len, kTxBufBytes);
    if (!wire) return -1;
    static const uint8_t kBackoffMs[] = {2, 4, 8};
    for (size_t attempt = 0;; ++attempt) {
        const ssize_t sent = lwip_sendto(
            s_sock, s_tx_buf, wire, 0,
            reinterpret_cast<const struct sockaddr *>(&s_peer), sizeof(s_peer));
        if (sent == static_cast<ssize_t>(wire)) return 0;
        const int err = errno;
        if (attempt >= sizeof(kBackoffMs) || (err != ENOMEM && err != ENOBUFS && err != EAGAIN)) {
            return -1;  // audio_streamer counts and rate-limits the warning
        }
        vTaskDelay(pdMS_TO_TICKS(kBackoffMs[attempt]));
    }
}

// Set when the streamer workers did not stop in time: they may still be inside
// bg_mic_send_audio() (TX buffer + socket) or a codec read, so those resources
// stay alive until a later retry confirms the workers are gone.
bool s_transport_stuck = false;
// Privacy badge state that could not be drawn yet (LVGL busy); retried each tick
// so the mic is never live without the red badge, nor the badge stuck after stop.
bool s_badge_pending = false;
bool s_badge_want = false;
bool s_badge_hw = false;

void set_mic_badge(bool active, bool hw_ptt) {
    s_badge_want = active;
    s_badge_hw = hw_ptt;
    s_badge_pending = !system_overlay_mic_badge(active, hw_ptt);
}
int64_t s_stuck_retry_ms = 0;
constexpr int64_t kStuckRetryMs = 10000;

void finish_transport_release(void) {
    audio_streamer_release_audio();
    if (s_sock >= 0) {
        lwip_close(s_sock);
        s_sock = -1;
    }
    std::free(s_tx_buf);
    s_tx_buf = nullptr;
}

void cleanup_transport_locked(void) {
    if (!audio_streamer_deinit()) {
        s_transport_stuck = true;
        s_stuck_retry_ms = now_ms() + kStuckRetryMs;
        ESP_LOGE(TAG, "Streamer stop timed out; keeping socket/TX buffer until workers exit");
        return;
    }
    finish_transport_release();
}

void retry_stuck_transport(void) {
    if (!s_transport_stuck || now_ms() < s_stuck_retry_ms) return;
    if (!audio_streamer_deinit()) {
        s_stuck_retry_ms = now_ms() + kStuckRetryMs;
        return;
    }
    s_transport_stuck = false;
    finish_transport_release();
    ESP_LOGW(TAG, "Deferred transport released (free=%u)", (unsigned)esp_get_free_heap_size());
}

const char *bg_mic_start_common(uint32_t ipv4_net_order, uint16_t udp_port,
                                uint32_t ttl_ms, bool wake_screen, bool hw_ptt) {
    if (!WifiManager::GetInstance().IsConnected()) {
        return "wifi_down";
    }
    if (ipv4_net_order == 0) {
        return "no_peer";
    }

    const int64_t t_now = now_ms();
    if (!voice_auth_active(ipv4_net_order, t_now)) return "voice_pairing_required";
    const int64_t lease_ms = hw_ptt
        ? kHwPttCapMs
        : static_cast<int64_t>(std::clamp<uint32_t>(ttl_ms, 1500, 15000));
    const uint16_t port = udp_port ? udp_port : VOICE_UDP_PORT;

    if (s_active.load()) {
        if (!hw_ptt && !s_hw_ptt.load()) {
            if (s_peer.sin_addr.s_addr != ipv4_net_order || s_peer.sin_port != htons(port)) return "busy";
            s_deadline_ms = t_now + lease_ms;
            app_registry_keep_awake();
            return nullptr;
        }
        if (s_hw_ptt.load()) {
            app_registry_keep_awake();
            return nullptr;
        }
        // Promote active PC lease into hardware PTT session.
        s_hw_ptt.store(true);
        s_deadline_ms = t_now + kHwPttCapMs;
        send_voice_event("{\"type\":\"voice.start\",\"audio\":\"ima_adpcm\",\"inject\":true,\"source\":\"hw_ptt\"}\n");
        set_mic_badge(true, true);
        app_registry_keep_awake();
        return nullptr;
    }

    const passport_app_id_t active_app = app_registry_get_active();
    if (s_transport_stuck || !bg_mic_allowed_app(active_app) || app_registry_switch_pending() ||
        reminders::alarm_active() || boot_chime_busy()) {
        return "audio_busy";
    }
    if (esp_get_free_heap_size() < 36864 ||
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < 12288) {
        return "low_heap";
    }

    uint8_t *tx = static_cast<uint8_t *>(std::malloc(kTxBufBytes));
    int sock = lwip_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (!tx || sock < 0) {
        if (sock >= 0) lwip_close(sock);
        std::free(tx);
        return "init_failed";
    }

    s_tx_buf = tx;
    s_sock = sock;
    std::memset(&s_peer, 0, sizeof(s_peer));
    s_peer.sin_family = AF_INET;
    s_peer.sin_addr.s_addr = ipv4_net_order;
    s_peer.sin_port = htons(port);
    s_seq = 0;

    if (!s_pc_fast_ps) {
        WifiManager::GetInstance().SetPowerSaveLevel(WifiPowerSaveLevel::BALANCED);
        s_pc_fast_ps = true;
    }

    if (audio_streamer_init() != ESP_OK) {
        cleanup_transport_locked();
        restore_idle_ps();
        return "init_failed";
    }

    audio_streamer_set_sender(bg_mic_send_audio);
    audio_streamer_set_compressed(true);
    if (bsp_audio_init_capture() != ESP_OK ||
        bsp_audio_set_format(16000, 16, 1) != ESP_OK ||
        audio_streamer_start() != ESP_OK) {
        audio_streamer_cancel();
        cleanup_transport_locked();
        restore_idle_ps();
        return "init_failed";
    }

    s_deadline_ms = t_now + lease_ms;
    s_hw_ptt.store(hw_ptt);
    s_active.store(true);

    send_voice_event(hw_ptt
        ? "{\"type\":\"voice.start\",\"audio\":\"ima_adpcm\",\"inject\":true,\"source\":\"hw_ptt\"}\n"
        : "{\"type\":\"voice.start\",\"audio\":\"ima_adpcm\",\"inject\":false,\"source\":\"bg_mic\"}\n");
    if (wake_screen && bsp_lvgl_lock(100)) {
        app_registry_wake_for_notice();
        bsp_lvgl_unlock();
    }
    set_mic_badge(true, hw_ptt);
    app_registry_keep_awake();
    ESP_LOGI(TAG, "Background mic started (hw_ptt=%d, ttl_ms=%lld, free=%u)",
             hw_ptt ? 1 : 0, (long long)lease_ms, (unsigned)esp_get_free_heap_size());
    return nullptr;
}

}  // namespace

extern "C" {

bool bg_mic_allowed_app(passport_app_id_t id) {
    switch (id) {
        case APP_ID_HOME:
        case APP_ID_LAUNCHER:
        case APP_ID_SETTINGS:
        case APP_ID_STOPWATCH:
        case APP_ID_POMODORO:
        case APP_ID_REMINDERS:
        case APP_ID_LISTS:
        case APP_ID_TETRIS:
            return true;
        default:
            return false;
    }
}

bool bg_mic_active(void) {
    return s_active.load();
}

bool bg_mic_is_hw_ptt(void) {
    return s_active.load() && s_hw_ptt.load();
}

void bg_mic_note_pc_peer(uint32_t ipv4_net_order) {
    if (ipv4_net_order != 0 && voice_auth_active(ipv4_net_order, now_ms())) {
        s_last_pc_ip = ipv4_net_order;
        s_last_pc_ms = now_ms();
        if (!s_active.load() && !s_pc_fast_ps &&
            bg_mic_allowed_app(app_registry_get_active()) &&
            WifiManager::GetInstance().IsConnected()) {
            WifiManager::GetInstance().SetPowerSaveLevel(WifiPowerSaveLevel::BALANCED);
            s_pc_fast_ps = true;
        }
    }
}

bool bg_mic_pc_recent(void) {
    return s_last_pc_ip != 0 && (now_ms() - s_last_pc_ms) < kPcRecentWindowMs;
}

const char *bg_mic_start_pc(uint32_t ipv4_net_order, uint16_t udp_port,
                            uint32_t ttl_ms, bool wake_screen) {
    bg_mic_note_pc_peer(ipv4_net_order);
    return bg_mic_start_common(ipv4_net_order, udp_port, ttl_ms, wake_screen, false);
}

bool bg_mic_start_hw_ptt(void) {
    if (!bg_mic_pc_recent()) return false;
    return bg_mic_start_common(s_last_pc_ip, VOICE_UDP_PORT,
                               static_cast<uint32_t>(kHwPttCapMs), false, true) == nullptr;
}

void bg_mic_stop(bool drain) {
    if (!s_active.exchange(false)) return;
    s_hw_ptt.store(false);
    set_mic_badge(false, false);

    if (drain) {
        audio_streamer_stop();
        audio_streamer_drain(300);
    } else {
        audio_streamer_cancel();
    }
    send_voice_event("{\"type\":\"voice.end\"}\n");
    cleanup_transport_locked();

    restore_idle_ps();
    ESP_LOGI(TAG, "Background mic stopped (drain=%d, free=%u)",
             drain ? 1 : 0, (unsigned)esp_get_free_heap_size());
}

void bg_mic_tick(void) {
    if (s_badge_pending) s_badge_pending = !system_overlay_mic_badge(s_badge_want, s_badge_hw);
    if (!s_active.load()) {
        retry_stuck_transport();
        const bool connected = WifiManager::GetInstance().IsConnected();
        const bool allowed = bg_mic_allowed_app(app_registry_get_active());
        const bool want_fast = bg_mic_pc_recent() && allowed && connected;
        if (want_fast && !s_pc_fast_ps) {
            WifiManager::GetInstance().SetPowerSaveLevel(WifiPowerSaveLevel::BALANCED);
            s_pc_fast_ps = true;
        } else if (!want_fast && s_pc_fast_ps) {
            s_pc_fast_ps = false;
            if (allowed && connected) {
                WifiManager::GetInstance().SetPowerSaveLevel(WifiPowerSaveLevel::LOW_POWER);
            }
        }
        return;
    }
    app_registry_keep_awake();
    if (now_ms() >= s_deadline_ms || !voice_auth_active(s_peer.sin_addr.s_addr, now_ms()) ||
        !WifiManager::GetInstance().IsConnected() ||
        reminders::alarm_active() ||
        !bg_mic_allowed_app(app_registry_get_active())) {
        bg_mic_stop(false);
    }
}

}  // extern "C"
