#include "apps/home/home_glucose.h"
#include "apps/home/home_profile.h"
#include "apps/voice/time_sync.h"

#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "cJSON.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include "miniz.h"
#include <time.h>

static const char *TAG = "home_glucose";

#define NVS_NAMESPACE "home_profile"
#define ENTRIES_BUF_MAX 32768  /* 96 条原始 entries 解压后约 24.6 KB(去重后够画 3h) */
#define DS_BUF_MAX 6144        /* 一条 devicestatus 实测约 3 KB,堆上临时分配 */
#define HTTP_TIMEOUT_MS 20000
#define EPOCH_VALID_MIN 1700000000LL
#define CURVE_POINTS_CAP 128  /* 解析时的本地上限:一次拉 96 条原始读数(含重复上传) */

static home_glucose_config_t s_config;
static home_glucose_t s_state;
static uint32_t s_version;
static int64_t s_last_attempt_us;
static bool s_requests_cancelled;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

void home_glucose_allow_requests(void) {
    portENTER_CRITICAL(&s_mux);
    s_requests_cancelled = false;
    portEXIT_CRITICAL(&s_mux);
}

void home_glucose_cancel_requests(void) {
    portENTER_CRITICAL(&s_mux);
    s_requests_cancelled = true;
    portEXIT_CRITICAL(&s_mux);
}

static bool requests_cancelled(void) {
    portENTER_CRITICAL(&s_mux);
    bool cancelled = s_requests_cancelled;
    portEXIT_CRITICAL(&s_mux);
    return cancelled;
}

void home_glucose_init(void) {
    home_glucose_allow_requests();
    memset(&s_config, 0, sizeof(s_config));
    memset(&s_state, 0, sizeof(s_state));
    s_last_attempt_us = 0;
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
        size_t len = sizeof(s_config.url);
        nvs_get_str(handle, "ns_url", s_config.url, &len);
        len = sizeof(s_config.token);
        nvs_get_str(handle, "ns_token", s_config.token, &len);
        uint8_t unit = HOME_GLUCOSE_UNIT_MMOL;
        if (nvs_get_u8(handle, "ns_unit", &unit) == ESP_OK && unit <= HOME_GLUCOSE_UNIT_MGDL)
            s_config.unit = unit;
        /* 上次成功数据也缓存,开机未联网时先显示旧值 */
        uint16_t value = 0; uint8_t trend = 0, mgdl = 0;
        uint32_t sample = 0, fetched = 0;
        if (nvs_get_u16(handle, "ns_value", &value) == ESP_OK &&
            nvs_get_u8(handle, "ns_trend", &trend) == ESP_OK &&
            nvs_get_u8(handle, "ns_mgdl", &mgdl) == ESP_OK &&
            nvs_get_u32(handle, "ns_sample", &sample) == ESP_OK &&
            nvs_get_u32(handle, "ns_fetched", &fetched) == ESP_OK) {
            s_state.valid = value > 0;
            s_state.mmol_x10 = value;
            s_state.trend = trend <= HOME_GLUCOSE_TREND_DOUBLE_DOWN
                                ? (home_glucose_trend_t)trend : HOME_GLUCOSE_TREND_NONE;
            s_state.unit_mgdl = mgdl != 0;
            s_state.sample_epoch = sample;
            s_state.fetched_epoch = fetched;
        }
        nvs_close(handle);
    }
    s_state.configured = s_config.url[0];
    ESP_LOGI(TAG, "Glucose init: configured=%d cached=%d", (int)s_state.configured, (int)s_state.valid);
}

void home_glucose_get_config(home_glucose_config_t *out) {
    if (!out) return;
    portENTER_CRITICAL(&s_mux);
    *out = s_config;
    portEXIT_CRITICAL(&s_mux);
}

void home_glucose_get(home_glucose_t *out) {
    if (!out) return;
    portENTER_CRITICAL(&s_mux);
    *out = s_state;
    out->configured = s_config.url[0];
    portEXIT_CRITICAL(&s_mux);
}

