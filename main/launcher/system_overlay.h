// System-wide notices drawn on LVGL's top layer, above whichever app is in
// front: pocket-lock hints, low battery and power-off messages.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Show text in a centered card. ms == 0 keeps it until hidden or replaced.
// Takes the (recursive) LVGL lock itself; callers may already hold it.
void system_overlay_show(const char *text, uint32_t ms);
void system_overlay_hide(void);
// Returns false when the LVGL lock was busy and the badge was not updated (caller retries).
// 收音指示:状态栏右上角、电池右侧的一个小圆点。环境收音时闪烁,按住说话时常亮。
bool system_overlay_mic_badge(bool active, bool hw_ptt);

#ifdef __cplusplus
}
#endif
