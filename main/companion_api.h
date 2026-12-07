#pragma once

#include <stdint.h>

#define COMPANION_UDP_PORT 33334

#ifdef __cplusplus
extern "C" {
#endif

// Polled from input_task; zero heap usage when idle and zero extra tasks.
void companion_api_poll(void);

#ifdef __cplusplus
}
#endif