uint32_t home_glucose_version(void) {
    portENTER_CRITICAL(&s_mux);
    uint32_t v = s_version;
    portEXIT_CRITICAL(&s_mux);
    return v;
}

/* 把用户输入整理成规范根地址:补 https://,去尾部斜杠与路径。
 * 只接受主机名(+可选端口),拒绝带路径、查询串或空主机。 */
static esp_err_t normalize_url(const char *in, char *out, size_t cap) {
    while (*in && isspace((unsigned char)*in)) ++in;
    const char *p = in;
    if (!strncasecmp(p, "https://", 8)) p += 8;
    else if (!strncasecmp(p, "http://", 7)) return ESP_ERR_NOT_SUPPORTED; /* 不降级到明文 */
    const char *end = p;
    while (*end && *end != '/' && !isspace((unsigned char)*end)) ++end;
    if (*end == '/' && end[1] && !isspace((unsigned char)end[1])) return ESP_ERR_INVALID_ARG;
    const size_t host_len = (size_t)(end - p);
    if (!host_len || host_len > cap - 9) return ESP_ERR_INVALID_SIZE;
    for (const char *c = p; c < end; ++c) {
        if (!(isalnum((unsigned char)*c) || *c == '.' || *c == '-' || *c == ':')) return ESP_ERR_INVALID_ARG;
    }
    memcpy(out, "https://", 8);
    memcpy(out + 8, p, host_len);
    out[8 + host_len] = '\0';
    return ESP_OK;
}

esp_err_t home_glucose_set_config(const home_glucose_config_t *in) {
    if (!in) return ESP_ERR_INVALID_ARG;
    if (in->unit != HOME_GLUCOSE_UNIT_MMOL && in->unit != HOME_GLUCOSE_UNIT_MGDL) return ESP_ERR_INVALID_ARG;
    home_glucose_config_t next = {.unit = in->unit};
    if (strnlen(in->url, HOME_GLUCOSE_URL_MAX) >= HOME_GLUCOSE_URL_MAX ||
        strnlen(in->token, HOME_GLUCOSE_TOKEN_MAX) >= HOME_GLUCOSE_TOKEN_MAX) return ESP_ERR_INVALID_SIZE;
    if (in->url[0]) {
        esp_err_t err = normalize_url(in->url, next.url, sizeof(next.url));
        if (err != ESP_OK) return err;
    }
    for (const char *c = in->token; *c; ++c) {
        if (!(isalnum((unsigned char)*c) || *c == '_' || *c == '-')) return ESP_ERR_INVALID_ARG;
        next.token[c - in->token] = *c;
    }
    /* 地址与令牌必须同时填写或同时留空,不允许只填一半 */

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    do {
        if ((err = nvs_set_str(handle, "ns_url", next.url)) != ESP_OK) break;
        if ((err = nvs_set_str(handle, "ns_token", next.token)) != ESP_OK) break;
        if ((err = nvs_set_u8(handle, "ns_unit", next.unit)) != ESP_OK) break;
        err = nvs_commit(handle);
    } while (false);
    nvs_close(handle);
    if (err != ESP_OK) return err;

    portENTER_CRITICAL(&s_mux);
    s_config = next;
    /* 配置变了,旧数据按旧单位换算的值不再可信,等下一次拉取 */
    s_state.valid = false;
    s_state.configured = next.url[0];
    s_state.auth_failed = false;
    s_last_attempt_us = 0;
    s_version++;
    portEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "Glucose config saved: host=%.20s unit=%s", next.url + 8,
             next.unit == HOME_GLUCOSE_UNIT_MMOL ? "mmol" : "mgdl");
    return ESP_OK;
}

