#include "companion_api.h"

#include "companion_auth.h"
#include "companion_bg_mic.h"
#include "apps/app_base.h"
#include "apps/home/home_portrait.h"
#include "apps/home/home_profile.h"
#include "apps/lists/list_service.h"
#include "apps/netease/qq_catalog_config.h"
#include "apps/pomodoro/app_pomodoro.h"
#include "apps/reminders/reminder_core.h"
#include "apps/reminders/reminder_service.h"
#include "apps/voice/time_sync.h"
#include "bsp_audio_workspace.h"
#include "bsp_battery.h"
#include "bsp_display.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "launcher/app_registry.h"
#include "launcher/settings.h"
#include "launcher/system_overlay.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "passport_muse.h"
#include "ui/ui_capture.h"
#include "wifi_manager.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cJSON.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <new>
#include "app_locale.h"

namespace {

constexpr const char *TAG = "companion_api";
constexpr size_t kRxBufCap = 1536;
constexpr size_t kAvatarHeaderBytes = 10;
constexpr uint8_t kAvatarMagic = 0xA1;
constexpr uint8_t kScreenMagic = 0xA2;
constexpr uint8_t kAvatarPullMagic = 0xA3;
constexpr uint8_t kAvatarFlagFirst = 0x01;
constexpr uint8_t kAvatarFlagLast = 0x02;
constexpr int kMaxPacketsPerPoll = 4;

int s_sock = -1;
std::mutex s_socket_lifetime;
bool s_avatar_active = false;
uint16_t s_avatar_next_seq = 0;
size_t s_avatar_total = 0;

uint16_t read_le16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_le32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void close_socket(void) {
    if (s_sock >= 0) {
        std::lock_guard<std::mutex> guard(s_socket_lifetime);
        lwip_close(s_sock);
        s_sock = -1;
    }
    if (s_avatar_active) {
        home_profile_abort_avatar_upload();
        s_avatar_active = false;
        s_avatar_next_seq = 0;
        s_avatar_total = 0;
    }
}

bool ensure_socket(void) {
    if (s_sock >= 0) return true;
    int fd = lwip_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (fd < 0) return false;

    int opt = 1;
    lwip_setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    int flags = lwip_fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        lwip_fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(COMPANION_UDP_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (lwip_bind(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
        ESP_LOGW(TAG, "UDP bind %d failed: errno=%d", COMPANION_UDP_PORT, errno);
        lwip_close(fd);
        return false;
    }
    {
        std::lock_guard<std::mutex> guard(s_socket_lifetime);
        s_sock = fd;
    }
    ESP_LOGI(TAG, "Companion UDP API ready on port %d", COMPANION_UDP_PORT);
    return true;
}

void send_json_reply(const struct sockaddr_in &peer, socklen_t peer_len, cJSON *obj) {
    if (!obj || s_sock < 0) {
        cJSON_Delete(obj);
        return;
    }
    char *txt = cJSON_PrintUnformatted(obj);
    cJSON_Delete(obj);
    if (!txt) return;
    lwip_sendto(s_sock, txt, std::strlen(txt), 0,
                reinterpret_cast<const struct sockaddr *>(&peer), peer_len);
    cJSON_free(txt);
}

cJSON *make_reply_base(const cJSON *id_item, bool ok, const char *err_msg = nullptr) {
    cJSON *out = cJSON_CreateObject();
    if (!out) return nullptr;
    if (id_item && cJSON_IsNumber(id_item)) {
        cJSON_AddNumberToObject(out, "id", id_item->valuedouble);
    }
    cJSON_AddBoolToObject(out, "ok", ok);
    if (!ok && err_msg) {
        cJSON_AddStringToObject(out, "error", err_msg);
    }
    return out;
}

void add_utf8_truncated(cJSON *obj, const char *key, const char *text, size_t max_bytes) {
    if (!text) {
        cJSON_AddStringToObject(obj, key, "");
        return;
    }
    size_t len = std::strlen(text);
    if (len <= max_bytes) {
        cJSON_AddStringToObject(obj, key, text);
        return;
    }
    size_t cut = max_bytes;
    while (cut > 0 && (static_cast<uint8_t>(text[cut]) & 0xC0) == 0x80) {
        --cut;
    }
    std::unique_ptr<char[]> tmp(new (std::nothrow) char[cut + 1]);
    if (!tmp) {
        cJSON_AddStringToObject(obj, key, "");
        return;
    }
    std::memcpy(tmp.get(), text, cut);
    tmp[cut] = '\0';
    cJSON_AddStringToObject(obj, key, tmp.get());
}

void to_hex(const uint8_t *src, size_t n, char *dst) {
    static const char kDigits[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        dst[2 * i] = kDigits[src[i] >> 4];
        dst[2 * i + 1] = kDigits[src[i] & 0x0F];
    }
    dst[2 * n] = '\0';
}

int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool from_hex(const cJSON *item, uint8_t *dst, size_t n) {
    if (!cJSON_IsString(item) || std::strlen(item->valuestring) != 2 * n) return false;
    const char *h = item->valuestring;
    for (size_t i = 0; i < n; ++i) {
        const int hi = hex_nibble(h[2 * i]);
        const int lo = hex_nibble(h[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        dst[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

void add_hex(cJSON *obj, const char *key, const uint8_t *src, size_t n) {
    char buf[2 * 32 + 1];
    if (n > 32) return;
    to_hex(src, n, buf);
    cJSON_AddStringToObject(obj, key, buf);
}

void add_auth_identity(cJSON *rep) {
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    add_hex(rep, "did", mac, sizeof(mac));
    add_hex(rep, "dn", companion_auth::boot_nonce(), companion_auth::kNonceBytes);
    cJSON_AddNumberToObject(rep, "auth", 1);
}

int64_t now_ms() {
    return esp_timer_get_time() / 1000;
}

void handle_avatar_chunk(const uint8_t *buf, size_t len,
                         const struct sockaddr_in &peer, socklen_t peer_len) {
    cJSON *rep = cJSON_CreateObject();
    if (!rep) return;

    if (len < kAvatarHeaderBytes) {
        cJSON_AddBoolToObject(rep, "ok", false);
        cJSON_AddStringToObject(rep, "error", "short_header");
        send_json_reply(peer, peer_len, rep);
        return;
    }

    const uint8_t flags = buf[1];
    const uint16_t seq = read_le16(buf + 2);
    const size_t total = read_le32(buf + 4);
    const uint16_t pay_len = read_le16(buf + 8);
    const bool first = (flags & kAvatarFlagFirst) != 0;
    const bool last = (flags & kAvatarFlagLast) != 0;

    if (kAvatarHeaderBytes + pay_len > len || pay_len == 0 || pay_len > 1024 ||
        !home_portrait_upload_size(total)) {
        cJSON_AddBoolToObject(rep, "ok", false);
        cJSON_AddStringToObject(rep, "error", "invalid_chunk");
        send_json_reply(peer, peer_len, rep);
        return;
    }

    if (first) {
        if (s_avatar_active) home_profile_abort_avatar_upload();
        s_avatar_active = true;
        s_avatar_next_seq = 0;
        s_avatar_total = total;
    } else if (s_avatar_active && seq + 1 == s_avatar_next_seq && total == s_avatar_total) {
        // Idempotent ACK on duplicate UDP retry.
        cJSON_AddBoolToObject(rep, "ok", true);
        cJSON_AddNumberToObject(rep, "avatar_seq", seq);
        cJSON_AddBoolToObject(rep, "done", false);
        send_json_reply(peer, peer_len, rep);
        return;
    } else if (!s_avatar_active || seq != s_avatar_next_seq || total != s_avatar_total) {
        cJSON_AddBoolToObject(rep, "ok", false);
        cJSON_AddStringToObject(rep, "error", "seq_mismatch");
        send_json_reply(peer, peer_len, rep);
        return;
    }

    const esp_err_t err = home_profile_write_avatar_chunk(
        buf + kAvatarHeaderBytes, pay_len, first, last, total);
    if (err != ESP_OK) {
        home_profile_abort_avatar_upload();
        s_avatar_active = false;
        s_avatar_next_seq = 0;
        cJSON_AddBoolToObject(rep, "ok", false);
        cJSON_AddStringToObject(rep, "error", "storage_write");
        send_json_reply(peer, peer_len, rep);
        return;
    }

    s_avatar_next_seq = static_cast<uint16_t>(seq + 1);
    if (last) {
        s_avatar_active = false;
        s_avatar_next_seq = 0;
        s_avatar_total = 0;
    }
    cJSON_AddBoolToObject(rep, "ok", true);
    cJSON_AddNumberToObject(rep, "avatar_seq", seq);
    cJSON_AddBoolToObject(rep, "done", last);
    send_json_reply(peer, peer_len, rep);
}

void maybe_sync_epoch(const cJSON *root) {
    const cJSON *epoch = cJSON_GetObjectItemCaseSensitive(root, "epoch");
    if (cJSON_IsNumber(epoch) && !reminders::clock_ready()) {
        const int64_t val = static_cast<int64_t>(epoch->valuedouble);
        if (val >= 1700000000LL && val < 4102444800LL) {
            time_sync_set_epoch(val);
        }
    }
}

// Unsigned discover: just enough for the PC to find the device and pair.
void handle_public_discover(const cJSON *root, const cJSON *id_item,
                            const struct sockaddr_in &peer, socklen_t peer_len) {
    cJSON *rep = make_reply_base(id_item, true);
    if (!rep) return;
    cJSON_AddStringToObject(rep, "fw", esp_app_get_description()->version);
    cJSON_AddStringToObject(rep, "fw_locale", PASSPORT_LOCALE_CODE);
    cJSON_AddStringToObject(rep, "ip", WifiManager::GetInstance().GetIpAddress().c_str());
    add_auth_identity(rep);
    uint8_t cid[companion_auth::kCidBytes];
    if (from_hex(cJSON_GetObjectItemCaseSensitive(root, "cid"), cid, sizeof(cid))) {
        cJSON_AddBoolToObject(rep, "known", companion_auth::is_known(cid));
    }
    cJSON_AddBoolToObject(rep, "pairing", companion_auth::pair_pending(now_ms()));
    send_json_reply(peer, peer_len, rep);
}

void handle_status_or_discover(const cJSON *root, const cJSON *id_item,
                               const struct sockaddr_in &peer, socklen_t peer_len, int slot) {
    maybe_sync_epoch(root);
    cJSON *rep = make_reply_base(id_item, true);
    if (!rep) return;

    uint8_t challenge[16], salt[16];
    if (from_hex(cJSON_GetObjectItemCaseSensitive(root, "voice_challenge"), challenge, sizeof(challenge)) &&
        companion_auth::voice_lease(slot, peer.sin_addr.s_addr, now_ms(), challenge, salt)) {
        add_hex(rep, "voice_salt", salt, sizeof(salt));
        // Older companions do not send a preference and expect fast hotkey response.
        const cJSON *realtime = cJSON_GetObjectItemCaseSensitive(root, "voice_realtime");
        bg_mic_note_voice_ready(peer.sin_addr.s_addr, !cJSON_IsFalse(realtime));
    }
    auto &wifi = WifiManager::GetInstance();
    cJSON_AddStringToObject(rep, "fw", esp_app_get_description()->version);
    cJSON_AddStringToObject(rep, "fw_locale", PASSPORT_LOCALE_CODE);
    add_auth_identity(rep);
    cJSON_AddBoolToObject(rep, "known", true);
    cJSON_AddBoolToObject(rep, "qq_music", true);
    cJSON_AddBoolToObject(rep, "qq_seven", true);
    cJSON_AddBoolToObject(rep, "qq_scan", true);
    cJSON_AddBoolToObject(rep, "qq_direct", true);
    cJSON_AddBoolToObject(rep, "qq_selected", app_registry_get_active() == APP_ID_QQ_MUSIC);
    cJSON_AddStringToObject(rep, "ip", wifi.GetIpAddress().c_str());
    cJSON_AddStringToObject(rep, "ssid", wifi.GetSsid().c_str());
    cJSON_AddNumberToObject(rep, "rssi", wifi.GetRssi());
    cJSON_AddNumberToObject(rep, "battery", bsp_battery_soc());
    cJSON_AddNumberToObject(rep, "battery_mv", bsp_battery_mv());
    cJSON_AddNumberToObject(rep, "free_heap", static_cast<double>(esp_get_free_heap_size()));
    cJSON_AddNumberToObject(rep, "largest_heap",
                            static_cast<double>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
    // Only this task handles status. A diagnostic caller can request a fresh scan.
    static int64_t heap_checked_ms = -1;
    static bool heap_ok = false;
    const int64_t now = now_ms();
    if (heap_checked_ms < 0 || now - heap_checked_ms >= 30000 ||
        cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "heap_check"))) {
        heap_ok = heap_caps_check_integrity_all(false);
        heap_checked_ms = now;
    }
    cJSON_AddBoolToObject(rep, "heap_ok", heap_ok);
    cJSON_AddNumberToObject(rep, "heap_check_age_ms", static_cast<double>(now - heap_checked_ms));
    cJSON_AddNumberToObject(rep, "volume", settings_get_volume());
    cJSON_AddNumberToObject(rep, "brightness", settings_get_brightness());
    cJSON_AddNumberToObject(rep, "theme", static_cast<int>(settings_get_theme()));
    cJSON_AddNumberToObject(rep, "timeout", settings_get_timeout());
    cJSON_AddBoolToObject(rep, "key_sound", settings_get_key_sound());
    cJSON_AddBoolToObject(rep, "voice_tap", settings_get_voice_tap());
    cJSON_AddNumberToObject(rep, "app", static_cast<int>(app_registry_get_active()));
    cJSON_AddBoolToObject(rep, "screen_on", app_registry_screen_is_on());
    cJSON_AddNumberToObject(rep, "manageable_apps", app_registry_manageable_mask());
    cJSON_AddNumberToObject(rep, "disabled_apps", app_registry_disabled_mask());
    bool xiaozhi_can_end = false;
    cJSON_AddStringToObject(rep, "xiaozhi_state", app_registry_xiaozhi_status(&xiaozhi_can_end));
    cJSON_AddBoolToObject(rep, "xiaozhi_can_end", xiaozhi_can_end);
    cJSON_AddNumberToObject(rep, "reminders_rev", reminders::revision());
    cJSON_AddNumberToObject(rep, "lists_rev", lists::revision());
    cJSON_AddNumberToObject(rep, "profile_ver", home_profile_version());
    cJSON_AddBoolToObject(rep, "bg_mic", bg_mic_active());
    cJSON_AddBoolToObject(rep, "bg_mic_hw", bg_mic_is_hw_ptt());
    cJSON_AddBoolToObject(rep, "bg_mic_ready",
                          bg_mic_allowed_app(app_registry_get_active()) && !reminders::alarm_active());

    PomodoroSnapshot pomo{};
    pomodoro_command_result_t pres = POMODORO_COMMAND_OK;
    if (pomodoro_control(POMODORO_QUERY, POMODORO_FOCUS, &pomo, &pres)) {
        cJSON *po = cJSON_AddObjectToObject(rep, "pomo");
        if (po) {
            cJSON_AddNumberToObject(po, "remaining", pomo.remaining_seconds);
            cJSON_AddNumberToObject(po, "completed", pomo.completed);
            cJSON_AddNumberToObject(po, "phase", pomo.phase);
            cJSON_AddNumberToObject(po, "status", pomo.status);
        }
    }

    cJSON *mu = cJSON_AddObjectToObject(rep, "muse");
    if (mu) {
        const auto status = passport_muse_status();
        char phost[16] = {};
        uint16_t pport = 0;
        passport_muse_proxy_config(phost, sizeof(phost), &pport);
        cJSON_AddNumberToObject(mu, "stage", static_cast<int>(status.stage));
        cJSON_AddBoolToObject(mu, "token_set", status.sdk_token_set);
        cJSON_AddBoolToObject(mu, "paired", status.paired);
        cJSON_AddStringToObject(mu, "proxy_host", phost);
        cJSON_AddNumberToObject(mu, "proxy_port", pport);
        cJSON_AddNumberToObject(mu, "reply_rev", status.reply_revision);
    }

    send_json_reply(peer, peer_len, rep);
}

void handle_settings_set(const cJSON *root, const cJSON *id_item,
                         const struct sockaddr_in &peer, socklen_t peer_len) {
    bool ok = true;
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, "volume");
    if (cJSON_IsNumber(v)) {
        int val = std::clamp(v->valueint, 0, 100);
        ok = ok && settings_save_volume(static_cast<uint8_t>(val));
    }
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(root, "brightness");
    if (cJSON_IsNumber(b)) {
        int val = std::clamp(b->valueint, 10, 100);
        ok = ok && settings_save_brightness(static_cast<uint8_t>(val));
    }
    const cJSON *th = cJSON_GetObjectItemCaseSensitive(root, "theme");
    if (cJSON_IsNumber(th) && th->valueint >= 0 && th->valueint < UI_THEME_COUNT) {
        ok = ok && settings_save_theme(static_cast<ui_theme_t>(th->valueint));
    }
    const cJSON *to = cJSON_GetObjectItemCaseSensitive(root, "timeout");
    if (cJSON_IsNumber(to) && to->valueint >= 0 && to->valueint <= 65535) {
        ok = ok && settings_save_timeout(static_cast<uint16_t>(to->valueint));
    }
    const cJSON *tap = cJSON_GetObjectItemCaseSensitive(root, "voice_tap");
    if (tap) ok = ok && cJSON_IsBool(tap) && settings_save_voice_tap(cJSON_IsTrue(tap));
    const cJSON *ks = cJSON_GetObjectItemCaseSensitive(root, "key_sound");
    if (cJSON_IsBool(ks)) {
        ok = ok && settings_save_key_sound(cJSON_IsTrue(ks));
    }

    cJSON *rep = make_reply_base(id_item, ok, ok ? nullptr : "save_failed");
    if (rep && ok) {
        cJSON_AddNumberToObject(rep, "volume", settings_get_volume());
        cJSON_AddNumberToObject(rep, "brightness", settings_get_brightness());
        cJSON_AddNumberToObject(rep, "theme", static_cast<int>(settings_get_theme()));
        cJSON_AddNumberToObject(rep, "timeout", settings_get_timeout());
        cJSON_AddBoolToObject(rep, "key_sound", settings_get_key_sound());
        cJSON_AddBoolToObject(rep, "voice_tap", settings_get_voice_tap());
    }
    send_json_reply(peer, peer_len, rep);
}

void handle_app_open(const cJSON *root, const cJSON *id_item,
                     const struct sockaddr_in &peer, socklen_t peer_len) {
    const cJSON *app = cJSON_GetObjectItemCaseSensitive(root, "app");
    if (!cJSON_IsNumber(app)) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "invalid_app"));
        return;
    }
    const int app_id = app->valueint;
    if (app_id < 0 || app_id >= APP_ID_COUNT || app_id == APP_ID_WIFI) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "unsupported_app"));
        return;
    }
    if (app_registry_disabled_mask() & (1u << app_id)) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "app_disabled"));
        return;
    }
    if (!app_registry_request_remote_switch(static_cast<passport_app_id_t>(app_id))) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "busy"));
        return;
    }
    cJSON *rep = make_reply_base(id_item, true);
    if (rep) cJSON_AddNumberToObject(rep, "app", app_id);
    send_json_reply(peer, peer_len, rep);
}

