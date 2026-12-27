#pragma once
#include <cstdio>
#define ESP_LOGI(tag, format, ...) std::printf("%s: " format "\n", tag, ##__VA_ARGS__)
#define ESP_LOGW ESP_LOGI
#define ESP_LOGE ESP_LOGI
