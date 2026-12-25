#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
bool settings_save_alert_volume(bool reminder, uint8_t percent);
uint8_t settings_get_alert_volume(bool reminder);
// Writes a volume still waiting for its deferred save (before power off/restart).
void settings_flush_pending(void);
#ifdef __cplusplus
}
#endif