void handle_qq_play(const cJSON *root, const cJSON *id_item,
                    const struct sockaddr_in &peer, socklen_t peer_len) {
    const auto *path = cJSON_GetObjectItemCaseSensitive(root, "media");
    const auto *port = cJSON_GetObjectItemCaseSensitive(root, "port");
    const auto *title = cJSON_GetObjectItemCaseSensitive(root, "title");
    const auto *artist = cJSON_GetObjectItemCaseSensitive(root, "artist");
    const auto *duration = cJSON_GetObjectItemCaseSensitive(root, "duration");
    constexpr char prefix[] = "/media/";
    constexpr char token_chars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_";
    constexpr size_t prefix_size = sizeof(prefix) - 1;
    const char *err = "invalid_track";
    if (cJSON_IsString(path) && std::strncmp(path->valuestring, prefix, prefix_size) == 0 &&
        std::strlen(path->valuestring + prefix_size) == 32 &&
        std::strspn(path->valuestring + prefix_size, token_chars) == 32 &&
        cJSON_IsNumber(port) && (port->valuedouble == 18767 || port->valuedouble == 18772) &&
        cJSON_IsString(title) && title->valuestring[0] && cJSON_IsString(artist) &&
        cJSON_IsNumber(duration) && duration->valuedouble == duration->valueint &&
        duration->valueint >= 0 && duration->valueint <= 86400) {
        char ip[INET_ADDRSTRLEN];
        if (inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip))) {
            char url[96];
            std::snprintf(url, sizeof(url), "http://%s:%d%s", ip, port->valueint, path->valuestring);
            err = app_registry_request_music(url, title->valuestring, artist->valuestring, duration->valueint);
        }
    }
    send_json_reply(peer, peer_len, make_reply_base(id_item, !err, err));
}

