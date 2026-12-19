#include "muse_locale.h"
#include "muse_picture.h"
#include "picture_limits.h"
#include "bsp_audio_workspace.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "lwip/netdb.h"
#include "lwip/inet.h"
#include "mbedtls/base64.h"
#include <atomic>
#include <algorithm>
#include <new>
#include "esp_system.h"
#include "esp_log.h"
#include <cstdlib>

// The sender copies the base64 by hand, and a retry tends to resend the same
// damaged copy. Ask for fresh, smaller output, never for a smaller picture.
const char muse_picture_damaged[] =
    "Picture data arrived corrupted; run python3 ~/passport/fit2.py IMAGE 3500 for fresh output "
    "and copy that new line exactly. Never resend the previous string or shrink below 240x320";

namespace muse_picture {
namespace {
namespace pool = audio_workspace::network_buffer;
static_assert(sizeof(pool::storage) >= max_bytes);
struct Request {
    noise_ctrl_session_generation_t generation;
    char id[96];
    cJSON *url;
    ~Request() { cJSON_Delete(url); }
};
std::atomic<Request *> pending{nullptr};
std::atomic<bool> busy{false};

cJSON *result(const char *error) {
    auto *out = cJSON_CreateObject();
    if (!out) return nullptr;
    cJSON_AddBoolToObject(out, "ok", !error);
    if (error) {
        auto *detail = cJSON_AddObjectToObject(out, "error");
        if (detail) {
            cJSON_AddStringToObject(detail, "code", "display_error");
            cJSON_AddStringToObject(detail, "message", error);
        }
    } else cJSON_AddObjectToObject(out, "payload");
    return out;
}

bool download(const char *url, size_t &size) {
    Address address{};
    if (!address.parse(url)) return false;
    if (address.tls && (esp_get_free_heap_size() < 39000 ||
                        heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < 18000)) return false;
    addrinfo hints{}, *resolved = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(address.host, nullptr, &hints, &resolved) || !resolved) return false;
    auto ip = reinterpret_cast<sockaddr_in *>(resolved->ai_addr)->sin_addr;
    freeaddrinfo(resolved);
    char numeric[INET_ADDRSTRLEN];
    if (interrupted() || !public_ip(ntohl(ip.s_addr)) ||
        !inet_ntop(AF_INET, &ip, numeric, sizeof numeric)) return false;