const char *home_glucose_trend_name(home_glucose_trend_t trend) {
    switch (trend) {
        case HOME_GLUCOSE_TREND_DOUBLE_UP: return "DoubleUp";
        case HOME_GLUCOSE_TREND_SINGLE_UP: return "SingleUp";
        case HOME_GLUCOSE_TREND_FORTY_FIVE_UP: return "FortyFiveUp";
        case HOME_GLUCOSE_TREND_FLAT: return "Flat";
        case HOME_GLUCOSE_TREND_FORTY_FIVE_DOWN: return "FortyFiveDown";
        case HOME_GLUCOSE_TREND_SINGLE_DOWN: return "SingleDown";
        case HOME_GLUCOSE_TREND_DOUBLE_DOWN: return "DoubleDown";
        default: return "NONE";
    }
}

static home_glucose_trend_t parse_direction(const char *s) {
    if (!s) return HOME_GLUCOSE_TREND_NONE;
    if (!strcmp(s, "DoubleUp")) return HOME_GLUCOSE_TREND_DOUBLE_UP;
    if (!strcmp(s, "SingleUp")) return HOME_GLUCOSE_TREND_SINGLE_UP;
    if (!strcmp(s, "FortyFiveUp")) return HOME_GLUCOSE_TREND_FORTY_FIVE_UP;
    if (!strcmp(s, "Flat")) return HOME_GLUCOSE_TREND_FLAT;
    if (!strcmp(s, "FortyFiveDown")) return HOME_GLUCOSE_TREND_FORTY_FIVE_DOWN;
    if (!strcmp(s, "SingleDown")) return HOME_GLUCOSE_TREND_SINGLE_DOWN;
    if (!strcmp(s, "DoubleDown")) return HOME_GLUCOSE_TREND_DOUBLE_DOWN;
    return HOME_GLUCOSE_TREND_NONE;
}

/* 在 body 里从 *cursor 起找下一个顶层 {...} 对象,返回对象起止(含括号);
 * 字符串里的花括号跳过。数组就是对象串起来的,所以逐项解析即可。 */
static bool next_json_object(const char **cursor, const char **obj_start, size_t *obj_len) {
    const char *p = *cursor;
    const char *open = strchr(p, '{');
    if (!open) return false;
    int depth = 0;
    bool in_str = false;
    bool esc = false;
    const char *q = open;
    for (; *q; ++q) {
        const char ch = *q;
        if (in_str) {
            if (esc) esc = false;
            else if (ch == '\\') esc = true;
            else if (ch == '"') in_str = false;
            continue;
        }
        if (ch == '"') { in_str = true; continue; }
        if (ch == '{') ++depth;
        else if (ch == '}') { if (--depth == 0) break; }
    }
    if (*q == '\0') return false;  /* 未闭合 */
    *obj_start = open;
    *obj_len = (size_t)(q - open + 1);
    *cursor = q + 1;
    return true;
}

/* entries.json 返回数组,每项 {"sgv":123,"date":1700000000000,"direction":"Flat",...}
 * 数组按时间倒序,第一条最新。sgv 单位恒为 mg/dL。
 * 逐项解析而不是一次 cJSON_Parse 整包:96 条 entry 的完整节点树要 80 KB 以上,
 * 房间里的剩余堆装不下,逐项只要几百字节。 */
