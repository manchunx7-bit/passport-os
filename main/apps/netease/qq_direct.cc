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
#include "miniz.h"
#include "nvs.h"
#include <ctime>
#include <memory>
#include <strings.h>
namespace qq_direct {
namespace {
constexpr char kNamespace[] = "qq_music";
constexpr char kAccount[] = "wx_v1"; // Both providers return the same music account. Keep existing NVS data.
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
        mbedtls_platform_zeroize(url, sizeof url);
        mbedtls_platform_zeroize(post, sizeof post);
        mbedtls_platform_zeroize(cookie, sizeof cookie);
    }
};
inline bool token(const char *s, size_t len) {
    return len && strspn(s, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-") == len;
}
// Search is a plain-HTTP GET whose JSON is scanned like Catalog.
enum Step { Create, Poll, Exchange, Catalog, Search, QqCreate, QqPoll, QqCheck, QqAuthorize };
struct QqLogin {
    qq_scan::Headers headers;
    qq_scan::Image image{};
    Step step{};
    int http = 0;
    bool valid = true;
    ~QqLogin() { mbedtls_platform_zeroize(this, sizeof *this); }
    static esp_err_t event(esp_http_client_event_t *e) {
        if (e->event_id != HTTP_EVENT_ON_HEADER || !e->header_key || !e->header_value) return ESP_OK;
        auto &q = *static_cast<QqLogin *>(e->user_data);
        if ((q.step == QqCreate || q.step == QqCheck) && !strcasecmp(e->header_key, "Set-Cookie"))
            q.valid &= q.headers.cookie(e->header_value, q.step == QqCreate);
        if (q.step == QqAuthorize && !strcasecmp(e->header_key, "Location")) {
            q.valid &= q.headers.redirect(e->header_value);
            ESP_LOGI("qq_direct", "oauth callback=%d code=%d state=%d query=%d fragment=%d has_code=%d has_state=%d error=%d",
                int(q.headers.callback), q.headers.saw_code, q.headers.saw_state,
                strchr(e->header_value, '?') != nullptr, strchr(e->header_value, '#') != nullptr,
                strstr(e->header_value, "code=") != nullptr, strstr(e->header_value, "state=") != nullptr,
                strstr(e->header_value, "error") != nullptr);
        }
        return ESP_OK;
    }
};
static bool request(Session &x, Step step, bool (*cancel)(), QqLogin *qq = nullptr, size_t *bytes = nullptr) {
    if (cancel() || heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < 20 * 1024 ||
        esp_get_free_heap_size() < 44 * 1024)
        return false;
    netease::JsonScanner scanner(Response::field, &x.response);
    const bool reuse = step == Catalog;
    const bool scan = step == Catalog || step == Search;
    auto c = reuse ? x.client : nullptr;
    if (!c) {
        esp_http_client_config_t cfg{};
        // The provider's original check_sig URL can exceed the regular 512-byte URL buffer.
        cfg.url = step == QqCheck ? x.post : x.url;
        cfg.disable_auto_redirect = true;
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.timeout_ms = 5000;
        cfg.buffer_size = 1024;
        cfg.buffer_size_tx = step == QqAuthorize ? 2048 : step == QqCheck ? 1536 : 1024;
        if (qq) {
            qq->step = step;
            qq->http = 0;
            cfg.event_handler = QqLogin::event;
            cfg.user_data = qq;
        }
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
    const char *referer = step == QqAuthorize ? "https://graph.qq.com/oauth2.0/show?which=Login&display=pc&response_type=code&client_id=100497308" :
                          qq ? "https://xui.ptlogin2.qq.com/" :
                          step >= Exchange ? "https://y.qq.com/" : "https://open.weixin.qq.com/";
    esp_http_client_set_header(c, "Referer", referer);
    int len = 0;
    if (step == QqPoll || step == QqAuthorize) {
        if (esp_http_client_set_header(c, "Cookie", step == QqPoll ? x.cookie : qq->headers.cookies) != ESP_OK) {
            esp_http_client_cleanup(c);
            return false;
        }
        if (step == QqAuthorize) {
            esp_http_client_set_method(c, HTTP_METHOD_POST);
            esp_http_client_set_header(c, "Origin", "https://graph.qq.com");
            esp_http_client_set_header(c, "Content-Type", "application/x-www-form-urlencoded");
            len = strlen(x.post);
        }
    } else if (step == Exchange || step == Catalog) {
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
        if (step == QqCheck || step == QqAuthorize) {
            qq->http = status;
            ok = size >= 0 && (status == 302 || status == 303 || (step == QqCheck && status == 200)) &&
                 qq->valid && (step == QqCheck ? qq->headers.skey[0] : qq->headers.code[0]);
            break;
        }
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
    if (bytes) *bytes = total;
    if (qq) ok = ok && qq->valid;
    ESP_LOGI("qq_direct", "step=%d status=%d ok=%d bytes=%u heap=%u stack=%u", int(step), status, ok,
             unsigned(total), unsigned(esp_get_free_heap_size()), unsigned(uxTaskGetStackHighWaterMark(nullptr)));
    return ok;
}
static bool exchange(Session &x, const char *code, bool (*cancel)(), bool mobile_qq = false) {
    if (strlen(code) > 128 || !token(code, strlen(code)))
        return false;
    strcpy(x.url, kService);
    snprintf(x.post, sizeof x.post,
        R"({"comm":{"ct":24,"cv":4747474,"platform":"yqq.json","chid":"0","uin":"0","g_tk":5381,"g_tk_new_20200303":5381,"format":"json","inCharset":"utf-8","outCharset":"utf-8","notice":0,"need_new_code":1,"tmeLoginType":%d},"req_0":{"module":"%s","method":"%s","param":{"code":"%s"%s}}})",
        mobile_qq ? 2 : 1, mobile_qq ? "QQConnectLogin.LoginServer" : "music.login.LoginServer",
        mobile_qq ? "QQLogin" : "Login", code, mobile_qq ? "" : R"(,"strAppid":"wx48db31d50e334801")");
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

bool inflate_qr(const uint8_t *data, size_t size, uint8_t *rows, size_t expected) {
    std::unique_ptr<tinfl_decompressor> d(new (std::nothrow) tinfl_decompressor);
    if (!d) return false;
    tinfl_init(d.get());
    size_t n = expected;
    return tinfl_decompress(d.get(), data, &size, rows, rows, &n,
                            TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF) ==
               TINFL_STATUS_DONE && n == expected;
}

const char *authorize_qq(Session &x, QqLogin &q, Cancelled cancel) {
    if (!qq_scan::confirmation(x.buf, x.post)) return PASSPORT_TR("QQ 确认链接无效", "QQ 確認連結無效");
    if (!request(x, QqCheck, cancel, &q)) {
        ESP_LOGW("qq_direct", "check http=%d valid=%d session=%d fields=%u uin=%u token=%u", q.http,
                 q.valid, q.headers.skey[0] != 0, q.headers.key_events,
                 unsigned(q.headers.uin_scope), unsigned(q.headers.token_scope));
        if (q.http <= 0) return PASSPORT_TR("QQ 确认连接失败", "QQ 確認連線失敗");
        if (q.http >= 400) return PASSPORT_TR("QQ 未接受登录确认", "QQ 未接受登入確認");
        return q.valid ? PASSPORT_TR("QQ 未返回登录信息", "QQ 未回傳登入資訊") : PASSPORT_TR("QQ 登录信息异常", "QQ 登入資訊異常");
    }
    auto &h = q.headers;
    ESP_LOGI("qq_direct", "oauth cookies=%u uin=%d token=%d", unsigned(strlen(h.cookies)),
             strstr(h.cookies, "p_uin=") != nullptr, strstr(h.cookies, "pt_oauth_token=") != nullptr);
    snprintf(h.state, sizeof h.state, "%08x%08x%08x%08x", unsigned(esp_random()), unsigned(esp_random()),
             unsigned(esp_random()), unsigned(esp_random()));
    strcpy(x.url, "https://graph.qq.com/oauth2.0/authorize");
    snprintf(x.post, sizeof x.post,
        "response_type=code&client_id=100497308&redirect_uri=https%%3A%%2F%%2Fy.qq.com%%2Fportal%%2F"
        "wx_redirect.html%%3Flogin_type%%3D1%%26surl%%3Dhttps%%3A%%2F%%2Fy.qq.com%%2F"
        "&scope=get_user_info%%2Cget_app_friends&state=%s&switch=&from_ptlogin=1&src=1&update_auth=1"
        "&openapi=1010_1030&g_tk=%u&auth_time=%lld&ui=%08x-%04x-4%03x-8%03x-%04x%08x",
        h.state, qq_scan::hash33(h.skey, 5381), static_cast<long long>(time(nullptr)) * 1000,
        unsigned(esp_random()), unsigned(esp_random() & 65535), unsigned(esp_random() & 4095),
        unsigned(esp_random() & 4095), unsigned(esp_random() & 65535), unsigned(esp_random()));
    if (!request(x, QqAuthorize, cancel, &q)) {
        using Callback = qq_scan::Headers::Callback;
        if (h.callback == Callback::Mismatch) return PASSPORT_TR("QQ 授权信息不匹配", "QQ 授權資訊不符");
        if (h.callback == Callback::Login) return PASSPORT_TR("QQ 需要重新登录", "QQ 需要重新登入");
        if (h.callback == Callback::Error) return PASSPORT_TR("QQ 未同意授权", "QQ 未同意授權");
        if (h.callback == Callback::Invalid) return PASSPORT_TR("QQ 授权码异常", "QQ 授權碼異常");
        return PASSPORT_TR("QQ 授权跳转失败", "QQ 授權轉址失敗");
    }
    return exchange(x, h.code, cancel, true) ? nullptr : PASSPORT_TR("QQ 音乐登录失败", "QQ 音樂登入失敗");
}

const char *login_qq(Session &x, Cancelled cancel, Update update) {
    std::unique_ptr<QqLogin> q(new (std::nothrow) QqLogin);
    if (!q) return PASSPORT_TR("内存不足", "記憶體不足");
    snprintf(x.url, sizeof x.url,
        "https://ssl.ptlogin2.qq.com/ptqrshow?appid=716027609&e=2&l=M&s=1&d=72&v=4&daid=383"
        "&pt_3rd_aid=100497308&t=0.%u", unsigned(esp_random()));
    size_t n;
    if (!request(x, QqCreate, cancel, q.get(), &n) || !q->headers.sig[0])
        return PASSPORT_TR("QQ 取码失败", "QQ 取碼失敗");
    if (!qq_scan::decode(reinterpret_cast<const uint8_t *>(x.buf), n, q->image, inflate_qr))
        return PASSPORT_TR("QQ 二维码无效", "QQ QR Code 無效");
    update(nullptr, &q->image, false);
    snprintf(x.cookie, sizeof x.cookie, "qrsig=%s", q->headers.sig);
    const unsigned token = qq_scan::hash33(q->headers.sig);
    const auto end = esp_timer_get_time() + 180000000;
    unsigned failures = 0;
    while (!cancel() && esp_timer_get_time() < end) {
        for (int i = 0; i < 15 && !cancel(); ++i) vTaskDelay(pdMS_TO_TICKS(100));
        snprintf(x.url, sizeof x.url,
            "https://ssl.ptlogin2.qq.com/ptqrlogin?u1=https%%3A%%2F%%2Fgraph.qq.com%%2Foauth2.0%%2Flogin_jump"
            "&ptqrtoken=%u&ptredirect=0&h=1&t=1&g=1&from_ui=1&ptlang=2052&action=0-0-%lld"
            "&js_ver=20102616&js_type=1&pt_uistyle=40&aid=716027609&daid=383&pt_3rd_aid=100497308&has_onekey=1",
            token, static_cast<long long>(time(nullptr)) * 1000);
        if (!request(x, QqPoll, cancel, q.get())) {
            if (++failures >= 5) return PASSPORT_TR("QQ 连接失败", "QQ 連線失敗");
            continue;
        }
        failures = 0;
        const int state = qq_scan::status(x.buf);
        switch (state) {
        case 0: return authorize_qq(x, *q, cancel);
        case 65: return PASSPORT_TR("二维码已过期", "QR 碼已過期");
        case 66:
        case 67: update(nullptr, &q->image, state == 67); break;
        case 68: return "QQ 已取消";
        default: return PASSPORT_TR("QQ 未授权", "QQ 未授權");
        }
    }
    return PASSPORT_TR("二维码已过期", "QR 碼已過期");
}
} // namespace
bool signed_in() {
    Account a;
    return a.load();
}
bool logout() {
    return save(nullptr);
}
const char *login(bool mobile_qq, Cancelled cancel, Update update) {
    std::unique_ptr<Session> x(new (std::nothrow) Session);
    if (!x)
        return PASSPORT_TR("内存不足", "記憶體不足");
    if (mobile_qq) return login_qq(*x, cancel, update);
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
    update(link, nullptr, false);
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
        update(link, nullptr, scanned);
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
