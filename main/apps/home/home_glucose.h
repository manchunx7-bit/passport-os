// 首页血糖面板:从 Nightscout 读取最近一条血糖(sgv/direction/date),
// 按用户设置的单位换算后显示。配置(地址/只读令牌/单位)存 NVS home_profile。
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HOME_GLUCOSE_URL_MAX 128    /* Nightscout 根地址,不含路径 */
#define HOME_GLUCOSE_TOKEN_MAX 64   /* 只读 api_token */
#define HOME_GLUCOSE_UNIT_MMOL 0
#define HOME_GLUCOSE_UNIT_MGDL 1
#define HOME_GLUCOSE_STALE_SECONDS 900  /* 15 分钟无新数据视为过期 */
#define HOME_GLUCOSE_INTERVAL_MS (2 * 60 * 1000) /* 2 分钟拉取一次 */
#define HOME_GLUCOSE_CURVE_POINTS 48 /* 4 小时 / 5 分钟一条 */

typedef struct {
    char url[HOME_GLUCOSE_URL_MAX];
    char token[HOME_GLUCOSE_TOKEN_MAX];
    uint8_t unit; /* HOME_GLUCOSE_UNIT_* */
} home_glucose_config_t;

typedef enum {
    HOME_GLUCOSE_TREND_NONE = 0,
    HOME_GLUCOSE_TREND_DOUBLE_UP,
    HOME_GLUCOSE_TREND_SINGLE_UP,
    HOME_GLUCOSE_TREND_FORTY_FIVE_UP,
    HOME_GLUCOSE_TREND_FLAT,
    HOME_GLUCOSE_TREND_FORTY_FIVE_DOWN,
    HOME_GLUCOSE_TREND_SINGLE_DOWN,
    HOME_GLUCOSE_TREND_DOUBLE_DOWN,
} home_glucose_trend_t;

typedef struct {
    bool valid;           /* 至少成功拉到过一次 */
    bool configured;      /* 地址非空 */
    bool auth_failed;     /* 最近一次拉取被站点拒绝(401):需要令牌或令牌错误 */
    uint16_t mmol_x10;    /* 显示值 ×10,已按单位换算(mg/dL 时为 mgdl_x10) */
    bool unit_mgdl;       /* 当前显示单位 */
    home_glucose_trend_t trend;
    uint32_t sample_epoch; /* Nightscout 该条数据的 date,秒 */
    uint32_t fetched_epoch; /* 设备最近一次成功拉取的时间,秒 */

    /* 与上一条读数的差,真值单位 mmol×10;无第二条读数时 has_delta 为 false */
    bool has_delta;
    int16_t delta_x10;

    /* 近 4 小时曲线:curve[0] 最旧,…,curve[curve_count-1] 最新。真值 mmol×10 */
    uint8_t curve_count;
    uint16_t curve[HOME_GLUCOSE_CURVE_POINTS];

    /* 泵指标,来自 Nightscout devicestatus;缺失时 has_* 为 false */
    bool has_iob;
    bool has_cob;
    bool has_basal;
    float iob;    /* 活性胰岛素 U */
    float cob;    /* 活性碳水 g */
    float basal;  /* 当前基础率 U/h */
} home_glucose_t;

/* 打开 NVS 读配置;未写入过的字段为空。 */
void home_glucose_init(void);

/* 线程安全读取配置。 */
void home_glucose_get_config(home_glucose_config_t *out);

/* 校验并保存配置。地址可为空(等于关闭面板);非空时补全 https:// 前缀。
 * 令牌只接受 [A-Za-z0-9_-];单位必须是 HOME_GLUCOSE_UNIT_*。 */
esp_err_t home_glucose_set_config(const home_glucose_config_t *in);

/* 面板当前状态。 */
void home_glucose_get(home_glucose_t *out);

/* 配置或数据变化时递增,UI 据此免轮询刷新。 */
uint32_t home_glucose_version(void);

/* 由首页任务调用:距上次尝试满 2 分钟且已配置时拉一次,阻塞数秒。
 * 不持 LVGL 锁。返回 ESP_OK 表示拉到了新数据。 */
esp_err_t home_glucose_poll(void);

/* 立即拉一次,忽略 2 分钟间隔(设置页保存后或首次进入首页)。 */
esp_err_t home_glucose_refresh(void);

/* 退出首页时调用,中断进行中的请求。 */
void home_glucose_cancel_requests(void);

/* 进入/返回首页时调用:重新允许请求、清掉节流基准并立即拉一次,
 * 使面板不会停在离开前的旧值。 */
void home_glucose_resume(void);

/* 趋势箭头名称,用于日志与 MCP。 */
const char *home_glucose_trend_name(home_glucose_trend_t trend);

#ifdef __cplusplus
}
#endif