static esp_err_t glucose_parse(const char *body, home_glucose_t *next) {
    double sgv[CURVE_POINTS_CAP];
    uint32_t when[CURVE_POINTS_CAP];
    int n = 0;
    home_glucose_trend_t trend = HOME_GLUCOSE_TREND_NONE;
    bool saw_object = false;

    const char *cursor = body;
    const char *obj = NULL;
    size_t obj_len = 0;
    while (n < CURVE_POINTS_CAP && next_json_object(&cursor, &obj, &obj_len)) {
        cJSON *item = cJSON_ParseWithLength(obj, obj_len);
        if (!item) continue;
        if (!saw_object) saw_object = true;
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(item, "sgv");
        const cJSON *d = cJSON_GetObjectItemCaseSensitive(item, "date");
        const cJSON *dir = cJSON_GetObjectItemCaseSensitive(item, "direction");
        const bool valid_sgv = cJSON_IsNumber(v) && isfinite(v->valuedouble) &&
                               v->valuedouble >= 20 && v->valuedouble <= 600;
        if (valid_sgv) {
            const uint32_t t = (cJSON_IsNumber(d) && d->valuedouble > EPOCH_VALID_MIN * 1000.0)
                                   ? (uint32_t)(d->valuedouble / 1000.0) : 0;
            /* 站点里同一时刻常有两条(手机上传器 + 手表/其他上传器,数值一个整数
             * 一个浮点),时间去重后才能得到真实的 5 分钟间隔序列:否则差值恒为 0,
             * 曲线也只能画到 2 小时。 */
            if (!(n > 0 && t && when[n - 1] && t == when[n - 1])) {
                if (n == 0) trend = parse_direction(cJSON_IsString(dir) ? dir->valuestring : NULL);
                sgv[n] = v->valuedouble;
                when[n] = t;
                ++n;
            }
        }
        cJSON_Delete(item);
    }
    if (!saw_object) {
        // 200 但没有条目:站点无数据、或未鉴权时被静默返回空集。不是网络错,不当成成功。
        ESP_LOGW(TAG, "Nightscout returned no entries");
        return ESP_ERR_NOT_FOUND;
    }
    if (n == 0) {
        ESP_LOGW(TAG, "Glucose JSON missing/invalid sgv");
        return ESP_FAIL;
    }

    next->valid = true;
    next->configured = true;
    next->auth_failed = false;
    portENTER_CRITICAL(&s_mux);
    next->unit_mgdl = s_config.unit == HOME_GLUCOSE_UNIT_MGDL;
    portEXIT_CRITICAL(&s_mux);

    /* 统一存 mmol×10 作为真值;mg/dL 显示时再换回去,避免两次换算累积误差 */
    next->mmol_x10 = (uint16_t)(sgv[0] / 18.016 * 10.0 + 0.5);
    next->sample_epoch = when[0];
    next->trend = trend;

    if (n > 1) {
        next->has_delta = true;
        next->delta_x10 = (int16_t)next->mmol_x10 - (int16_t)(sgv[1] / 18.016 * 10.0 + 0.5);
    }

    /* 曲线:只取最近 3 小时(按时间戳而非条数,站点有无重复上传都能对),倒序填成
     * 最旧在前;点多于槽位时等间隔取样。 */
    const uint32_t window_sec = 3u * 3600u;
    int span = n;
    if (when[0]) {
        while (span > 1 && when[span - 1] && when[0] - when[span - 1] > window_sec) --span;
    }
    const int want = (span < HOME_GLUCOSE_CURVE_POINTS) ? span : HOME_GLUCOSE_CURVE_POINTS;
    for (int i = 0; i < want; ++i) {
        const int src = span - 1 - (int)((long)i * (span - 1) / (want > 1 ? want - 1 : 1));
        next->curve[i] = (uint16_t)(sgv[src] / 18.016 * 10.0 + 0.5);
    }
    next->curve_count = (uint8_t)want;

    const time_t now = time(NULL);
    next->fetched_epoch = now >= EPOCH_VALID_MIN ? (uint32_t)now : 0;

    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) == ESP_OK) {
        nvs_set_u16(handle, "ns_value", next->mmol_x10);
        nvs_set_u8(handle, "ns_trend", (uint8_t)next->trend);
        nvs_set_u8(handle, "ns_mgdl", next->unit_mgdl);
        nvs_set_u32(handle, "ns_sample", next->sample_epoch);
        nvs_set_u32(handle, "ns_fetched", next->fetched_epoch);
        nvs_commit(handle);
        nvs_close(handle);
    }
    return ESP_OK;
}

