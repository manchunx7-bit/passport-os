#include "qq_direct.h"
#include "app_locale.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include <ctime>
#include <memory>
namespace qq_direct {
namespace {
constexpr char kNamespace[] = "qq_music";
constexpr char kAccount[] = "wx_v1";
struct Account {
    char uid[24]{}, key[256]{}, encrypted[128]{};
    ~Account() { mbedtls_platform_zeroize(this, sizeof(*this)); }
    bool valid() const {
        if (uid[sizeof(uid) - 1] || key[sizeof(key) - 1] || encrypted[sizeof(encrypted) - 1] ||
            !identifier(uid, 20, true) || !strcmp(uid, "0") || !key[0])
            return false;
        for (auto s : {key, encrypted})
            for (auto p = s; *p; ++p)
                if (*p <= 32 || *p >= 127 || *p == ';' || *p == '"' || *p == 92)
                    return false;
        return true;
    }
    bool load() {
        nvs_handle_t h;
        if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK)
            return false;
        size_t n = sizeof(*this);
        auto res = nvs_get_blob(h, kAccount, this, &n);
        nvs_close(h);
        return res == ESP_OK && n == sizeof(*this) && valid();
    }
};
bool save(const Account *a) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK)
        return false;
    auto result = a ? nvs_set_blob(h, kAccount, a, sizeof(*a)) : nvs_erase_key(h, kAccount);
    if (!a && result == ESP_ERR_NVS_NOT_FOUND)
        result = ESP_OK;
    if (result == ESP_OK)
        result = nvs_commit(h);
    nvs_close(h);
    return result == ESP_OK;
}
constexpr char kService[] = "https://u.y.qq.com/cgi-bin/musicu.fcg";