void handle_muse_get(const cJSON *id_item, const struct sockaddr_in &peer, socklen_t peer_len) {
    std::unique_ptr<passport_muse_snapshot_t> snap(new (std::nothrow) passport_muse_snapshot_t{});
    if (!snap) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "oom"));
        return;
    }
    passport_muse_snapshot(snap.get());
    char phost[16] = {};
    uint16_t pport = 0;
    passport_muse_proxy_config(phost, sizeof(phost), &pport);

    cJSON *rep = make_reply_base(id_item, true);
    if (rep) {
        cJSON_AddNumberToObject(rep, "stage", static_cast<int>(snap->stage));
        cJSON_AddBoolToObject(rep, "token_set", snap->sdk_token_set);
        cJSON_AddBoolToObject(rep, "paired", snap->paired);
        cJSON_AddStringToObject(rep, "proxy_host", phost);
        cJSON_AddNumberToObject(rep, "proxy_port", pport);
        cJSON_AddStringToObject(rep, "name", snap->name);
        cJSON_AddStringToObject(rep, "detail", snap->detail);
        cJSON_AddNumberToObject(rep, "reply_rev", snap->reply_revision);
        cJSON_AddBoolToObject(rep, "reply_is_answer", snap->reply_is_answer);
        add_utf8_truncated(rep, "reply", snap->reply, 800);
    }
    send_json_reply(peer, peer_len, rep);
}

void handle_muse_proxy_set(const cJSON *root, const cJSON *id_item,
                           const struct sockaddr_in &peer, socklen_t peer_len) {
    const cJSON *host = cJSON_GetObjectItemCaseSensitive(root, "proxy_host");
    const cJSON *port = cJSON_GetObjectItemCaseSensitive(root, "proxy_port");
    if (!cJSON_IsString(host) || !cJSON_IsNumber(port) ||
        port->valueint < 0 || port->valueint > 65535 ||
        !passport_muse_proxy_valid(host->valuestring, static_cast<uint16_t>(port->valueint))) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "invalid_proxy"));
        return;
    }
    const esp_err_t err = passport_muse_set_proxy(host->valuestring, static_cast<uint16_t>(port->valueint));
    if (err != ESP_OK) {
        send_json_reply(peer, peer_len,
                        make_reply_base(id_item, false, err == ESP_ERR_INVALID_STATE ? "muse_active" : "save_failed"));
        return;
    }
    char phost[16] = {};
    uint16_t pport = 0;
    passport_muse_proxy_config(phost, sizeof(phost), &pport);
    cJSON *rep = make_reply_base(id_item, true);
    if (rep) {
        cJSON_AddStringToObject(rep, "proxy_host", phost);
        cJSON_AddNumberToObject(rep, "proxy_port", pport);
    }
    send_json_reply(peer, peer_len, rep);
}