/* 按 "a.b.c" 路径取数字,AAPS 和 Loop 把同一指标放在不同层级,靠调用处多路兜底。 */
static bool json_num_path(const cJSON *root, const char *path, double *out) {
    const cJSON *cur = root;
    const char *p = path;
    while (cur && *p) {
        const char *dot = strchr(p, '.');
        const size_t n = dot ? (size_t)(dot - p) : strlen(p);
        char key[32];
        if (n == 0 || n >= sizeof(key)) return false;
        memcpy(key, p, n);
        key[n] = '\0';
        cur = cJSON_GetObjectItemCaseSensitive(cur, key);
        if (!dot) break;
        p = dot + 1;
    }
    if (!cJSON_IsNumber(cur) || !isfinite(cur->valuedouble)) return false;
    *out = cur->valuedouble;
    return true;
}

/* devicestatus.json 第一条。AAPS / Loop 字段位置不同,按可信度依次兜底。
 * 取不到的项保持 has_* = false,UI 显示 --,不能拿 0 冒充。 */
static void devicestatus_parse(const char *body, home_glucose_t *next) {
    cJSON *root = cJSON_Parse(body);
    if (!root) {
        ESP_LOGW(TAG, "devicestatus JSON parse failed");
        return;
    }
    const cJSON *first = cJSON_GetArrayItem(root, 0);
    if (!cJSON_IsObject(first)) {
        cJSON_Delete(root);
        return;
    }
    double v = 0;
    /* 活性胰岛素:AAPS 在 openaps.iob.iob,旧版/其他上传器也有直接写 openaps.suggested.IOB。 */
    if (!json_num_path(first, "openaps.iob.iob", &v) &&
        !json_num_path(first, "loop.iob.iob", &v) &&
        !json_num_path(first, "openaps.suggested.IOB", &v)) {
        v = -1;
    }
    if (v >= 0 && v < 100) {
        next->iob = (float)v;
        next->has_iob = true;
    }
    /* 活性碳水:AAPS 的 openaps.cob 常是 null,真值在 openaps.suggested.COB。 */
    v = -1;
    if (!json_num_path(first, "openaps.cob.cob", &v) &&
        !json_num_path(first, "loop.cob.cob", &v) &&
        !json_num_path(first, "openaps.suggested.COB", &v)) {
        v = -1;
    }
    if (v >= 0 && v < 500) {
        next->cob = (float)v;
        next->has_cob = true;
    }
    /* 当前基础率:openaps.suggested.rate(闭环实际建议值)→ pump 里的基础率。 */
    v = -1;
    if (!json_num_path(first, "openaps.suggested.rate", &v) &&
        !json_num_path(first, "pump.extended.BaseBasalRate", &v) &&
        !json_num_path(first, "pump.base_basal.rate", &v)) {
        v = -1;
    }
    if (v >= 0 && v < 20) {
        next->basal = (float)v;
        next->has_basal = true;
    }
    cJSON_Delete(root);
}

typedef struct {
    char *body;
    size_t cap;
    size_t used;
    bool overflow;
    bool deflate;
} http_buf_t;

