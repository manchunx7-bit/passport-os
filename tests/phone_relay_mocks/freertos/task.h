#pragma once
#include "FreeRTOS.h"
inline void vTaskDelay(unsigned ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
inline void vTaskDelete(void *) {}
inline unsigned uxTaskGetStackHighWaterMark(void *) { return 0; }
inline int xTaskCreate(void (*entry)(void *), const char *, unsigned, void *arg, unsigned, void *) {
    std::thread(entry, arg).detach();
    return pdPASS;
}
