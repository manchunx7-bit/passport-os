#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "apps/app_base.h"

#ifdef __cplusplus
extern "C" {
#endif

// 设置 → 功能选择:逐个开关二级应用菜单里的功能。
// 上下键选择,短按中键切换显示/隐藏,长按中键返回设置。
// 改动立即生效并写入 NVS,隐藏只移除入口,应用数据保留。
bool feature_picker_open(void);
bool feature_picker_active(void);
void feature_picker_close(void);
void feature_picker_key(uint8_t btn, app_btn_event_t event);

#ifdef __cplusplus
}
#endif
