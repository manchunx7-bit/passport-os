#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "apps/app_base.h"

#ifdef __cplusplus
extern "C" {
#endif

// 初始化 Launcher UI 资源
void launcher_ui_init(void);

// 显示 Launcher 主界面（隐藏子应用界面）
void launcher_ui_show(void);
// Select the card of the app the user is coming back from (no-op if absent).
void launcher_ui_select(passport_app_id_t id);
void launcher_ui_refresh_apps(void);

// 隐藏 Launcher 主界面（进入子应用前调用）
void launcher_ui_hide(void);

// The registry holds the LVGL lock for arrow clicks only. OK can switch apps.
void launcher_ui_on_key(uint8_t btn, app_btn_event_t event);

// 更新状态栏信息（电池、时间）
void launcher_ui_update_status(void);

#ifdef __cplusplus
}
#endif
