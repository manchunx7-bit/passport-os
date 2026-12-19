#pragma once

#include <stdbool.h>
#include <stdint.h>

#define COMPANION_UDP_PORT 33334

#ifdef __cplusplus
extern "C" {
#endif

// Polled from input_task; zero heap usage when idle and zero extra tasks.
void companion_api_poll(void);
// Called on input_task between screen bands and UDP datagrams.
bool companion_input_pending(void);
// Wait for UDP readability between console reads. Only input_task consumes packets.
bool companion_api_wait_readable(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