struct Session {
    char buf[2048]{}, url[512]{}, id[40]{}, post[1280]{}, cookie[640]{};
    Account account;
    Response response;
    // musicu.fcg calls in one session share a kept-alive HTTPS connection.
    esp_http_client_handle_t client = nullptr;
    bool connected = false;
    ~Session() {
        if (client)
            esp_http_client_cleanup(client);
        mbedtls_platform_zeroize(buf, sizeof buf);
        mbedtls_platform_zeroize(post, sizeof post);
        mbedtls_platform_zeroize(cookie, sizeof cookie);
    }
};
inline bool token(const char *s, size_t len) {
    return len && strspn(s, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-") == len;
}
// Search is a plain-HTTP GET whose JSON is scanned like Catalog.
enum Step { Create, Poll, Exchange, Catalog, Search };
static bool request(Session &x, Step step, bool (*cancel)()) {
    if (cancel() || heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < 20 * 1024 ||
        esp_get_free_heap_size() < 44 * 1024)
        return false;
    netease::JsonScanner scanner(Response::field, &x.response);
    const bool reuse = step == Catalog;
    const bool scan = step == Catalog || step == Search;
    auto c = reuse ? x.client : nullptr;
    if (!c) {
        esp_http_client_config_t cfg{};
        cfg.url = x.url;
        cfg.disable_auto_redirect = true;
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.timeout_ms = 5000;
        cfg.buffer_size = 1024;
        cfg.buffer_size_tx = 1024;
        c = esp_http_client_init(&cfg);
        if (!c)
            return false;
        esp_http_client_set_header(c, "Accept-Encoding", "identity");
        if (reuse) {
            x.client = c;
            x.connected = false;
        }
    } else if (esp_http_client_set_url(c, x.url) != ESP_OK) {
        return false;
    }
    esp_http_client_set_header(c, "Referer",
                               step >= Exchange ? "https://y.qq.com/" : "https://open.weixin.qq.com/");
    int len = 0;
    if (step == Exchange || step == Catalog) {
        esp_http_client_set_method(c, HTTP_METHOD_POST);
        esp_http_client_set_header(c, "Content-Type", "application/json");
        if (step != Catalog || !x.cookie[0]) {
            esp_http_client_delete_header(c, "Cookie");  // a reused handle keeps earlier headers
        } else if (esp_http_client_set_header(c, "Cookie", x.cookie) != ESP_OK) {
            if (!reuse)
                esp_http_client_cleanup(c);
            return false;
        }
        len = strlen(x.post);
    }
    bool ok = false;
    int status = 0;
    const auto until = esp_timer_get_time() + 40000000;
    auto active = [&]() { return !cancel() && esp_timer_get_time() < until; };
    size_t n = 0, total = 0;
    x.buf[0] = 0;
    // A kept-alive connection the server already dropped fails before any response;
    // reconnect once in that case.
    for (bool stale = reuse && x.connected; ; stale = false) {
    do {
        if (esp_http_client_open(c, len) != ESP_OK)
            break;
        if (len && esp_http_client_write(c, x.post, len) != len)
            break;
        if (step == Poll)
            esp_http_client_set_timeout_ms(c, 1500);
        int64_t size;
        do {
            size = esp_http_client_fetch_headers(c);
        } while (size == -ESP_ERR_HTTP_EAGAIN && active());
        status = esp_http_client_get_status_code(c);
        if (size < 0 || status != 200)
            break;
        while (active() && total < 512 * 1024) {
            if (n >= sizeof(x.buf) - 1) {
                if (step != Create)
                    break;
                memmove(x.buf, x.buf + n - 80, 80);
                n = 80;
            }
            int r = esp_http_client_read(c, x.buf + n, std::min(size_t(1024), sizeof(x.buf) - 1 - n));
            if (r == -ESP_ERR_HTTP_EAGAIN)
                continue;
            if (r <= 0) {
                ok = r == 0 && step != Create && esp_http_client_is_complete_data_received(c);
                break;
            }
            n += r;
            total += r;
            x.buf[n] = 0;
            if (scan) {
                if (!scanner.feed(x.buf, n))
                    break;
                n = 0;
                continue;
            }
            if (step == Create) {
                const char *p = strstr(x.buf, "/connect/qrcode/");
                if (!p)
                    continue;
                p += strlen("/connect/qrcode/");
                auto q = strchr(p, '"');
                if (!q)
                    continue;
                size_t k = q - p;
                if (k < 12 || k >= sizeof x.id || !token(p, k))
                    break;
                memcpy(x.id, p, k);
                x.id[k] = 0;
                ok = true;
                break;
            }
        }
    } while (false);
    if (ok && reuse)
        break;
    esp_http_client_close(c);
    if (!stale || status || total || cancel())
        break;
    ESP_LOGI("qq_direct", "kept-alive connection closed, reconnecting");
    }
    if (reuse)
        x.connected = ok;
    else
        esp_http_client_cleanup(c);
    if (scan)
        ok = ok && scanner.complete();
    ESP_LOGI("qq_direct", "step=%d status=%d ok=%d bytes=%u heap=%u stack=%u", int(step), status, ok,
             unsigned(total), unsigned(esp_get_free_heap_size()), unsigned(uxTaskGetStackHighWaterMark(nullptr)));
    return ok;
}
static bool exchange(Session &x, const char *code, bool (*cancel)()) {
    if (strlen(code) > 128 || !token(code, strlen(code)))
        return false;
    strcpy(x.url, kService);
    snprintf(
        x.post, sizeof x.post,
        R"({"comm":{"ct":24,"cv":4747474,"platform":"yqq.json","chid":"0","uin":"0","g_tk":5381,"g_tk_new_20200303":5381,"format":"json","inCharset":"utf-8","outCharset":"utf-8","notice":0,"need_new_code":1,"tmeLoginType":1},"req_0":{"module":"music.login.LoginServer","method":"Login","param":{"code":"%s","strAppid":"wx48db31d50e334801"}}})",
        code);
    if (cancel() || !request(x, Exchange, cancel))
        return false;
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> root(cJSON_Parse(x.buf), cJSON_Delete);
    auto item = cJSON_GetObjectItem(root.get(), "req_0");
    auto data = cJSON_GetObjectItem(item, "data");
    auto rc = cJSON_GetObjectItem(item, "code");
    auto uid = cJSON_GetObjectItem(data, "musicid");
    auto key = cJSON_GetObjectItem(data, "musickey");
    auto enc = cJSON_GetObjectItem(data, "encryptUin");
    auto str = cJSON_GetObjectItem(data, "str_musicid");
    auto &a = x.account;
    if (cJSON_IsString(str) && str->valuestring[0])
        uid = str;
    if (cJSON_IsString(uid))
        append(a.uid, sizeof a.uid, uid->valuestring, strlen(uid->valuestring));
    else if (cJSON_IsNumber(uid) && uid->valuedouble > 0 && uid->valuedouble < 9007199254740992.0)
        snprintf(a.uid, sizeof a.uid, "%llu", static_cast<unsigned long long>(uid->valuedouble));
    if (cJSON_IsString(key))
        append(a.key, sizeof a.key, key->valuestring, strlen(key->valuestring));
    if (cJSON_IsString(enc))
        append(a.encrypted, sizeof a.encrypted, enc->valuestring, strlen(enc->valuestring));
    bool valid = cJSON_IsNumber(rc) && rc->valueint == 0 && a.valid() && !cancel() && save(&a);
    ESP_LOGI("qq_direct", "provider=%d saved=%d", cJSON_IsNumber(rc) ? rc->valueint : -1, valid);
    if (cJSON_IsString(key))
        mbedtls_platform_zeroize(key->valuestring, strlen(key->valuestring));
    return valid;
}
} // namespace
bool signed_in() {
    Account a;
    return a.load();
}
bool logout() {
    return save(nullptr);
}
const char *login(Cancelled cancel, Update update) {
    std::unique_ptr<Session> x(new (std::nothrow) Session);
    if (!x)
        return PASSPORT_TR("内存不足", "記憶體不足");
    strcpy(x->url,
           "https://open.weixin.qq.com/connect/"
           "qrconnect?appid=wx48db31d50e334801&redirect_uri=https%3A%2F%2Fy.qq.com%2Fportal%2Fwx_redirect.html%"
           "3Flogin_type%3D2%26surl%3Dhttps%3A%2F%2Fy.qq.com%2F&response_type=code&scope=snsapi_login&state=");
    snprintf(x->url + strlen(x->url), 32, "%08x%08x%08x", unsigned(esp_random()), unsigned(esp_random()),
             unsigned(esp_random()));
    if (!request(*x, Create, cancel))
        return PASSPORT_TR("微信取码失败", "微信取碼失敗");
    char link[100];
    snprintf(link, sizeof link, "https://open.weixin.qq.com/connect/confirm?uuid=%s", x->id);
    update(link, false);
    ESP_LOGI("qq_direct", "QR ready");
    auto end = esp_timer_get_time() + 180000000;
    bool scanned = false;
    unsigned failures = 0;
    while (!cancel() && esp_timer_get_time() < end) {
        snprintf(x->url, sizeof x->url, "https://lp.open.weixin.qq.com/connect/l/qrconnect?uuid=%s%s&_=%lld",
                 x->id, scanned ? "&last=404" : "", static_cast<long long>(time(nullptr)) * 1000);
        if (!request(*x, Poll, cancel)) {
            if (++failures >= 5)
                return PASSPORT_TR("微信连接失败", "微信連線失敗");
            vTaskDelay(pdMS_TO_TICKS(600));
            continue;
        }
        failures = 0;
        auto p = strstr(x->buf, "window.wx_errcode=");
        if (!p)
            return PASSPORT_TR("微信返回异常", "微信回傳異常");
        int state = atoi(p + strlen("window.wx_errcode="));
        ESP_LOGI("qq_direct", "wx_state=%d", state);
        if (state == 405) {
            auto code = strstr(p, "window.wx_code='");
            if (!code)
                return PASSPORT_TR("授权码无效", "授權碼無效");
            code += strlen("window.wx_code='");
            auto q = strchr(code, 39);
            if (!q)
                return PASSPORT_TR("授权码无效", "授權碼無效");
            *q = 0;
            return exchange(*x, code, cancel) ? nullptr : PASSPORT_TR("无法保存登录，请重试", "無法儲存登入，請重試");
        }
        if (state == 403)
            return "微信已取消";
        if (state == 402)
            return PASSPORT_TR("二维码已过期", "QR 碼已過期");
        if (state != 404 && state != 408)
            return PASSPORT_TR("微信未授权", "微信未授權");
        if (state == 404)
            scanned = true;
        update(link, scanned);
        for (int i = 0; i < 6 && !cancel(); i++)
            vTaskDelay(pdMS_TO_TICKS(100));
    }
    return PASSPORT_TR("二维码已过期", "QR 碼已過期");
}
namespace {
// extra appends further requests (",\"req_1\":{...}") to the same POST.
const char *call(Session &s, const char *module, const char *method, const char *params, Cancelled cancel,
                 const char *extra = "") {
    auto &a = s.account;
    const bool auth = a.valid();
    const char *uid = auth ? a.uid : "0";
    unsigned hash = 5381;
    if (auth) {
        for (auto p = a.key; *p; ++p)
            hash = hash * 33 + static_cast<unsigned char>(*p);
        hash &= 0x7fffffff;
        int size = snprintf(s.cookie, sizeof s.cookie, "uin=%s; qqmusic_uin=%s; qm_keyst=%s; qqmusic_key=%s", uid,
                            uid, a.key, a.key);
        if (size < 0 || size >= int(sizeof s.cookie))
            return PASSPORT_TR("登录信息异常", "登入資訊異常");
    } else {
        s.cookie[0] = 0;
    }
    strcpy(s.url, kService);
    const int len = snprintf(
        s.post, sizeof s.post,
        R"({"comm":{"ct":24,"cv":4747474,"platform":"yqq.json","uin":"%s","format":"json","g_tk":%u,"g_tk_new_20200303":%u,"need_new_code":1},"req_0":{"module":"%s","method":"%s","param":%s}%s})",
        uid, hash, hash, module, method, params, extra);
    if (len < 0 || len >= int(sizeof s.post))
        return PASSPORT_TR("请求过长", "請求過長");
    if (!request(s, Catalog, cancel))
        return PASSPORT_TR("连接 QQ 音乐失败，请重试", "連線 QQ 音樂失敗，請重試");
    ESP_LOGI("qq_direct", "%s code=%d", method, s.response.code);
    switch (s.response.code) {
    case 0:
        return nullptr;
    case 1000:
    case 104401:
    case 104400:
        return qq_catalog::kLoginExpired;
    default:
        return PASSPORT_TR("QQ 音乐暂时不可用", "QQ 音樂暫時無法使用");
    }
}
} // namespace

