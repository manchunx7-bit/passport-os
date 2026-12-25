#pragma once

#include "apps/app_base.h"

#ifdef __cplusplus
extern "C" {
#endif

// 初始化应用注册表
void app_registry_init(void);

// 获取应用数量（不含 Launcher）
size_t app_registry_get_count(void);

uint32_t app_registry_manageable_mask(void);
uint32_t app_registry_disabled_mask(void);
// Returns nullptr on success, otherwise a companion error code.
const char *app_registry_set_enabled(passport_app_id_t id, bool enabled);

// 获取指定索引的应用描述
const passport_app_t *app_registry_get_by_index(size_t index);

// 获取指定 ID 的应用描述(包含已关闭的可选应用)
const passport_app_t *app_registry_get_by_id(passport_app_id_t id);

// 插件开关:可开关应用的状态由描述符默认值 + NVS 决定。
bool app_registry_enabled(passport_app_id_t id);
// 恢复所有可开关应用的默认状态;设置页"恢复默认"调用。
bool app_registry_reset_toggles(void);
// 可在"设置-应用开关"中管理的应用(设置本身常驻,不在此列表)。
size_t app_registry_toggle_count(void);
const passport_app_t *app_registry_get_toggleable(size_t index);

// 设备控制可打开的应用(已启用且 openable,不含隐藏配网页)。
size_t app_registry_openable_count(void);
const passport_app_t *app_registry_get_openable(size_t index);
const char *app_registry_key(passport_app_id_t id);

// 获取当前处于前台激活的应用 ID
passport_app_id_t app_registry_get_active(void);
// True while another navigation is already retiring or starting an app.
bool app_registry_switch_pending(void);
// Accept a companion conversation request. False if navigation is busy.
bool app_registry_request_xiaozhi_conversation(void);
bool app_registry_end_xiaozhi_conversation(void);
const char *app_registry_xiaozhi_status(bool *can_end);
bool app_registry_request_remote_switch(passport_app_id_t id);
// A null media URL selects NetEase. An accepted request restarts the current
// music app through its normal worker shutdown and shared-workspace handoff.
const char *app_registry_request_music(const char *media_url, const char *title,
                                      const char *artist, int duration_seconds);

// 开机时调用一次:若上次是为进入重型应用而软重启,返回该应用 ID(否则
// APP_ID_COUNT)。记录读后即清除。
passport_app_id_t app_registry_take_clean_launch(void);

// 切换前台应用（若传入 APP_ID_LAUNCHER 则返回主菜单）
void app_registry_switch_to(passport_app_id_t id);
// Run from the input task's full-size stack, never from sys_mon or LVGL.
void app_registry_process_pending_switch(void);
// Back from manual phone setup returns to its Settings row. First-run setup returns home.
passport_app_id_t app_registry_setup_back_target(void);
// Phone setup's background completion must not override a user shortcut.
void app_registry_complete_setup(void);

// 全局按键统一分发（双击 OK 打开小智、长按返回与熄屏唤醒保护）
void app_registry_dispatch_key(uint8_t btn, app_btn_event_t event, uint16_t mv);

// 由系统心跳调用；统一处理跨 App 的息屏，不额外创建常驻任务。
void app_registry_tick(void);
void app_registry_set_screen_timeout(uint16_t seconds);
uint16_t app_registry_get_screen_timeout(void);
bool app_registry_screen_is_on(void);
// Screen off and the foreground app is not streaming (radio/music/voice/Xiaozhi/
// Muse): background polling may slow down without anyone noticing.
bool app_registry_background_idle(void);
void app_registry_log_display_state(void);

// 活动(app 活动)续期:非按键驱动的应用(如声控游戏)在持续运行时调用,
// 抑制息屏计时。只刷新计时,不会点亮已熄灭的屏幕。
void app_registry_keep_awake(void);

// 立即走一遍自动熄屏流程(DISPOFF+SLPIN,暂停 LVGL 刷新,释放常亮锁),
// 但不停 Wi-Fi / 提醒服务 —— 待机用。任意键唤醒照旧。
void app_registry_blank_now(void);
// Caller holds LVGL lock. Wake without switching apps; false during handoff.
bool app_registry_wake_for_notice(void);
// May be called from a worker. The registry services this on its next UI tick.
void app_registry_request_wake(void);
// Caller holds LVGL lock. Never wait for the lifecycle lock or seize audio.
bool app_registry_sound_notice(void);

#ifdef __cplusplus
}
#endif