void handle_reminders_list(const cJSON *root, const cJSON *id_item,
                           const struct sockaddr_in &peer, socklen_t peer_len) {
    maybe_sync_epoch(root);
    std::unique_ptr<reminders::Record[]> buf(new (std::nothrow) reminders::Record[reminders::kCapacity]{});
    if (!buf) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "oom"));
        return;
    }
    const size_t n = reminders::list(buf.get(), reminders::kCapacity);
    cJSON *rep = make_reply_base(id_item, true);
    if (rep) {
        cJSON_AddBoolToObject(rep, "clock_ready", reminders::clock_ready());
        cJSON_AddNumberToObject(rep, "rev", reminders::revision());
        cJSON *arr = cJSON_AddArrayToObject(rep, "items");
        // Keep UDP packet bounded well under 1400B MTU.
        const size_t cap = std::min<size_t>(n, 8);
        for (size_t i = 0; arr && i < cap; ++i) {
            const auto &r = buf[i];
            cJSON *it = cJSON_CreateObject();
            if (!it) break;
            cJSON_AddNumberToObject(it, "id", r.id);
            cJSON_AddNumberToObject(it, "status", static_cast<int>(r.status));
            cJSON_AddNumberToObject(it, "due", static_cast<double>(r.due));
            cJSON_AddNumberToObject(it, "repeat_days", r.repeat.days);
            add_utf8_truncated(it, "title", r.title, 72);
            cJSON_AddItemToArray(arr, it);
        }
    }
    send_json_reply(peer, peer_len, rep);
}

void handle_reminder_create(const cJSON *root, const cJSON *id_item,
                            const struct sockaddr_in &peer, socklen_t peer_len) {
    maybe_sync_epoch(root);
    const cJSON *title = cJSON_GetObjectItemCaseSensitive(root, "title");
    const cJSON *due = cJSON_GetObjectItemCaseSensitive(root, "due");
    const cJSON *rdays = cJSON_GetObjectItemCaseSensitive(root, "repeat_days");
    const cJSON *tzm = cJSON_GetObjectItemCaseSensitive(root, "utc_offset_min");
    if (!cJSON_IsString(title) || !cJSON_IsNumber(due)) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "bad_args"));
        return;
    }
    const int64_t due_sec = static_cast<int64_t>(due->valuedouble);
    const int repeat_days = cJSON_IsNumber(rdays) ? rdays->valueint : 0;
    const int utc_off_min = cJSON_IsNumber(tzm) ? std::clamp(tzm->valueint, -720, 840) : 480;
    uint32_t new_id = 0;
    const char *err = nullptr;
    bool ok = false;
    if (repeat_days > 0 && repeat_days <= 127) {
        reminders::RepeatRule rule{};
        if (!reminders::make_rule(static_cast<uint8_t>(repeat_days), due_sec, utc_off_min * 60, &rule)) {
            send_json_reply(peer, peer_len, make_reply_base(id_item, false, "invalid_repeat"));
            return;
        }
        ok = reminders::create_repeating(title->valuestring, due_sec, rule, &new_id, &err);
    } else {
        ok = reminders::create(title->valuestring, due_sec, &new_id, &err);
    }
    cJSON *rep = make_reply_base(id_item, ok, err);
    if (rep && ok) cJSON_AddNumberToObject(rep, "reminder_id", new_id);
    send_json_reply(peer, peer_len, rep);
}

void handle_reminder_change(const cJSON *root, const cJSON *id_item,
                            const struct sockaddr_in &peer, socklen_t peer_len) {
    const cJSON *rid = cJSON_GetObjectItemCaseSensitive(root, "reminder_id");
    const cJSON *erase = cJSON_GetObjectItemCaseSensitive(root, "erase");
    const cJSON *snooze = cJSON_GetObjectItemCaseSensitive(root, "snooze_until");
    if (!cJSON_IsNumber(rid) || rid->valueint <= 0) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "bad_id"));
        return;
    }
    const bool do_erase = cJSON_IsBool(erase) && cJSON_IsTrue(erase);
    const int64_t snooze_sec = cJSON_IsNumber(snooze) ? static_cast<int64_t>(snooze->valuedouble) : 0;
    const char *err = nullptr;
    // An action rendered for one occurrence must not complete the next one.
    const cJSON *expected = cJSON_GetObjectItemCaseSensitive(root, "expected_due");
    if (expected && (!cJSON_IsNumber(expected) || !(expected->valuedouble > 0 && expected->valuedouble < 1e12))) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "bad_args"));
        return;
    }
    const int64_t expected_due = expected ? static_cast<int64_t>(expected->valuedouble) : 0;
    const bool ok = reminders::change(static_cast<uint32_t>(rid->valueint), do_erase, snooze_sec, &err, expected_due);
    send_json_reply(peer, peer_len, make_reply_base(id_item, ok, err));
}

void handle_lists_get(const cJSON *root, const cJSON *id_item,
                    const struct sockaddr_in &peer, socklen_t peer_len) {
    const cJSON *req_id = cJSON_GetObjectItemCaseSensitive(root, "list_id");
    std::unique_ptr<lists::Summary[]> sums(new (std::nothrow) lists::Summary[lists::kLists]{});
    std::unique_ptr<lists::List> detail(new (std::nothrow) lists::List{});
    if (!sums || !detail) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "oom"));
        return;
    }
    size_t count = 0;
    const char *err = nullptr;
    if (!lists::catalog(sums.get(), &count, &err)) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, err));
        return;
    }
    uint32_t active_id = cJSON_IsNumber(req_id) && req_id->valueint > 0
                             ? static_cast<uint32_t>(req_id->valueint)
                             : (count ? sums[0].id : 0);
    bool has_detail = active_id ? lists::read(active_id, detail.get(), &err) : false;

    cJSON *rep = make_reply_base(id_item, true);
    if (rep) {
        cJSON_AddNumberToObject(rep, "rev", lists::revision());
        cJSON *ls = cJSON_AddArrayToObject(rep, "lists");
        for (size_t i = 0; ls && i < count; ++i) {
            cJSON *s = cJSON_CreateObject();
            if (!s) break;
            cJSON_AddNumberToObject(s, "id", sums[i].id);
            cJSON_AddStringToObject(s, "title", sums[i].title);
            cJSON_AddNumberToObject(s, "count", sums[i].count);
            cJSON_AddNumberToObject(s, "done", sums[i].done);
            cJSON_AddItemToArray(ls, s);
        }
        if (has_detail) {
            cJSON *al = cJSON_AddObjectToObject(rep, "active_list");
            if (al) {
                cJSON_AddNumberToObject(al, "id", detail->id);
                cJSON_AddStringToObject(al, "title", detail->title);
                cJSON_AddNumberToObject(al, "revision", detail->revision);
                cJSON *items = cJSON_AddArrayToObject(al, "items");
                for (unsigned i = 0; items && i < detail->count; ++i) {
                    cJSON *it = cJSON_CreateObject();
                    if (!it) break;
                    cJSON_AddNumberToObject(it, "id", detail->items[i].id);
                    cJSON_AddBoolToObject(it, "done", detail->items[i].done != 0);
                    add_utf8_truncated(it, "text", detail->items[i].text, 64);
                    cJSON_AddItemToArray(items, it);
                }
            }
        }
    }
    send_json_reply(peer, peer_len, rep);
}

// 新建清单。Studio 之前只能往"桌面清单"里加条目,清单标题写死在 list_item_add
// 的兜底分支里;这里把 lists::create 的能力暴露出来,支持自定义标题 + 可选初始条目。
void handle_list_create(const cJSON *root, const cJSON *id_item,
                        const struct sockaddr_in &peer, socklen_t peer_len) {
    const cJSON *title = cJSON_GetObjectItemCaseSensitive(root, "title");
    if (!cJSON_IsString(title) || !title->valuestring || !title->valuestring[0]) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "bad_title"));
        return;
    }
    const char *seq[lists::kItems] = {};
    size_t count = 0;
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "items");
    if (cJSON_IsArray(items)) {
        const cJSON *it = nullptr;
        cJSON_ArrayForEach(it, items) {
            if (count >= lists::kItems) break;
            if (cJSON_IsString(it) && it->valuestring && it->valuestring[0]) {
                seq[count++] = it->valuestring;
            }
        }
    }
    uint32_t list_id = 0;
    const char *err = nullptr;
    if (!lists::create(title->valuestring, count ? seq : nullptr, count, &list_id, &err) || !list_id) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, err ? err : "create_failed"));
        return;
    }
    cJSON *rep = make_reply_base(id_item, true, nullptr);
    if (rep) {
        cJSON_AddNumberToObject(rep, "list_id", list_id);
        cJSON_AddNumberToObject(rep, "rev", lists::revision());
    }
    send_json_reply(peer, peer_len, rep);
}

