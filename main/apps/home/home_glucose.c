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
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <time.h>

static const char *TAG = "home_glucose";

#define NVS_NAMESPACE "home_profile"
#define RESPONSE_MAX 768       /* 两条 entries 约 500 B */
#define HTTP_TIMEOUT_MS 20000
#define EPOCH_VALID_MIN 1700000000LL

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

/* entries.json 返回数组,每项 {"sgv":123,"date":1700000000000,"direction":"Flat",...}
 * 只取第一条;sgv 单位恒为 mg/dL。 */
static esp_err_t glucose_parse(const char *body) {
    cJSON *root = cJSON_Parse(body);
    if (!root) {
        ESP_LOGW(TAG, "JSON parse failed");
        return ESP_FAIL;
    }
    esp_err_t err = ESP_FAIL;
    if (!cJSON_IsArray(root) || cJSON_GetArraySize(root) == 0) {
        // 200 但没有条目:站点无数据、或未鉴权时被静默返回空集。不是网络错,不当成成功。
        ESP_LOGW(TAG, "Nightscout returned no entries");
        cJSON_Delete(root);
        return ESP_ERR_NOT_FOUND;
    }
    const cJSON *first = cJSON_GetArrayItem(root, 0);
    const cJSON *sgv = cJSON_GetObjectItemCaseSensitive(first, "sgv");
    const cJSON *date = cJSON_GetObjectItemCaseSensitive(first, "date");
    const cJSON *dir = cJSON_GetObjectItemCaseSensitive(first, "direction");
    if (cJSON_IsNumber(sgv) && isfinite(sgv->valuedouble) && sgv->valuedouble >= 20 && sgv->valuedouble <= 600) {
        home_glucose_t next = {0};
        next.valid = true;
        const double mgdl = sgv->valuedouble;
        portENTER_CRITICAL(&s_mux);
        next.unit_mgdl = s_config.unit == HOME_GLUCOSE_UNIT_MGDL;
        portEXIT_CRITICAL(&s_mux);
        /* 统一存 mmol×10 作为真值;mg/dL 显示时再换回去,避免两次换算累积误差 */
        next.mmol_x10 = (uint16_t)(mgdl / 18.016 * 10.0 + 0.5);
        next.trend = parse_direction(cJSON_IsString(dir) ? dir->valuestring : NULL);
        if (cJSON_IsNumber(date) && date->valuedouble > EPOCH_VALID_MIN * 1000.0)
            next.sample_epoch = (uint32_t)(date->valuedouble / 1000.0);
        const time_t now = time(NULL);
        next.fetched_epoch = now >= EPOCH_VALID_MIN ? (uint32_t)now : 0;
        next.configured = true;
        next.auth_failed = false;

        nvs_handle_t handle;
        if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) == ESP_OK) {
            nvs_set_u16(handle, "ns_value", next.mmol_x10);
            nvs_set_u8(handle, "ns_trend", (uint8_t)next.trend);
            nvs_set_u8(handle, "ns_mgdl", next.unit_mgdl);
            nvs_set_u32(handle, "ns_sample", next.sample_epoch);
            nvs_set_u32(handle, "ns_fetched", next.fetched_epoch);
            nvs_commit(handle);
            nvs_close(handle);
        }

        portENTER_CRITICAL(&s_mux);
        s_state = next;
        s_version++;
        portEXIT_CRITICAL(&s_mux);
        ESP_LOGI(TAG, "Glucose: %u.%u mmol trend=%s sample=%u", next.mmol_x10 / 10, next.mmol_x10 % 10,
                 home_glucose_trend_name(next.trend), (unsigned)next.sample_epoch);
        err = ESP_OK;
    } else {
        ESP_LOGW(TAG, "Glucose JSON missing/invalid sgv");
    }
    cJSON_Delete(root);
    return err;
}

typedef struct {
    char body[RESPONSE_MAX];
    size_t used;
    bool overflow;
} glucose_response_t;

static esp_err_t receive_glucose(esp_http_client_event_t *event) {
    glucose_response_t *response = event->user_data;
    if (event->event_id == HTTP_EVENT_ON_CONNECTED) {
        esp_http_client_set_timeout_ms(event->client, 500);
        ESP_LOGI(TAG, "Nightscout connected");
    }
    if (event->event_id != HTTP_EVENT_ON_DATA || event->data_len <= 0) return ESP_OK;
    if ((size_t)event->data_len > sizeof(response->body) - 1 - response->used) {
        response->overflow = true;
        return ESP_FAIL;
    }
    memcpy(response->body + response->used, event->data, (size_t)event->data_len);
    response->used += (size_t)event->data_len;
    return ESP_OK;
}

static esp_err_t fetch_entries(const char *url) {
    if (requests_cancelled()) return ESP_FAIL;
    glucose_response_t response = {0};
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
        ESP_LOGW(TAG, "HTTP client init failed");
        return ESP_FAIL;
    }
    const int64_t deadline = esp_timer_get_time() + HTTP_TIMEOUT_MS * 1000LL;
    esp_err_t err = ESP_ERR_HTTP_EAGAIN;
    while (!requests_cancelled() && esp_timer_get_time() < deadline && !response.overflow) {
        err = esp_http_client_perform(client);
        if (err != ESP_ERR_HTTP_EAGAIN) break;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    const int status = esp_http_client_get_status_code(client);
    const bool complete = esp_http_client_is_complete_data_received(client);
    const bool ok = err == ESP_OK && status == 200 && complete && response.used &&
                    !response.overflow && !requests_cancelled();
    esp_http_client_cleanup(client);
    if (!ok) {
        ESP_LOGW(TAG, "Nightscout request failed: HTTP=%d len=%u err=%d", status, (unsigned)response.used, (int)err);
        return status == 401 ? ESP_ERR_INVALID_RESPONSE : ESP_FAIL;
    }
    response.body[response.used] = '\0';
    return glucose_parse(response.body);
}

esp_err_t home_glucose_refresh(void) {
    home_glucose_config_t cfg;
    home_glucose_get_config(&cfg);
    if (!cfg.url[0]) return ESP_ERR_INVALID_STATE;
    // 令牌可空:站点未开鉴权时不拼 token 参数(部分站点把空 token 视为无效)。
    char url[HOME_GLUCOSE_URL_MAX + HOME_GLUCOSE_TOKEN_MAX + 48];
    if (cfg.token[0]) snprintf(url, sizeof(url), "%s/api/v1/entries.json?count=1&token=%s", cfg.url, cfg.token);
    else snprintf(url, sizeof(url), "%s/api/v1/entries.json?count=1", cfg.url);
    esp_err_t err = fetch_entries(url);
    portENTER_CRITICAL(&s_mux);
    s_last_attempt_us = esp_timer_get_time();  // 节流按"上次尝试"计,失败也不会立刻重试
    s_state.auth_failed = (err == ESP_ERR_INVALID_RESPONSE);
    if (err == ESP_OK) s_state.auth_failed = false;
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
