// WeType remote: UP (or the PC hotkey via pc.ptt) records, DOWN sends Enter after recognition.
#include "app_state.h"
#include <stdio.h>
#include <string.h>

#define PC_STATUS_TIMEOUT_MS 3500u
#define UP_PRESS_MAX_MV 400u
// AUTO 模式:松手后等 CLICK/LONG 判定,超时才按"按住"收尾。按键组件先报
// PRESS_UP 再报 SINGLE_CLICK,顺序不作保证,所以不能在该边沿立刻结束。
#define AUTO_RELEASE_GRACE_MS 300u
static void emit(app_action_t *out, uint8_t *n, app_action_type_t type) {
    if (*n < APP_ACT_MAX) out[(*n)++] = (app_action_t){ .type = type };
}
static void end_voice(app_state_t *s, uint64_t now, bool cancel, app_action_t *out, uint8_t *n) {
    if (s->state != APP_ST_LISTENING) return;
    emit(out, n, cancel ? APP_ACT_STREAM_CANCEL : APP_ACT_STREAM_STOP);
    emit(out, n, APP_ACT_SEND_VOICE_END);
    s->state = APP_ST_READY;
    s->state_since_ms = now;
    s->stream_started = false;
    s->pc_ptt = false;
    s->net_busy = false;
    s->session_auto = false;
    s->auto_release_ms = 0;
}
static bool start_voice(app_state_t *s, uint64_t now, bool from_pc, app_action_t *out, uint8_t *n) {
    if (s->state != APP_ST_READY || !s->link_up || !s->pc_ready) return false;
    s->state = APP_ST_LISTENING;
    s->state_since_ms = now;
    s->stream_started = true;
    const bool auto_mode = !from_pc && s->voice_mode == APP_VOICE_MODE_AUTO;
    s->session_tap = !from_pc && (s->voice_mode == APP_VOICE_MODE_TAP || s->tap_mode) && !auto_mode;
    s->session_auto = auto_mode;
    s->auto_release_ms = 0;
    s->pc_ptt = from_pc;
    s->pc_ptt_ms = now;
    s->toast_until_ms = 0;
    emit(out, n, APP_ACT_SEND_VOICE_START);
    emit(out, n, APP_ACT_STREAM_START);
    if (from_pc) emit(out, n, APP_ACT_UI_SCREEN_ON);
    return true;
}
void app_state_init(app_state_t *s) {
    memset(s, 0, sizeof(*s));
    s->state = APP_ST_READY;
    s->screen_on = s->panel_on = true;
}
void app_state_snapshot(const app_state_t *s, uint64_t now, app_ui_snapshot_t *snap) {
    memset(snap, 0, sizeof(*snap));
    snap->state = s->state;
    snap->link_up = s->link_up;
    snap->pc_ready = s->pc_ready;
    snap->init_failed = s->init_failed;
    snap->screen_on = s->screen_on;
    snap->panel_on = s->panel_on;
    snap->net_busy = s->net_busy;
    snap->tap_mode = s->state == APP_ST_LISTENING ? s->session_tap : s->tap_mode;
    snap->voice_mode = s->voice_mode;
    snap->pc_ptt = s->state == APP_ST_LISTENING && s->pc_ptt;
    snap->elapsed_ms = (uint32_t)(now - s->state_since_ms);
    snprintf(snap->link_name, sizeof(snap->link_name), "WiFi");
    if (now < s->toast_until_ms) snprintf(snap->toast, sizeof(snap->toast), "%s", s->toast);
}
void app_state_reduce(app_state_t *s, const app_event_t *ev, uint64_t now, app_action_t *out, uint8_t *n) {
    *n = 0;
    if (ev->type == APP_EV_INIT_FAILED) {
        end_voice(s, now, true, out, n);
        s->init_failed = true;
        s->link_up = s->pc_ready = false;
        return;
    }
    // Late beacons/status/keys cannot revive a failed local session.
    if (s->init_failed) return;
    switch (ev->type) {
    case APP_EV_LINK_UP: s->link_up = true; break;
    case APP_EV_LINK_DOWN:
        s->link_up = s->pc_ready = false;
        s->pc_status_ms = 0;
        s->pc_ptt_need_release = false;
        end_voice(s, now, true, out, n);
        break;
    case APP_EV_PC_STATUS:
        s->pc_status_ms = now;
        s->pc_ready = ev->u.pc_status.audio_ready && ev->u.pc_status.hotkey_ready;
        if (!s->pc_ready) end_voice(s, now, true, out, n);
        break;
    case APP_EV_KEY_PRESS:
        // ADC guard rejects cross-key ghosts. A fresh press is required after failures.
        if (ev->u.key.btn != APP_BTN_UP || ev->u.key.mv > UP_PRESS_MAX_MV || s->tap_key_down) break;
        if (s->state == APP_ST_LISTENING && (s->pc_ptt || s->session_tap)) {
            s->tap_key_down = true;
            if (s->pc_ptt) s->pc_ptt_need_release = true;
            end_voice(s, now, false, out, n);
        } else if (start_voice(s, now, false, out, n)) {
            s->tap_key_down = s->session_tap;
            s->auto_release_ms = 0;
        }
        break;
    case APP_EV_KEY_RELEASE:
    case APP_EV_KEY_LONG_UP:
        // The PC hotkey owns its own session; a stray UP release must not cut it.
        if (ev->u.key.btn == APP_BTN_UP) {
            s->tap_key_down = false;
            if (s->session_auto && s->state == APP_ST_LISTENING && !s->pc_ptt) {
                // AUTO: hold the decision until CLICK (short → latch) or the grace
                // window expires (treat as a hold and stop now).
                s->auto_release_ms = now;
            } else if (!s->pc_ptt && !s->session_tap) {
                end_voice(s, now, false, out, n);
            }
        }
        break;
    case APP_EV_KEY_LONG:
        // AUTO: reached the long-press threshold, so this gesture is "hold".
        if (ev->u.key.btn == APP_BTN_UP) {
            s->session_auto = false;
            s->auto_release_ms = 0;
        }
        break;
    case APP_EV_PC_PTT:
        // PC keyboard hotkey held: open/renew; released: stop. A device-key
        // session is never taken over or ended by the PC.
        if (ev->u.pc_ptt.active) {
            if (s->state == APP_ST_LISTENING && s->pc_ptt) s->pc_ptt_ms = now;
            else if (!s->pc_ptt_need_release) start_voice(s, now, true, out, n);
        } else {
            s->pc_ptt_need_release = false;
            if (s->pc_ptt) end_voice(s, now, false, out, n);
        }
        break;
    case APP_EV_KEY_CLICK:
        // CLICK is emitted once on a short press. Never send while still recording
        // or after the PC heartbeat expires. Release ADC readings are not key IDs.
        if (ev->u.key.btn == APP_BTN_UP && s->session_auto &&
            s->state == APP_ST_LISTENING && !s->pc_ptt) {
            // AUTO short press: latch the session and tell the companion to inject a
            // tap instead of a held key.
            s->session_auto = false;
            s->session_tap = true;
            s->auto_release_ms = 0;
            emit(out, n, APP_ACT_SEND_VOICE_LATCH);
            break;
        }
        if (ev->u.key.btn == APP_BTN_DOWN && s->state == APP_ST_READY &&
            s->link_up && s->pc_ready) {
            out[(*n)++] = (app_action_t){.type = APP_ACT_SEND_KEY_ACTION,
                .u.key_action.action = APP_KEY_ENTER};
            snprintf(s->toast, sizeof(s->toast), "已发送回车");
            s->toast_until_ms = now + 1500;
        }
        break;
    case APP_EV_AUDIO_ERROR:
        end_voice(s, now, true, out, n);
        snprintf(s->toast, sizeof(s->toast), "麦克风异常，请重试");
        s->toast_until_ms = now + 4000;
        break;
    case APP_EV_AUDIO_DROP_START: s->net_busy = s->state == APP_ST_LISTENING; break;
    case APP_EV_AUDIO_DROP_END: s->net_busy = false; break;
    case APP_EV_SILENCE_STOP:
        // Device-side VAD gave up on this utterance; close it like a release.
        if (s->state == APP_ST_LISTENING) {
            end_voice(s, now, false, out, n);
            snprintf(s->toast, sizeof(s->toast), "静音自动结束");
            s->toast_until_ms = now + 2000;
        }
        break;
    case APP_EV_TICK:
        if (s->session_auto && s->auto_release_ms &&
            now - s->auto_release_ms >= AUTO_RELEASE_GRACE_MS) {
            s->session_auto = false;
            s->auto_release_ms = 0;
            end_voice(s, now, false, out, n);
        }
        if (s->pc_ready && now - s->pc_status_ms > PC_STATUS_TIMEOUT_MS) {
            s->pc_ready = false;
            end_voice(s, now, true, out, n);
        }
        // Missing renewals mean the release datagram was lost or the PC side
        // stalled: close the microphone instead of streaming indefinitely.
        if (s->state == APP_ST_LISTENING && s->pc_ptt &&
            now - s->pc_ptt_ms > APP_PC_PTT_TIMEOUT_MS) {
            end_voice(s, now, false, out, n);
        }
        if (s->state == APP_ST_LISTENING && now - s->state_since_ms >= APP_PTT_MAX_TALK_MS) {
            const bool from_pc = s->pc_ptt;
            end_voice(s, now, false, out, n);
            // Like the device key, a PC hold needs a fresh press after the cap.
            s->pc_ptt_need_release = from_pc;
            snprintf(s->toast, sizeof(s->toast), from_pc ? "已暂停，请松开热键" : "已暂停，请松开上键");
            s->toast_until_ms = now + 4000;
        }
        break;
    case APP_EV_TIME_SET:
        out[(*n)++] = (app_action_t){.type = APP_ACT_TIME_SET, .u.time_set.epoch = ev->u.time_set.epoch};
        break;
    default:
        // No clear, approval or transcript. Registry owns exit and sleep.
        break;
    }
}