// 删除清单。先读一次拿 revision,modify 用它挡住"读完又被改过"的旧删除。
void handle_list_delete(const cJSON *root, const cJSON *id_item,
                        const struct sockaddr_in &peer, socklen_t peer_len) {
    const cJSON *lid = cJSON_GetObjectItemCaseSensitive(root, "list_id");
    if (!cJSON_IsNumber(lid) || lid->valueint <= 0) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "bad_id"));
        return;
    }
    const uint32_t list_id = static_cast<uint32_t>(lid->valueint);
    std::unique_ptr<lists::List> detail(new (std::nothrow) lists::List{});
    if (!detail) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "oom"));
        return;
    }
    const char *err = nullptr;
    if (!lists::read(list_id, detail.get(), &err)) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, err ? err : "not_found"));
        return;
    }
    if (!lists::modify(list_id, detail->revision, lists::Action::Delete, 0, nullptr, -1, nullptr, 0, &err)) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, err ? err : "delete_failed"));
        return;
    }
    cJSON *rep = make_reply_base(id_item, true, nullptr);
    if (rep) cJSON_AddNumberToObject(rep, "rev", lists::revision());
    send_json_reply(peer, peer_len, rep);
}

void handle_list_item_op(const char *op, const cJSON *root, const cJSON *id_item,
                         const struct sockaddr_in &peer, socklen_t peer_len) {
    const cJSON *lid = cJSON_GetObjectItemCaseSensitive(root, "list_id");
    const cJSON *iid = cJSON_GetObjectItemCaseSensitive(root, "item_id");
    const cJSON *text = cJSON_GetObjectItemCaseSensitive(root, "text");
    const cJSON *done = cJSON_GetObjectItemCaseSensitive(root, "done");
    const char *err = nullptr;
    bool ok = false;

    if (!std::strcmp(op, "list_item_add")) {
        if (!cJSON_IsString(text)) {
            send_json_reply(peer, peer_len, make_reply_base(id_item, false, "bad_text"));
            return;
        }
        const char *item_ptr = text->valuestring;
        uint32_t list_id = cJSON_IsNumber(lid) && lid->valueint > 0 ? static_cast<uint32_t>(lid->valueint) : 0;
        if (!list_id) {
            std::unique_ptr<lists::Summary[]> sums(new (std::nothrow) lists::Summary[lists::kLists]{});
            size_t cnt = 0;
            if (sums && lists::catalog(sums.get(), &cnt, &err) && cnt > 0) {
                list_id = sums[0].id;
            }
        }
        if (!list_id) {
            ok = lists::create(PASSPORT_TR("桌面清单", "桌面清單"), &item_ptr, 1, &list_id, &err);
        } else {
            std::unique_ptr<lists::List> detail(new (std::nothrow) lists::List{});
            if (!detail) err = "oom";
            else if (lists::read(list_id, detail.get(), &err)) {
                ok = lists::modify(list_id, detail->revision, lists::Action::Add,
                                   0, nullptr, -1, &item_ptr, 1, &err);
            }
        }
        cJSON *rep = make_reply_base(id_item, ok, err);
        if (rep && ok) cJSON_AddNumberToObject(rep, "list_id", list_id);
        send_json_reply(peer, peer_len, rep);
        return;
    }

    if (!cJSON_IsNumber(lid) || !cJSON_IsNumber(iid) || lid->valueint <= 0 || iid->valueint <= 0) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "bad_id"));
        return;
    }
    const uint32_t list_id = static_cast<uint32_t>(lid->valueint);
    const uint32_t item_id = static_cast<uint32_t>(iid->valueint);
    std::unique_ptr<lists::List> detail(new (std::nothrow) lists::List{});
    if (!detail) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "oom"));
        return;
    }
    if (!lists::read(list_id, detail.get(), &err)) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, err));
        return;
    }
    if (!std::strcmp(op, "list_item_set")) {
        const int done_val = cJSON_IsBool(done) ? (cJSON_IsTrue(done) ? 1 : 0) : -1;
        const char *txt = cJSON_IsString(text) ? text->valuestring : nullptr;
        ok = lists::modify(list_id, detail->revision, lists::Action::Set, item_id, txt, done_val, nullptr, 0, &err);
    } else {
        ok = lists::modify(list_id, detail->revision, lists::Action::Remove, item_id, nullptr, -1, nullptr, 0, &err);
    }
    send_json_reply(peer, peer_len, make_reply_base(id_item, ok, err));
}

void handle_pomodoro(const cJSON *root, const cJSON *id_item,
                     const struct sockaddr_in &peer, socklen_t peer_len) {
    const cJSON *act_item = cJSON_GetObjectItemCaseSensitive(root, "action");
    const char *act_str = cJSON_IsString(act_item) ? act_item->valuestring : "query";
    pomodoro_action_t act = POMODORO_QUERY;
    if (!std::strcmp(act_str, "start")) act = POMODORO_START;
    else if (!std::strcmp(act_str, "pause")) act = POMODORO_PAUSE;
    else if (!std::strcmp(act_str, "resume")) act = POMODORO_RESUME;
    else if (!std::strcmp(act_str, "reset")) act = POMODORO_RESET;

    PomodoroSnapshot snap{};
    pomodoro_command_result_t res = POMODORO_COMMAND_OK;
    const bool locked = pomodoro_control(act, POMODORO_FOCUS, &snap, &res);
    const bool ok = locked && (res == POMODORO_COMMAND_OK);
    cJSON *rep = make_reply_base(id_item, ok, locked ? "conflict" : "busy");
    if (rep) {
        cJSON_AddNumberToObject(rep, "remaining", snap.remaining_seconds);
        cJSON_AddNumberToObject(rep, "completed", snap.completed);
        cJSON_AddNumberToObject(rep, "phase", snap.phase);
        cJSON_AddNumberToObject(rep, "status", snap.status);
    }
    send_json_reply(peer, peer_len, rep);
}

void handle_profile_get(const cJSON *id_item, const struct sockaddr_in &peer, socklen_t peer_len) {
    std::unique_ptr<home_profile_t> prof(new (std::nothrow) home_profile_t{});
    if (!prof) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "oom"));
        return;
    }
    home_profile_get(prof.get());
    cJSON *rep = make_reply_base(id_item, true);
    if (rep) {
        cJSON_AddStringToObject(rep, "name", prof->name);
        cJSON_AddStringToObject(rep, "signature", prof->signature);
        cJSON_AddStringToObject(rep, "city", prof->city);
        cJSON_AddBoolToObject(rep, "has_avatar", home_profile_has_avatar());
        cJSON_AddBoolToObject(rep, "avatar_rgb565", home_profile_avatar_is_rgb565());
        cJSON_AddNumberToObject(rep, "theme", static_cast<int>(settings_get_theme()));
        cJSON_AddNumberToObject(rep, "version", home_profile_version());
    }
    send_json_reply(peer, peer_len, rep);
}

void handle_profile_set(const cJSON *root, const cJSON *id_item,
                        const struct sockaddr_in &peer, socklen_t peer_len) {
    std::unique_ptr<home_profile_t> prof(new (std::nothrow) home_profile_t{});
    if (!prof) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "oom"));
        return;
    }
    home_profile_get(prof.get());

    const auto apply_field = [&](const char *key, char *dst, size_t cap) -> bool {
        const cJSON *it = cJSON_GetObjectItemCaseSensitive(root, key);
        if (!it) return true;
        if (!cJSON_IsString(it)) return false;
        const size_t n = std::strlen(it->valuestring);
        if (n >= cap) return false;
        std::memcpy(dst, it->valuestring, n + 1);
        return true;
    };

    if (!apply_field("name", prof->name, HOME_NAME_MAX) ||
        !apply_field("signature", prof->signature, HOME_SIGNATURE_MAX) ||
        !apply_field("city", prof->city, HOME_CITY_MAX)) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "text_too_long"));
        return;
    }
    const esp_err_t err = home_profile_set_text(prof.get());
    cJSON *rep = make_reply_base(id_item, err == ESP_OK, err == ESP_OK ? nullptr : "invalid_profile");
    if (rep && err == ESP_OK) {
        cJSON_AddNumberToObject(rep, "version", home_profile_version());
    }
    send_json_reply(peer, peer_len, rep);
}