const char *fetch(Kind kind, const char *id, unsigned page, Page &out, Cancelled cancel) {
    out = {};
    if (!page || page > 9999)
        return PASSPORT_TR("目录页无效", "目錄頁無效");
    std::unique_ptr<Session> x(new (std::nothrow) Session);
    if (!x)
        return PASSPORT_TR("内存不足", "記憶體不足");
    auto &r = x->response;
    r.kind = kind;
    r.page = &out;
    const unsigned offset = (page - 1) * qq_catalog::kPageSize;
    const bool personal = kind == Kind::Favorites || kind == Kind::Playlists || kind == Kind::Collected ||
                          kind == Kind::Playlist || kind == Kind::Guess;
    if (personal && !x->account.load())
        return qq_catalog::kLoginRequired;
    const char *module = nullptr, *method = nullptr;
    char params[448]{};
    switch (kind) {
    case Kind::Hot:
    case Kind::Pop:
        module = "music.musicToplist.Toplist";
        method = "GetDetail";
        snprintf(params, sizeof params, R"({"topId":%d,"offset":%u,"num":10})", kind == Kind::Hot ? 26 : 4,
                 offset);
        break;
    case Kind::Playlists:
        module = "music.musicasset.PlaylistBaseRead";
        method = "GetPlaylistByUin";
        snprintf(params, sizeof params, R"({"uin":"%s"})", x->account.uid);
        r.skip = offset;
        break;
    case Kind::Collected:
        module = "music.musicasset.PlaylistFavRead";
        method = "CgiGetPlaylistFavInfo";
        snprintf(params, sizeof params, R"({"uin":"%s","offset":%u,"size":10})", x->account.encrypted, offset);
        break;
    case Kind::Favorites:
    case Kind::Playlist:
    case Kind::PublicPlaylist: {
        const bool fav = kind == Kind::Favorites;
        if (!fav && !identifier(id, 20, true))
            return PASSPORT_TR("歌单无效", "歌單無效");
        module = "music.srfDissInfo.DissInfo";
        method = "CgiGetDiss";
        snprintf(
            params, sizeof params,
            R"({"disstid":%s,"dirid":%d,"tag":1,"song_begin":%u,"song_num":10,"userinfo":1,"orderlist":1,"enc_host_uin":"%s"})",
            fav ? "0" : id, fav ? 201 : 0, offset, fav ? x->account.encrypted : "");
        break;
    }
    case Kind::NewSongs:
        if (!identifier(id, 1, true) || *id < '1' || *id > '6')
            return PASSPORT_TR("地区无效", "地區無效");
        module = "newsong.NewSongServer";
        method = "get_new_song_info";
        snprintf(params, sizeof params, R"({"type":%s})", id);
        r.skip = offset;
        break;
    case Kind::Featured:
        module = "music.playlist.PlaylistSquare";
        method = "GetRecommendFeed";
        snprintf(params, sizeof params, R"({"From":%u,"Size":10})", offset);
        break;
    case Kind::Search: {
        // musicu search needs a device session; the web smartbox answers anonymously
        // with the best few songs. It has no further pages.
        if (page > 1)
            return nullptr;
        char key[200];  // a 63-byte voice query encodes to at most 189
        if (!id[0] || !url_encode(key, sizeof key, id))
            return PASSPORT_TR("搜索词无效", "搜尋詞無效");
        snprintf(x->url, sizeof x->url, "http://c.y.qq.com/splcloud/fcgi-bin/smartbox_new.fcg?format=json&key=%s",
                 key);
        if (!request(*x, Search, cancel))
            return PASSPORT_TR("连接 QQ 音乐失败，请重试", "連線 QQ 音樂失敗，請重試");
        ESP_LOGI("qq_direct", "search code=%d rows=%u", r.code, unsigned(out.count));
        if (r.code)
            return PASSPORT_TR("QQ 音乐暂时不可用", "QQ 音樂暫時無法使用");
        out.more = false;
        return nullptr;
    }
    case Kind::Guess:
        module = "music.radioProxy.MbTrackRadioSvr";
        method = "get_radio_track";
        strcpy(params, R"({"id":99,"num":5,"from":0,"scene":0,"song_ids":[]})");
        break;
    default:
        return PASSPORT_TR("目录页无效", "目錄頁無效");
    }
    if (auto err = call(*x, module, method, params, cancel))
        return err;
    out.more = out.count && (out.more || offset + out.count < r.total);
    ESP_LOGI("qq_direct", "kind=%d page=%u rows=%u more=%d", int(kind), page, unsigned(out.count), out.more);
    return nullptr;
}

