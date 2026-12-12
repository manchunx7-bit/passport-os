#include "apps/netease/qq_catalog.h"
#include "apps/netease/qq_catalog_config.h"
#include "apps/netease/netease_json.h"
#include "esp_http_client.h"
#include "esp_timer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace qq_catalog {
namespace {

constexpr char kIds[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
constexpr char kTokens[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";
constexpr char kDigits[] = "0123456789";
constexpr size_t kMaxResponse = 12 * 1024;

bool valid(const char *s, const char *allowed, size_t limit) {
    if (!s || !*s) return false;
    const size_t n = std::strlen(s);
    return n <= limit && std::strspn(s, allowed) == n;
}

void copy_text(char *dest, size_t capacity, const char *src) {
    if (!dest || !capacity) return;
    size_t n = std::min(std::strlen(src), capacity - 1);
    while (n && (static_cast<unsigned char>(src[n]) & 0xc0) == 0x80) --n;
    std::memcpy(dest, src, n);
    dest[n] = 0;
}

struct Reply {
    char *error;
    size_t error_size;
    Page *page;
    bool playlists;
    bool saw_more = false;
    bool malformed = false;
    char media_path[40]{};
    unsigned media_port = 0;
    Login *login = nullptr;
};

void field(void *ctx, netease::JsonScanner::Event event, const char *path,
           const char *value, size_t length) {
    auto &r = *static_cast<Reply *>(ctx);
    using Event = netease::JsonScanner::Event;
    if (std::strcmp(path, "error") == 0) {
        if (r.error && r.error_size && !r.error[0]) copy_text(r.error, r.error_size, value);
        return;
    }
    if (r.login) {
        if (!std::strcmp(path, "url")) {
            constexpr char prefix[] = "https://c6.y.qq.com/";
            if (event != Event::Value || length >= sizeof(r.login->url) ||
                std::strncmp(value, prefix, sizeof(prefix) - 1) || length != std::strlen(value))
                r.malformed = true;
            else copy_text(r.login->url, sizeof(r.login->url), value);
        } else if (!std::strcmp(path, "state")) {
            if (event != Event::Value || length >= sizeof(r.login->state)) r.malformed = true;
            else copy_text(r.login->state, sizeof(r.login->state), value);
        }
        return;
    }
    if (!r.page) {
        if (std::strcmp(path, "media_path") == 0) {
            if (event != Event::Value || length != 39 || std::strncmp(value, "/media/", 7) ||
                std::strspn(value + 7, kTokens) != 32) r.malformed = true;
            else copy_text(r.media_path, sizeof(r.media_path), value);
        } else if (std::strcmp(path, "media_port") == 0) {
            if (event != Event::Value || r.media_port) r.malformed = true;
            else if (std::strcmp(value, "18767") == 0) r.media_port = 18767;
            else if (std::strcmp(value, "18772") == 0) r.media_port = 18772;
            else r.malformed = true;
        }
        return;
    }
    Page &page = *r.page;
    if (std::strcmp(path, "more") == 0) {
        r.saw_more = true;
        page.more = std::strcmp(value, "true") == 0;
        if (!page.more && std::strcmp(value, "false") != 0) r.malformed = true;
        return;
    }
    if (std::strncmp(path, "items[]", 7) != 0) return;
    if (page.count >= kPageSize) { r.malformed = true; return; }
    Item &item = page.items[page.count];
    const char *key = path + 7;
    if (!*key && event == Event::ObjectEnd) {
        if (!item.id[0] || !item.title[0]) r.malformed = true;
        ++page.count;
    } else if (!std::strcmp(key, ".id")) {
        if (event != Event::Value || !valid(value, r.playlists ? kDigits : kIds, 32)) r.malformed = true;
        else copy_text(item.id, sizeof(item.id), value);
    } else if (!std::strcmp(key, ".title") && !item.title[0]) {
        copy_text(item.title, sizeof(item.title), value);
    } else if (!std::strcmp(key, ".artist") && !item.artist[0]) {
        copy_text(item.artist, sizeof(item.artist), value);
    } else if (!std::strcmp(key, ".duration")) {
        if (!valid(value, kDigits, 5) || std::strtoul(value, nullptr, 10) > 86400) r.malformed = true;
        else item.duration = static_cast<uint32_t>(std::strtoul(value, nullptr, 10));
    }
}

bool request(const char *path, netease::QqCatalogEndpoint &ep, Reply &reply, netease::Cancelled cancelled) {
    const auto fail = [&](const char *message) {
        copy_text(reply.error, reply.error_size, message);
        return false;
    };
    copy_text(reply.error, reply.error_size, "");
    unsigned version = 0;
    if (!netease::qq_catalog_endpoint(ep, version)) return fail("请在 Studio 选择 QQ 音乐");
    if (cancelled && cancelled()) return false;

    char bearer[40];
    std::snprintf(bearer, sizeof(bearer), "Bearer %s", ep.token);
    esp_http_client_config_t cfg{};
    cfg.host = ep.host;
    cfg.port = version == 2 ? 18771 : 18769;
    cfg.path = path;
    cfg.transport_type = HTTP_TRANSPORT_OVER_TCP;
    cfg.disable_auto_redirect = true;
    cfg.buffer_size = 1024;
    cfg.buffer_size_tx = 512;
    cfg.timeout_ms = 1200;
    auto client = esp_http_client_init(&cfg);
    if (!client) return fail("内存不足，请重试");
    // The desktop may wait 24 seconds for QQ Music. Keep short socket polls so
    // Back can cancel a slow request while allowing the service to return its result.
    const int64_t deadline = esp_timer_get_time() + 28 * 1000 * 1000;
    const auto active = [&] { return esp_timer_get_time() < deadline && !(cancelled && cancelled()); };
    int status = 0;
    bool complete = false;
    if (esp_http_client_set_header(client, "Authorization", bearer) == ESP_OK &&
        esp_http_client_open(client, 0) == ESP_OK) {
        int64_t size;
        do { size = esp_http_client_fetch_headers(client); }
        while (size == -ESP_ERR_HTTP_EAGAIN && active());
        if (size >= 0 && size <= static_cast<int64_t>(kMaxResponse)) {
            status = esp_http_client_get_status_code(client);
            netease::JsonScanner scanner(field, &reply);
            char chunk[384];
            size_t received = 0;
            while (active() && !reply.malformed) {
                const int n = esp_http_client_read(client, chunk, sizeof(chunk));
                if (n == -ESP_ERR_HTTP_EAGAIN) continue;
                if (n <= 0) {
                    complete = n == 0 && esp_http_client_is_complete_data_received(client) && scanner.complete();
                    break;
                }
                received += static_cast<size_t>(n);
                if (received > kMaxResponse || !scanner.feed(chunk, n)) break;
            }
        }
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (cancelled && cancelled()) return false;
    if (status == 200 && complete && !reply.malformed) {
        if (reply.login) return reply.login->state[0] != 0;
        if (reply.page && reply.saw_more) return true;
        if (!reply.page && reply.media_path[0]) {
            if (!reply.media_port && version != 2) reply.media_port = 18767;
            if (reply.media_port) return true;
        }
    }
    if (complete && reply.error && reply.error_size && reply.error[0]) return false;
    if (status == 401 || status == 403) return fail("请在 Studio 检查 QQ 音乐登录");
    return fail(status == 200 ? "目录响应不完整，请重试" : "请连接电脑并打开 QQ 音乐服务");
}

}  // namespace

bool login(bool start, Login &out, char *error, size_t error_size, netease::Cancelled cancelled) {
    out = {};
    netease::QqCatalogEndpoint ep{};
    Reply reply{error, error_size, nullptr, false};
    reply.login = &out;
    return request(start ? "/catalog/login/start" : "/catalog/login/poll", ep, reply, cancelled);
}

bool fetch(Kind kind, const char *id, unsigned page, Page &out,
           char *error, size_t error_size, netease::Cancelled cancelled) {
    static constexpr const char *kRoutes[] = {
        "hot", "pop", "favorites", "playlists", "playlist", "new", "featured", "guess", "collected", "public_playlist"
    };
    const auto index = static_cast<unsigned>(kind);
    const bool playlist = kind == Kind::Playlist || kind == Kind::PublicPlaylist;
    const bool regional = kind == Kind::NewSongs;
    if (index >= sizeof(kRoutes) / sizeof(*kRoutes) || !page || page > 9999 ||
        (playlist && !valid(id, kDigits, 20)) || (regional && !valid(id, "123456", 1))) {
        copy_text(error, error_size, "目录页无效");
        return false;
    }
    char path[88];
    std::snprintf(path, sizeof(path), "/catalog/%s?page=%u%s%s", kRoutes[index], page,
                  playlist || regional ? "&id=" : "", playlist || regional ? id : "");
    std::memset(&out, 0, sizeof(out));
    netease::QqCatalogEndpoint ep{};
    Reply reply{error, error_size, &out, lists_playlists(kind)};
    if (request(path, ep, reply, cancelled)) return true;
    out.count = 0;
    out.more = false;
    return false;
}

bool resolve(const char *mid, char *url, size_t url_size, char *error, size_t error_size,
             netease::Cancelled cancelled) {
    if (!url || !url_size) return false;
    url[0] = 0;
    if (!valid(mid, kIds, 32)) { copy_text(error, error_size, "歌曲无效"); return false; }
    char path[64];
    std::snprintf(path, sizeof(path), "/catalog/resolve?id=%s", mid);
    netease::QqCatalogEndpoint ep{};
    Reply reply{error, error_size, nullptr, false};
    if (!request(path, ep, reply, cancelled)) return false;
    // Only the local media token is reusable. CDN redirects never carry the directory credential.
    const int n = std::snprintf(url, url_size, "http://%s:%u%s", ep.host, reply.media_port, reply.media_path);
    if (n > 0 && static_cast<size_t>(n) < url_size) return true;
    url[0] = 0;
    copy_text(error, error_size, "播放地址过长");
    return false;
}

}  // namespace qq_catalog