void write_le16(uint8_t *p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

void write_le32(uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

void send_raw_udp_paced(const uint8_t *pkt, size_t pkt_len,
                        const struct sockaddr_in &peer, socklen_t peer_len) {
    if (s_sock < 0) return;
    if (lwip_sendto(s_sock, pkt, pkt_len, 0,
                    reinterpret_cast<const struct sockaddr *>(&peer), peer_len) < 0 &&
        (errno == ENOMEM || errno == EAGAIN)) {
        vTaskDelay(pdMS_TO_TICKS(5));
        lwip_sendto(s_sock, pkt, pkt_len, 0,
                    reinterpret_cast<const struct sockaddr *>(&peer), peer_len);
    }
}

void handle_screen_capture(const cJSON *root, const cJSON *id_item,
                           const struct sockaddr_in &peer, socklen_t peer_len) {
    const cJSON *fid_item = cJSON_GetObjectItemCaseSensitive(root, "frame_id");
    const uint8_t fid = cJSON_IsNumber(fid_item) ? static_cast<uint8_t>(fid_item->valueint & 0xFF) : 1;
    const bool automatic = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "automatic"));
    if (automatic && (!app_registry_screen_is_on() || app_registry_switch_pending())) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "capture_yielded"));
        return;
    }

    constexpr int32_t kW = 240;
    constexpr int32_t kH = 320;
    // 20 行一条带(240*20*2=9600B):抓帧只需拿 16 次 LVGL 锁,而 8 行要拿 40 次。
    // 小智界面有 50ms 周期的人脸动画,锁释放窗口很窄,次数越多整体失败率越高
    // ——原先 8 行时在小智下几乎必然在中途抢锁超时而一个包都发不出。
    const int32_t band_rows =
        audio_workspace::owner.load() == audio_workspace::Owner::None ? 20 : 8;
    constexpr int32_t kPktRows = 2;
    constexpr size_t kRowBytes = kW * 2;
    constexpr size_t kStripBytes = kRowBytes * kPktRows; // 960 B

    std::unique_ptr<uint8_t[]> band(new (std::nothrow) uint8_t[kRowBytes * band_rows]);
    std::unique_ptr<uint8_t[]> pkt(new (std::nothrow) uint8_t[5 + kStripBytes]);
    if (!band || !pkt) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "oom"));
        return;
    }

    void *expected_scr = nullptr;
    int sent_packets = 0;
    bool ok = true;
    bool yielded = false;

    // 一次拿住 LVGL 锁,连续渲染全部条带。原先每条带单独抢锁,而小智的动画
    // 定时器周期 50ms、几乎持续占用锁,16 次里必定有几次超时,结果是只发出
    // 零星几个包(PC 端拿旧帧补齐,画面看起来还是上一屏)。代价是抓帧期间
    // 界面冻结约 1 秒,截图场景可以接受。
    if (!bsp_lvgl_lock(pdMS_TO_TICKS(1500))) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "lvgl_busy"));
        return;
    }

    for (int32_t y = 0; y < kH; y += band_rows) {
        // A new datagram gets the next turn on the input task. Keep it queued
        // for normal authentication and dispatch after this capture returns.
        uint8_t peek = 0;
        const bool input_pending = companion_input_pending();
        if (input_pending ||
            (automatic && lwip_recvfrom(s_sock, &peek, 1, MSG_PEEK | MSG_DONTWAIT, nullptr, nullptr) > 0)) {
            if (input_pending) ESP_LOGI(TAG, "Capture yielded to input at row %d", (int)y);
            yielded = true;
            break;
        }
        const bool rendered = ui_capture_render_band(y, band_rows, band.get(), &expected_scr);
        if (!rendered) {
            ok = false;
            break;
        }

        for (int32_t off = 0; off < band_rows; off += kPktRows) {
            pkt[0] = kScreenMagic;
            pkt[1] = fid;
            write_le16(pkt.get() + 2, static_cast<uint16_t>(y + off));
            pkt[4] = static_cast<uint8_t>(kPktRows);
            std::memcpy(pkt.get() + 5, band.get() + static_cast<size_t>(off) * kRowBytes, kStripBytes);
            send_raw_udp_paced(pkt.get(), 5 + kStripBytes, peer, peer_len);
            ++sent_packets;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    bsp_lvgl_unlock();

    cJSON *rep = make_reply_base(id_item, ok && !yielded,
                                     yielded ? "capture_yielded" : (ok ? nullptr : "capture_aborted"));
    if (rep) {
        cJSON_AddNumberToObject(rep, "frame_id", fid);
        cJSON_AddNumberToObject(rep, "w", kW);
        cJSON_AddNumberToObject(rep, "h", kH);
        cJSON_AddNumberToObject(rep, "packets", sent_packets);
        cJSON_AddBoolToObject(rep, "screen_on", app_registry_screen_is_on());
    }
    send_json_reply(peer, peer_len, rep);
}

void handle_avatar_pull(const cJSON *id_item, const struct sockaddr_in &peer, socklen_t peer_len) {
    if (!home_profile_has_avatar()) {
        cJSON *rep = make_reply_base(id_item, true);
        if (rep) cJSON_AddBoolToObject(rep, "has_avatar", false);
        send_json_reply(peer, peer_len, rep);
        return;
    }

    const size_t cap = home_profile_avatar_is_rgb565() ? HOME_AVATAR_RGB565_BYTES : HOME_AVATAR_MAX_BYTES;
    // Up to ~29 KB contiguous: never take it from a streaming app (radio, Xiaozhi,
    // podcast run with ~20-30 KB free) - the PC retries later.
    if (esp_get_free_heap_size() < cap + 24576 ||
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < cap + 2048) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "low_heap"));
        return;
    }
    std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[cap]());
    std::unique_ptr<uint8_t[]> pkt(new (std::nothrow) uint8_t[9 + 1024]);
    if (!buf || !pkt) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "oom"));
        return;
    }

    if (home_profile_read_avatar(buf.get(), cap) != ESP_OK) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "read_failed"));
        return;
    }

    const size_t payload_bytes = home_portrait_is_rgb565(buf.get()) ? HOME_AVATAR_RGB565_BYTES :
                                 home_portrait_is_color(buf.get()) ? HOME_AVATAR_COLOR_BYTES : HOME_AVATAR_BYTES;
    uint16_t seq = 0;
    size_t offset = 0;
    while (offset < payload_bytes) {
        const uint16_t chunk = static_cast<uint16_t>(std::min<size_t>(1024, payload_bytes - offset));
        pkt[0] = kAvatarPullMagic;
        write_le16(pkt.get() + 1, seq);
        write_le32(pkt.get() + 3, static_cast<uint32_t>(payload_bytes));
        write_le16(pkt.get() + 7, chunk);
        std::memcpy(pkt.get() + 9, buf.get() + offset, chunk);
        send_raw_udp_paced(pkt.get(), 9 + chunk, peer, peer_len);
        offset += chunk;
        ++seq;
        if ((seq & 1) == 0) vTaskDelay(pdMS_TO_TICKS(4));
    }

    cJSON *rep = make_reply_base(id_item, true);
    if (rep) {
        cJSON_AddBoolToObject(rep, "has_avatar", true);
        cJSON_AddNumberToObject(rep, "bytes", static_cast<double>(payload_bytes));
        cJSON_AddNumberToObject(rep, "chunks", seq);
    }
    send_json_reply(peer, peer_len, rep);
}

