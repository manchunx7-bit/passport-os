// Pure reducer for the hardware microphone / PC hotkey controller.
#pragma once
#include "app_types.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    app_stage_t state;
    bool link_up;
    bool pc_ready;
    bool init_failed;
    bool net_busy;
    bool screen_on;
    bool panel_on;
    bool stream_started;
    bool tap_mode;          // Device preference for the next recording.
    uint8_t voice_mode;     // app_voice_mode_t: 0 hold / 1 tap / 2 auto
    bool session_tap;       // Latched until the current recording ends.
    bool session_auto;      // AUTO 模式会话,松手后等 CLICK/LONG 再决定
    uint64_t auto_release_ms; // AUTO 模式松手时刻(0 = 未松手);超宽限即按"按住"收尾
    bool tap_key_down;      // Suppress repeated PRESS for one physical gesture.
    bool pc_ptt;            // 当前录音由电脑热键(pc.ptt)发起,需持续续期
    uint64_t pc_ptt_ms;     // 最近一次 pc.ptt active=true 的时刻
    bool pc_ptt_need_release; // 电脑热键达到最长时长后,须先松开(active=false)才能再开
    uint64_t pc_status_ms;
    uint64_t state_since_ms;
    uint64_t toast_until_ms;
    char toast[APP_TOAST_MAX];
} app_state_t;
void app_state_init(app_state_t *s);
void app_state_reduce(app_state_t *s, const app_event_t *ev,
                      uint64_t now_ms, app_action_t *out, uint8_t *out_n);
void app_state_snapshot(const app_state_t *s, uint64_t now_ms, app_ui_snapshot_t *snap);
#ifdef __cplusplus
}
#endif
