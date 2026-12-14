#pragma once
#include "freertos/FreeRTOS.h"
// The snapshot task runs inline in the test; vTaskDelete then returns.
extern int mock_tasks;
inline int xTaskCreate(void (*fn)(void *), const char *, unsigned, void *arg, unsigned, TaskHandle_t *) {
    ++mock_tasks;
    fn(arg);
    return pdPASS;
}
inline void vTaskDelete(TaskHandle_t) {}