    esp_http_client_config_t cfg{};
    cfg.host = numeric;
    cfg.port = address.tls ? 443 : 80;
    cfg.path = address.path;
    cfg.transport_type = address.tls ? HTTP_TRANSPORT_OVER_SSL : HTTP_TRANSPORT_OVER_TCP;
    cfg.disable_auto_redirect = true;
    cfg.buffer_size = 1024;
    cfg.buffer_size_tx = 1536;
    cfg.timeout_ms = 2500;
    if (address.tls) {
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.common_name = address.host;
    }
    auto client = esp_http_client_init(&cfg);
    if (!client) return false;
    int64_t deadline = esp_timer_get_time() + 8000000;
    bool ok = false;
    if (esp_http_client_set_header(client, "Host", address.host) == ESP_OK &&
        esp_http_client_open(client, 0) == ESP_OK) {
        auto length = esp_http_client_fetch_headers(client);
        if (esp_http_client_get_status_code(client) == 200 && length >= 0 &&
            length <= static_cast<int64_t>(max_bytes)) {
            while (size < max_bytes && !interrupted() && esp_timer_get_time() < deadline) {
                int count = esp_http_client_read(client, reinterpret_cast<char *>(pool::storage + size),
                                                 std::min(size_t(1024), max_bytes - size));
                if (count <= 0) break;
                size += count;
                if (esp_http_client_is_complete_data_received(client)) break;
            }
            ok = esp_http_client_is_complete_data_received(client);
        }
    }
    esp_http_client_cleanup(client);
    return ok;
}

const char *fetch(const char *url, size_t &size) {
    if (!strncmp(url, prefix, sizeof(prefix)-1)) {
        auto data = url + sizeof(prefix)-1;
        size_t len = strlen(data);
        if (!len || len > 4 * (max_bytes/3) || len % 4 ||
            mbedtls_base64_decode(pool::storage, max_bytes, &size,
                                  reinterpret_cast<const uint8_t *>(data), len)) {
            ESP_LOGW("muse_picture", "bad base64: chars=%u", unsigned(len));
            return muse_picture_damaged;
        }
    } else if (!download(url, size)) return "Download failed; retry as inline data:image/jpeg;base64";
    return nullptr;
}

// The encoded URL can be as large as the picture itself. Free it before the
// display keeps its own copy so both never occupy the heap together.
const char *receive(Request &job) {
    size_t size = 0;
    const char *error = fetch(job.url->valuestring, size);
    cJSON_Delete(job.url);
    job.url = nullptr;
    if (error) return error;
    unsigned w, h;
    if (!normalize(pool::storage, size, sizeof(pool::storage)) || !dimensions(pool::storage, size, w, h)) {
        const uint8_t *p = pool::storage;
        ESP_LOGW("muse_picture", "bad JPEG: bytes=%u head=%02x%02x%02x%02x tail=%02x%02x", unsigned(size),
                 p[0], p[1], p[2], p[3], size > 1 ? p[size-2] : 0, size > 1 ? p[size-1] : 0);
        return size > max_bytes - 18 ? "JPEG too large; rerun python3 ~/passport/fit2.py IMAGE, <=4500 bytes" : muse_picture_damaged;
    }
    ESP_LOGI("muse_picture", "source=%ux%u jpeg_bytes=%u free=%u", w, h, unsigned(size),
             unsigned(esp_get_free_heap_size()));
    if (interrupted()) return "Interrupted on the device; do not resend";
    return muse_show_picture(pool::storage, size, w, h);
}
} // namespace

// The Link callback owns the JSON tree only until it returns. Detach the
// value instead of duplicating up to 12 KiB while the original is still live.
cJSON *command(const char *name, cJSON *params, const char *id, noise_ctrl_session_generation_t gen) {
    bool close = !strcmp(name, "display.show_animation");
    if (!close && strcmp(name, "display.draw_url")) return result("Unsupported command");
    auto *url = cJSON_GetObjectItemCaseSensitive(params, "url");
    if (!id || !*id || strlen(id) >= sizeof(Request::id) ||
        (!close && (!cJSON_IsString(url) || !url->valuestring || !*url->valuestring)))
        return result("Invalid parameters");
    if (interrupted() || busy.exchange(true)) return result("Display busy");
    auto *job = new (std::nothrow) Request{gen, {}, nullptr};
    auto *ack = cJSON_CreateObject();
    if (!job || !ack || !cJSON_AddBoolToObject(ack, "_async", true)) {
        delete job;
        cJSON_Delete(ack);
        busy = false;
        return result("Out of memory");
    }
    strcpy(job->id, id);
    if (!close) job->url = cJSON_DetachItemViaPointer(params, url);
    pending = job;
    return ack;
}

bool poll() {
    auto *job = pending.exchange(nullptr);
    if (!job) return false;
    const char *error = nullptr;
    const bool draw = job->url != nullptr;
    if (interrupted()) error = "Busy";
    else if (!draw) muse_close_picture();
    else if (!pool::acquire(pool::Use::MusePicture)) error = "No scratch buffer";
    else {
        muse_picture_notice(MUSE_TR("正在收图", "正在收圖"));
        error = receive(*job);
        ESP_LOGI("muse_picture", "picture: %s", error ? error : "decoded");
        memset(pool::storage, 0, max_bytes);
        pool::release(pool::Use::MusePicture);
    }
    if (error && !interrupted()) muse_picture_notice(MUSE_TR("图片未打开，请发小图", "無法開啟圖片，請傳小圖"));
    if (auto *reply = result(error))
        noise_ctrl_send_command_result(job->generation, job->id, reply);
    const bool displayed = !error && draw;
    delete job;
    busy = false;
    return displayed;
}

void reset() {
    delete pending.exchange(nullptr);
    busy = false;
    muse_clear_pictures();
}
}
