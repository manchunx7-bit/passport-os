#pragma once
// Host stand-in: real threads and semaphores, 1 ms ticks.
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY ~0u
#define pdPASS 1
#define pdTRUE 1
struct StaticSemaphore_t { std::mutex mutex; std::condition_variable cv; bool given = false; };
using SemaphoreHandle_t = StaticSemaphore_t *;