/* 头部字段名/值大小写不敏感比较(HTTP 头没有固定大小写) */
static bool ascii_ieq(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static esp_err_t receive_glucose(esp_http_client_event_t *event) {
    http_buf_t *response = (http_buf_t *)event->user_data;
    if (event->event_id == HTTP_EVENT_ON_CONNECTED) {
        // 一次拉 48 条读数(4 小时曲线用),服务器要 0.3-1.5 s 才回;原来单条时用的
        // 500 ms 会读不完,表现为 TLS read error。这里给足读窗口。
        esp_http_client_set_timeout_ms(event->client, 6000);
    }
    if (event->event_id == HTTP_EVENT_ON_HEADER && event->header_key && event->header_value) {
        if (ascii_ieq(event->header_key, "content-encoding") && ascii_ieq(event->header_value, "deflate")) {
            response->deflate = true;
        }
    }
    if (event->event_id != HTTP_EVENT_ON_DATA || event->data_len <= 0) return ESP_OK;
    if ((size_t)event->data_len > response->cap - 1 - response->used) {
        response->overflow = true;
        return ESP_FAIL;
    }
    memcpy(response->body + response->used, event->data, (size_t)event->data_len);
    response->used += (size_t)event->data_len;
    response->body[response->used] = '\0';
    return ESP_OK;
}

/* 服务器把 entries 压成 deflate(48 条约 12 KB → 1.5 KB),否则单条 TLS 记录
 * 超过 8 KB 的 in-content 上限会被 mbedTLS 直接拒收。解压用 C3 ROM 里的 miniz,
 * 解压器约 11 KB 不能放栈上,临时从堆借。 */
static bool inflate_body(const char *in, size_t in_len, char *out, size_t out_cap, size_t *out_len) {
    tinfl_decompressor *d = (tinfl_decompressor *)malloc(sizeof(*d));
    if (!d) return false;
    tinfl_init(d);
    size_t consumed = 0;
    size_t written = 0;
    tinfl_status st = TINFL_STATUS_FAILED;
    for (int guard = 0; guard < 64; ++guard) {
        size_t in_avail = in_len - consumed;
        size_t out_avail = out_cap - 1 - written;
        st = tinfl_decompress(d, (const mz_uint8 *)in + consumed, &in_avail,
                              (mz_uint8 *)out, (mz_uint8 *)out + written, &out_avail,
                              TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        consumed += in_avail;
        written += out_avail;
        if (st != TINFL_STATUS_HAS_MORE_OUTPUT) break;
        if (written >= out_cap - 1) break;
    }
    free(d);
    if (st != TINFL_STATUS_DONE) {
        ESP_LOGW(TAG, "inflate failed: st=%d in=%u out=%u", (int)st, (unsigned)consumed, (unsigned)written);
        return false;
    }
    out[written] = '\0';
    *out_len = written;
    return true;
}

#define RAW_BUF_MAX 4096  /* deflate 后的响应体上限,48 条 entries 实测 1.5 KB */

/* 拉一次 URL,响应体(解压后)写进调用方提供的缓冲。成功返回 ESP_OK。 */
static esp_err_t http_get(const char *url, char *buf, size_t cap) {
    if (requests_cancelled()) return ESP_FAIL;
    char *raw = (char *)malloc(RAW_BUF_MAX);
    if (!raw) return ESP_ERR_NO_MEM;
    http_buf_t response = {raw, RAW_BUF_MAX, 0, false, false};
    raw[0] = '\0';
    esp_http_client_config_t config = {
        .url = url,
        .timeout_ms = 2000,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = receive_glucose,
        .user_data = &response,
        .is_async = true,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        free(raw);
        ESP_LOGW(TAG, "HTTP client init failed");
        return ESP_FAIL;
    }
    esp_http_client_set_header(client, "Accept-Encoding", "deflate");

    const int64_t deadline = esp_timer_get_time() + HTTP_TIMEOUT_MS * 1000LL;
    esp_err_t err = ESP_ERR_HTTP_EAGAIN;
    while (!requests_cancelled() && esp_timer_get_time() < deadline && !response.overflow) {
        err = esp_http_client_perform(client);
        if (err != ESP_ERR_HTTP_EAGAIN) break;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    const int status = esp_http_client_get_status_code(client);
    const bool complete = esp_http_client_is_complete_data_received(client);
    bool ok = err == ESP_OK && status == 200 && complete && response.used &&
              !response.overflow && !requests_cancelled();
    if (ok) {
        if (response.deflate) {
            size_t plain_len = 0;
            ok = inflate_body(raw, response.used, buf, cap, &plain_len);
            if (ok) {
                ESP_LOGI(TAG, "GET %s: %u -> %u bytes", strrchr(url, '/') + 1,
                         (unsigned)response.used, (unsigned)plain_len);
            }
        } else if (response.used < cap) {
            memcpy(buf, raw, response.used + 1);
        } else {
            ok = false;
        }
    }
    esp_http_client_cleanup(client);
    free(raw);
    if (!ok) {
        ESP_LOGW(TAG, "Nightscout request failed: HTTP=%d len=%u err=%d", status, (unsigned)response.used, (int)err);
        return status == 401 ? ESP_ERR_INVALID_RESPONSE : ESP_FAIL;
    }
    return ESP_OK;
}

/* 拼出 <base>/api/v1/<file>?count=N[&token=…] */
static void build_url(char *out, size_t cap, const home_glucose_config_t *cfg,
                      const char *file, int count) {
    if (cfg->token[0])
        snprintf(out, cap, "%s/api/v1/%s?count=%d&token=%s", cfg->url, file, count, cfg->token);
    else
        snprintf(out, cap, "%s/api/v1/%s?count=%d", cfg->url, file, count);
}

esp_err_t home_glucose_refresh(void) {
    home_glucose_config_t cfg;
    home_glucose_get_config(&cfg);
    if (!cfg.url[0]) return ESP_ERR_INVALID_STATE;

    char url[HOME_GLUCOSE_URL_MAX + HOME_GLUCOSE_TOKEN_MAX + 48];
    char *buf = (char *)malloc(ENTRIES_BUF_MAX);
    if (!buf) return ESP_ERR_NO_MEM;
    home_glucose_t next;
    home_glucose_get(&next);
    next.configured = true;
    next.has_delta = false;
    next.has_iob = next.has_cob = next.has_basal = false;

    build_url(url, sizeof(url), &cfg, "entries.json", HOME_GLUCOSE_CURVE_POINTS * 2);
    esp_err_t err = http_get(url, buf, ENTRIES_BUF_MAX);
    if (err == ESP_OK) err = glucose_parse(buf, &next);
    free(buf);

    if (err == ESP_OK) {
        /* 泵指标不是血糖的必需品:拉不到就保留旧的 has_* = false,面板显示 --。 */
        char *ds = (char *)malloc(DS_BUF_MAX);
        if (ds) {
            build_url(url, sizeof(url), &cfg, "devicestatus.json", 1);
            if (http_get(url, ds, DS_BUF_MAX) == ESP_OK) devicestatus_parse(ds, &next);
            free(ds);
        }
        portENTER_CRITICAL(&s_mux);
        s_state = next;
        s_version++;
        portEXIT_CRITICAL(&s_mux);
        ESP_LOGI(TAG, "Glucose: %u.%u mmol d=%d trend=%s pts=%u iob=%.2f cob=%.0f basal=%.2f",
                 next.mmol_x10 / 10, next.mmol_x10 % 10, next.has_delta ? (int)next.delta_x10 : 0,
                 home_glucose_trend_name(next.trend), (unsigned)next.curve_count,
                 next.has_iob ? next.iob : -1.0, next.has_cob ? next.cob : -1.0,
                 next.has_basal ? next.basal : -1.0);
    }

    portENTER_CRITICAL(&s_mux);
    s_last_attempt_us = esp_timer_get_time();  // 节流按"上次尝试"计,失败也不会立刻重试
    s_state.auth_failed = (err == ESP_ERR_INVALID_RESPONSE);
    portEXIT_CRITICAL(&s_mux);
    return err;
}

esp_err_t home_glucose_poll(void) {
    portENTER_CRITICAL(&s_mux);
    const bool configured = s_config.url[0];
    const int64_t last = s_last_attempt_us;
    portEXIT_CRITICAL(&s_mux);
    if (!configured) return ESP_ERR_INVALID_STATE;
    if (last && esp_timer_get_time() - last < (int64_t)HOME_GLUCOSE_INTERVAL_MS * 1000LL) return ESP_ERR_NOT_FINISHED;
    return home_glucose_refresh();
}

void home_glucose_resume(void) {
    portENTER_CRITICAL(&s_mux);
    s_requests_cancelled = false;
    s_last_attempt_us = 0;  // 返回首页后第一次 poll 立即拉,不等节流窗口
    portEXIT_CRITICAL(&s_mux);
}
