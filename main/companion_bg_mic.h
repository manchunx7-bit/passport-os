#pragma once

#include "apps/app_base.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Apps where on-demand background wireless mic can run without stealing audio or exhausting SRAM.
bool bg_mic_allowed_app(passport_app_id_t id);
bool bg_mic_active(void);
bool bg_mic_is_hw_ptt(void);

// Track recent Studio companion IP so Home UP long-press knows where to stream.
void bg_mic_note_pc_peer(uint32_t ipv4_net_order);
bool bg_mic_pc_recent(void);
void bg_mic_note_voice_ready(uint32_t ipv4_net_order, bool realtime);

// Start or renew an on-demand PC-triggered background mic lease. Returns nullptr on success, or error string.
const char *bg_mic_start_pc(uint32_t ipv4_net_order, uint16_t udp_port, uint32_t ttl_ms, bool wake_screen);

// Start hardware-triggered PTT from Home screen using recent PC peer. Returns true if started/promoted.
bool bg_mic_start_hw_ptt(void);

// Stop active background mic and release audio + sockets + buffers immediately.
void bg_mic_stop(bool drain);

// Enforce lease TTL, screen awake guard, and app/alarm conflict rules. Polled by input_task.
void bg_mic_tick(void);

#ifdef __cplusplus
}
#endif
