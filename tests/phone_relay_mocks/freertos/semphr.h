#pragma once
#include "FreeRTOS.h"
inline SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *s) { return s; }
inline SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *s) { s->given = true; return s; }
inline int xSemaphoreTake(SemaphoreHandle_t s, unsigned) {
    std::unique_lock<std::mutex> lock(s->mutex);
    s->cv.wait(lock, [&] { return s->given; });
    s->given = false;
    return pdTRUE;
}
inline void xSemaphoreGive(SemaphoreHandle_t s) {
    std::lock_guard<std::mutex> lock(s->mutex);
    s->given = true;
    s->cv.notify_one();
}
