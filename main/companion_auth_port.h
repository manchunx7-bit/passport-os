// Platform hooks for companion_auth: random, HMAC-SHA256, X25519 and the
// persisted pairing blob. Firmware: companion_auth_port.cc (mbedTLS + NVS).
// Host tests provide their own implementation.
#pragma once

#include <stddef.h>
#include <stdint.h>

struct CauthPart {
    const void *data;
    size_t len;
};

bool cauth_random(uint8_t *out, size_t len);
bool cauth_hmac_sha256(const uint8_t *key, size_t key_len,
                       const CauthPart *parts, size_t n_parts, uint8_t out[32]);
// RFC 7748 X25519. The scalar is clamped internally.
bool cauth_x25519(const uint8_t scalar[32], const uint8_t point[32], uint8_t out[32]);

// Returns false when nothing is stored or the size differs.
bool cauth_store_load(void *blob, size_t len);
bool cauth_store_save(const void *blob, size_t len);
bool cauth_store_erase(void);