void handle_bg_mic(const cJSON *root, const cJSON *id_item,
                   const struct sockaddr_in &peer, socklen_t peer_len) {
    const cJSON *active_item = cJSON_GetObjectItemCaseSensitive(root, "active");
    if (!cJSON_IsBool(active_item)) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "invalid_active"));
        return;
    }
    if (cJSON_IsTrue(active_item)) {
        const cJSON *port_item = cJSON_GetObjectItemCaseSensitive(root, "port");
        const cJSON *ttl_item = cJSON_GetObjectItemCaseSensitive(root, "ttl_ms");
        const cJSON *wake_item = cJSON_GetObjectItemCaseSensitive(root, "wake");
        const uint16_t udp_port = (cJSON_IsNumber(port_item) && port_item->valueint > 0 && port_item->valueint <= 65535)
            ? static_cast<uint16_t>(port_item->valueint) : 33333;
        const uint32_t ttl_ms = (cJSON_IsNumber(ttl_item) && ttl_item->valueint > 0)
            ? static_cast<uint32_t>(ttl_item->valueint) : 4500;
        const bool wake = cJSON_IsBool(wake_item) ? cJSON_IsTrue(wake_item) : true;
        const char *err = bg_mic_start_pc(peer.sin_addr.s_addr, udp_port, ttl_ms, wake);
        if (err) {
            send_json_reply(peer, peer_len, make_reply_base(id_item, false, err));
            return;
        }
        cJSON *rep = make_reply_base(id_item, true);
        if (rep) {
            cJSON_AddBoolToObject(rep, "bg_mic", bg_mic_active());
            cJSON_AddBoolToObject(rep, "hw_ptt", bg_mic_is_hw_ptt());
        }
        send_json_reply(peer, peer_len, rep);
        return;
    }

    if (bg_mic_active() && !bg_mic_is_hw_ptt()) {
        bg_mic_stop(true);
    }
    cJSON *rep = make_reply_base(id_item, true);
    if (rep) cJSON_AddBoolToObject(rep, "bg_mic", bg_mic_active());
    send_json_reply(peer, peer_len, rep);
}

void show_pair_notice(const char *text, uint32_t ms) {
    if (bsp_lvgl_lock(100)) {
        app_registry_wake_for_notice();
        bsp_lvgl_unlock();
    }
    system_overlay_show(text, ms);
}

void handle_pair_begin(const cJSON *root, const cJSON *id_item,
                       const struct sockaddr_in &peer, socklen_t peer_len) {
    uint8_t cid[companion_auth::kCidBytes];
    uint8_t pc_pub[companion_auth::kPubBytes];
    if (!from_hex(cJSON_GetObjectItemCaseSensitive(root, "cid"), cid, sizeof(cid)) ||
        !from_hex(cJSON_GetObjectItemCaseSensitive(root, "pub"), pc_pub, sizeof(pc_pub))) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "bad_args"));
        return;
    }
    if (esp_get_free_heap_size() < 24576 ||
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < 8192) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "low_heap"));
        return;
    }
    const cJSON *name_item = cJSON_GetObjectItemCaseSensitive(root, "name");
    const char *name = cJSON_IsString(name_item) ? name_item->valuestring : "";
    uint8_t dev_pub[companion_auth::kPubBytes];
    uint32_t code = 0;
    bool fresh = false;
    int64_t retry_after = 0;
    const char *err = companion_auth::pair_begin(cid, pc_pub, name, now_ms(), dev_pub, &code, &fresh,
                                                 &retry_after);
    if (err) {
        cJSON *rep = make_reply_base(id_item, false, err);
        if (rep && retry_after > 0) {
            cJSON_AddNumberToObject(rep, "retry_after", static_cast<double>((retry_after + 999) / 1000));
        }
        send_json_reply(peer, peer_len, rep);
        return;
    }
    if (fresh) {
        const char *pc = companion_auth::pair_name();
        char text[128];
        std::snprintf(text, sizeof(text), PASSPORT_TR("电脑请求配对\n%03u %03u\n%s%s在电脑上输入此码", "電腦請求配對\n%03u %03u\n%s%s在電腦上輸入此碼"),
                      static_cast<unsigned>(code / 1000), static_cast<unsigned>(code % 1000),
                      pc, pc[0] ? "\n" : "");
        show_pair_notice(text, static_cast<uint32_t>(companion_auth::kPairTtlMs));
        ESP_LOGI(TAG, "Pairing requested by %s", pc[0] ? pc : "PC");
    }
    cJSON *rep = make_reply_base(id_item, true);
    if (rep) {
        add_hex(rep, "pub", dev_pub, sizeof(dev_pub));
        cJSON_AddNumberToObject(rep, "ttl", static_cast<double>(companion_auth::kPairTtlMs / 1000));
    }
    send_json_reply(peer, peer_len, rep);
}

void handle_pair_finish(const cJSON *root, const cJSON *id_item,
                        const struct sockaddr_in &peer, socklen_t peer_len) {
    uint8_t cid[companion_auth::kCidBytes];
    uint8_t proof[32];
    if (!from_hex(cJSON_GetObjectItemCaseSensitive(root, "cid"), cid, sizeof(cid)) ||
        !from_hex(cJSON_GetObjectItemCaseSensitive(root, "proof"), proof, sizeof(proof))) {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "bad_args"));
        return;
    }
    uint8_t confirm[32];
    int left = -1;
    const char *err = companion_auth::pair_finish(cid, proof, now_ms(), confirm, &left);
    if (err) {
        if (!std::strcmp(err, "bad_code") && left == 0) {
            show_pair_notice(PASSPORT_TR("配对码错误\n请稍后在电脑上重试", "配對碼錯誤\n請稍後在電腦上重試"), 2500);
        }
        cJSON *rep = make_reply_base(id_item, false, err);
        if (rep && left >= 0) cJSON_AddNumberToObject(rep, "left", left);
        send_json_reply(peer, peer_len, rep);
        return;
    }
    show_pair_notice(PASSPORT_TR("已与电脑配对", "已與電腦配對"), 2000);
    ESP_LOGI(TAG, "PC paired (%u slots used)", static_cast<unsigned>(companion_auth::paired_count()));
    cJSON *rep = make_reply_base(id_item, true);
    if (rep) add_hex(rep, "confirm", confirm, sizeof(confirm));
    send_json_reply(peer, peer_len, rep);
}

void handle_unpair(int slot, const cJSON *id_item,
                   const struct sockaddr_in &peer, socklen_t peer_len) {
    const bool ok = companion_auth::unpair(slot);
    send_json_reply(peer, peer_len, make_reply_base(id_item, ok, ok ? nullptr : "save_failed"));
}

void reply_auth_error(const char *err, const cJSON *id_item, uint64_t floor,
                      const struct sockaddr_in &peer, socklen_t peer_len) {
    cJSON *rep = make_reply_base(id_item, false, err);
    if (!rep) return;
    add_auth_identity(rep);
    if (floor) {
        uint8_t le[8];
        for (int i = 0; i < 8; ++i) le[i] = static_cast<uint8_t>(floor >> (8 * i));
        add_hex(rep, "floor", le, sizeof(le));
    }
    send_json_reply(peer, peer_len, rep);
}

// Companion requests are flat objects (max ~3 levels). Rejecting deeper input
// before cJSON runs keeps an unauthenticated LAN packet from spending stack on
// recursion (the build also caps cJSON itself at 20 levels).
constexpr int kMaxRpcJsonDepth = 6;

bool json_depth_ok(const char *s, int max_depth) {
    int depth = 0;
    bool in_str = false;
    for (; *s; ++s) {
        const char c = *s;
        if (in_str) {
            if (c == '\\') {
                if (!s[1]) return false;
                ++s;
            } else if (c == '"') {
                in_str = false;
            }
        } else if (c == '"') {
            in_str = true;
        } else if (c == '{' || c == '[') {
            if (++depth > max_depth) return false;
        } else if (c == '}' || c == ']') {
            --depth;
        }
    }
    return true;
}