const char *resolve(const char *mid, char *url, size_t size, netease::Lyrics *lyrics, Cancelled cancel,
                    unsigned *duration) {
    url[0] = 0;
    if (duration)
        *duration = 0;
    if (lyrics)
        lyrics->clear();
    if (!identifier(mid, 32))
        return PASSPORT_TR("歌曲无效", "歌曲無效");
    std::unique_ptr<Session> x(new (std::nothrow) Session);
    if (!x)
        return PASSPORT_TR("内存不足", "記憶體不足");
    auto &r = x->response;
    char params[320], extra[192] = "";
    snprintf(params, sizeof params, R"({"song_mid":"%s"})", mid);
    if (lyrics) {
        const int n = snprintf(
            extra, sizeof extra,
            R"(,"req_1":{"module":"music.musichallSong.PlayLyricInfo","method":"GetPlayLyricInfo","param":{"songMID":"%s","songID":0}})",
            mid);
        if (n > 0 && size_t(n) < sizeof extra)
            r.lyrics = lyrics;
        else
            extra[0] = 0;  // never send truncated JSON; play without lyrics
    }
    const char *err = call(*x, "music.pf_song_detail_svr", "get_song_detail_yqq", params, cancel, extra);
    if (r.lyrics) {
        lyrics->finish();
        if (err || r.lyric_code)
            lyrics->clear();
        ESP_LOGI("qq_direct", "lyrics code=%d lines=%u", r.lyric_code, unsigned(lyrics->count()));
        r.lyrics = nullptr;
    }
    if (err)
        return err;
    if (!r.media[0])
        return PASSPORT_TR("没有可播放的音源", "沒有可播放的音源");
    if (duration)
        *duration = r.interval;
    r.code = -1;
    const bool auth = x->account.load();
    snprintf(params, sizeof params,
             R"({"uin":"%s","filename":["M500%s.mp3"],"guid":"%u","songmid":["%s"],"songtype":[0],"ctx":0})",
             auth ? x->account.uid : "0", r.media, unsigned(esp_random()), mid);
    if (auto err = call(*x, "music.vkey.GetVkey", "UrlGetVkey", params, cancel))
        return err;
    ESP_LOGI("qq_direct", "playback result=%d", r.result);
    if (r.result == 104003 || r.result == 104013)
        return auth ? PASSPORT_TR("该账号暂无播放权限", "此帳號暫無播放權限") : qq_catalog::kLoginRequired;
    return r.playback_url(url, size) ? nullptr : PASSPORT_TR("无法获取播放地址", "無法取得播放位址");
}
} // namespace qq_direct
