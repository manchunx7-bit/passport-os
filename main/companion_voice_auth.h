#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Wire format: payload | little-endian counter (4 bytes) | HMAC tag (16 bytes).
#define VOICE_AUTH_TRAILER 20
int voice_auth_active(uint32_t ip, int64_t now_ms);
size_t voice_auth_seal(uint32_t ip, int64_t now_ms, uint8_t *packet, size_t len, size_t capacity);
size_t voice_auth_open(uint32_t ip, int64_t now_ms, const uint8_t *packet, size_t len);
#ifdef __cplusplus
}
#endif