// slot < 0: unsigned request; only discovery and pairing are served.
void handle_json_rpc(const char *json, const struct sockaddr_in &peer, socklen_t peer_len, int slot) {
    if (!json_depth_ok(json, kMaxRpcJsonDepth)) return;
    cJSON *root = cJSON_Parse(json);
    if (!root) return;

    const cJSON *id_item = cJSON_GetObjectItemCaseSensitive(root, "id");
    const cJSON *op_item = cJSON_GetObjectItemCaseSensitive(root, "op");
    if (!cJSON_IsString(op_item)) {
        cJSON_Delete(root);
        return;
    }
    const char *op = op_item->valuestring;

    if (slot < 0) {
        if (!std::strcmp(op, "discover")) {
            handle_public_discover(root, id_item, peer, peer_len);
        } else if (!std::strcmp(op, "pair_begin")) {
            handle_pair_begin(root, id_item, peer, peer_len);
        } else if (!std::strcmp(op, "pair_finish")) {
            handle_pair_finish(root, id_item, peer, peer_len);
        } else {
            reply_auth_error("auth_required", id_item, 0, peer, peer_len);
        }
        cJSON_Delete(root);
        return;
    }

    bg_mic_note_pc_peer(peer.sin_addr.s_addr);
    if (!std::strcmp(op, "discover") || !std::strcmp(op, "status")) {
        handle_status_or_discover(root, id_item, peer, peer_len, slot);
    } else if (!std::strcmp(op, "settings_set")) {
        handle_settings_set(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "app_set_enabled")) {
        const auto *app = cJSON_GetObjectItemCaseSensitive(root, "app");
        const auto *enabled = cJSON_GetObjectItemCaseSensitive(root, "enabled");
        const char *err = "invalid_app";
        if (cJSON_IsNumber(app) && app->valuedouble == app->valueint && app->valueint >= 0 &&
            app->valueint < APP_ID_COUNT && cJSON_IsBool(enabled)) {
            err = app_registry_set_enabled(static_cast<passport_app_id_t>(app->valueint), cJSON_IsTrue(enabled));
        }
        cJSON *rep = make_reply_base(id_item, !err, err);
        if (rep && !err) cJSON_AddNumberToObject(rep, "disabled_apps", app_registry_disabled_mask());
        send_json_reply(peer, peer_len, rep);
    } else if (!std::strcmp(op, "app_open")) {
        handle_app_open(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "qq_play")) {
        handle_qq_play(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "music_netease")) {
        const char *err = app_registry_request_music(nullptr, nullptr, nullptr, 0);
        send_json_reply(peer, peer_len, make_reply_base(id_item, !err, err));
    } else if (!std::strcmp(op, "xiaozhi_converse")) {
        const bool accepted = app_registry_request_xiaozhi_conversation();
        send_json_reply(peer, peer_len, make_reply_base(id_item, accepted, accepted ? nullptr : "busy"));
    } else if (!std::strcmp(op, "xiaozhi_end")) {
        const bool accepted = app_registry_end_xiaozhi_conversation();
        send_json_reply(peer, peer_len, make_reply_base(id_item, accepted, accepted ? nullptr : "busy"));
    } else if (!std::strcmp(op, "muse_get")) {
        handle_muse_get(id_item, peer, peer_len);
    } else if (!std::strcmp(op, "muse_proxy_set")) {
        handle_muse_proxy_set(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "reminders_list")) {
        handle_reminders_list(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "reminder_create")) {
        handle_reminder_create(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "reminder_change")) {
        handle_reminder_change(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "lists_get")) {
        handle_lists_get(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "list_create")) {
        handle_list_create(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "list_delete")) {
        handle_list_delete(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "list_item_add") || !std::strcmp(op, "list_item_set") ||
               !std::strcmp(op, "list_item_remove")) {
        handle_list_item_op(op, root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "pomodoro")) {
        handle_pomodoro(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "profile_get")) {
        handle_profile_get(id_item, peer, peer_len);
    } else if (!std::strcmp(op, "profile_set")) {
        handle_profile_set(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "screen_capture")) {
        handle_screen_capture(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "avatar_pull")) {
        handle_avatar_pull(id_item, peer, peer_len);
    } else if (!std::strcmp(op, "bg_mic")) {
        handle_bg_mic(root, id_item, peer, peer_len);
    } else if (!std::strcmp(op, "unpair")) {
        handle_unpair(slot, id_item, peer, peer_len);
    } else {
        send_json_reply(peer, peer_len, make_reply_base(id_item, false, "unknown_op"));
    }

    cJSON_Delete(root);
}

// buf is NUL-terminated one byte past len, so a JSON inner can be parsed in place.
void handle_envelope(const uint8_t *buf, size_t len,
                     const struct sockaddr_in &peer, socklen_t peer_len) {
    companion_auth::Verified v{};
    uint64_t floor = 0;
    const companion_auth::Verdict verdict = companion_auth::verify(buf, len, &v, &floor);
    if (verdict == companion_auth::Verdict::Ok) {
        if (v.inner[0] == kAvatarMagic) {
            bg_mic_note_pc_peer(peer.sin_addr.s_addr);
            handle_avatar_chunk(v.inner, v.inner_len, peer, peer_len);
        } else {
            handle_json_rpc(reinterpret_cast<const char *>(v.inner), peer, peer_len, v.slot);
        }
        return;
    }
    const char *err = "malformed";
    switch (verdict) {
        case companion_auth::Verdict::StaleSession: err = "stale_session"; break;
        case companion_auth::Verdict::Unpaired: err = "unpaired"; break;
        case companion_auth::Verdict::BadMac: err = "bad_mac"; break;
        case companion_auth::Verdict::Replay: err = "replay"; break;
        default: break;
    }
    // Echo the request id (unauthenticated, only used for matching) so the PC
    // can tell which request was refused.
    cJSON *inner = nullptr;
    if (len > companion_auth::kHeaderBytes && buf[companion_auth::kHeaderBytes] == '{' &&
        json_depth_ok(reinterpret_cast<const char *>(buf + companion_auth::kHeaderBytes), kMaxRpcJsonDepth)) {
        inner = cJSON_Parse(reinterpret_cast<const char *>(buf + companion_auth::kHeaderBytes));
    }
    reply_auth_error(err, inner ? cJSON_GetObjectItemCaseSensitive(inner, "id") : nullptr,
                     verdict == companion_auth::Verdict::Replay ? floor : 0, peer, peer_len);
    cJSON_Delete(inner);
}

}  // namespace

bool companion_api_wait_readable(uint32_t timeout_ms) {
    {
        // Descriptor reuse on disconnect must wait until select has returned.
        // Regular send/receive stays on input_task and never takes this lock.
        std::lock_guard<std::mutex> guard(s_socket_lifetime);
        if (s_sock >= 0) {
            fd_set read_set;
            FD_ZERO(&read_set);
            FD_SET(s_sock, &read_set);
            timeval timeout{static_cast<long>(timeout_ms / 1000),
                            static_cast<long>((timeout_ms % 1000) * 1000)};
            const int ready = lwip_select(s_sock + 1, &read_set, nullptr, nullptr, &timeout);
            if (ready >= 0) return ready > 0;
        }
    }
    // Offline or select could not allocate its wait resources under memory pressure.
    vTaskDelay(pdMS_TO_TICKS(timeout_ms));
    return false;
}

void companion_api_poll(void) {
    bg_mic_tick();
    if (!WifiManager::GetInstance().IsConnected()) {
        close_socket();
        return;
    }
    if (!ensure_socket()) return;

    for (int i = 0; i < kMaxPacketsPerPoll; ++i) {
        if (companion_input_pending()) break;
        uint8_t peek = 0;
        const int ready = lwip_recvfrom(s_sock, &peek, 1, MSG_PEEK | MSG_DONTWAIT, nullptr, nullptr);
        if (ready < 0) break;
        if (ready == 0) {
            // An empty UDP datagram is readable until it is removed.
            lwip_recvfrom(s_sock, &peek, 1, MSG_DONTWAIT, nullptr, nullptr);
            continue;
        }

        std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[kRxBufCap]);
        if (!buf) break;

        struct sockaddr_in peer{};
        socklen_t peer_len = sizeof(peer);
        const int n = lwip_recvfrom(s_sock, buf.get(), kRxBufCap - 1, MSG_DONTWAIT,
                                    reinterpret_cast<struct sockaddr *>(&peer), &peer_len);
        if (n <= 0) break;

        buf[n] = '\0';
        if (buf[0] == companion_auth::kEnvelopeMagic) {
            handle_envelope(buf.get(), static_cast<size_t>(n), peer, peer_len);
        } else if (buf[0] == kAvatarMagic) {
            reply_auth_error("auth_required", nullptr, 0, peer, peer_len);
        } else {
            handle_json_rpc(reinterpret_cast<const char *>(buf.get()), peer, peer_len, -1);
        }
    }
}
