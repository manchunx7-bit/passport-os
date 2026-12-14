#pragma once
#include <cstdio>
#define ESP_LOGI(tag, ...) ((void)tag)
#define ESP_LOGW(tag, ...) (std::printf("W %s: ", tag), std::printf(__VA_ARGS__), std::printf("\n"))
