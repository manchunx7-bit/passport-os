#pragma once
enum esp_reset_reason_t { ESP_RST_POWERON, ESP_RST_SW };
inline esp_reset_reason_t reset_reason = ESP_RST_POWERON;
inline esp_reset_reason_t esp_reset_reason() { return reset_reason; }
inline unsigned esp_get_free_heap_size() { return 50000; }
inline unsigned esp_get_minimum_free_heap_size() { return 40000; }
