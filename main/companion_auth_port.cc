#include "companion_auth_port.h"

#include "esp_log.h"
#include "esp_random.h"
#include "mbedtls/bignum.h"
#include "mbedtls/ecp.h"
#include "mbedtls/md.h"
#include "nvs.h"

#include <cstring>

namespace {

constexpr const char *TAG = "companion_auth";
constexpr char kNamespace[] = "comp_auth";
constexpr char kKey[] = "pairs";

int fill_random(void *, unsigned char *out, size_t len) {
    esp_fill_random(out, len);
    return 0;
}

}  // namespace

bool cauth_random(uint8_t *out, size_t len) {
    esp_fill_random(out, len);
    return true;
}

bool cauth_hmac_sha256(const uint8_t *key, size_t key_len,
                       const CauthPart *parts, size_t n_parts, uint8_t out[32]) {
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!info) return false;
    mbedtls_md_context_t ctx;
    mbedtls_md_init(&ctx);
    bool ok = mbedtls_md_setup(&ctx, info, 1) == 0 &&
              mbedtls_md_hmac_starts(&ctx, key, key_len) == 0;
    for (size_t i = 0; ok && i < n_parts; ++i) {
        if (parts[i].len) {
            ok = mbedtls_md_hmac_update(&ctx, static_cast<const unsigned char *>(parts[i].data),
                                        parts[i].len) == 0;
        }
    }
    ok = ok && mbedtls_md_hmac_finish(&ctx, out) == 0;
    mbedtls_md_free(&ctx);
    return ok;
}

bool cauth_x25519(const uint8_t scalar[32], const uint8_t point[32], uint8_t out[32]) {
    uint8_t k[32];
    std::memcpy(k, scalar, sizeof(k));
    k[0] &= 248;
    k[31] &= 127;
    k[31] |= 64;

    mbedtls_ecp_group grp;
    mbedtls_mpi d;
    mbedtls_ecp_point p;
    mbedtls_ecp_point r;
    mbedtls_ecp_group_init(&grp);
    mbedtls_mpi_init(&d);
    mbedtls_ecp_point_init(&p);
    mbedtls_ecp_point_init(&r);
    size_t olen = 0;
    // Montgomery curves use little-endian X-only encoding (RFC 7748) in both
    // read_binary and write_binary; read_binary also clears the top bit.
    const bool ok = mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_CURVE25519) == 0 &&
                    mbedtls_mpi_read_binary_le(&d, k, sizeof(k)) == 0 &&
                    mbedtls_ecp_point_read_binary(&grp, &p, point, 32) == 0 &&
                    mbedtls_ecp_mul(&grp, &r, &d, &p, fill_random, nullptr) == 0 &&
                    mbedtls_ecp_point_write_binary(&grp, &r, MBEDTLS_ECP_PF_UNCOMPRESSED,
                                                   &olen, out, 32) == 0 &&
                    olen == 32;
    mbedtls_ecp_point_free(&r);
    mbedtls_ecp_point_free(&p);
    mbedtls_mpi_free(&d);
    mbedtls_ecp_group_free(&grp);
    volatile uint8_t *vk = k;
    for (size_t i = 0; i < sizeof(k); ++i) vk[i] = 0;
    if (!ok) ESP_LOGW(TAG, "X25519 failed");
    return ok;
}

bool cauth_store_load(void *blob, size_t len) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) return false;
    size_t got = len;
    const esp_err_t err = nvs_get_blob(h, kKey, blob, &got);
    nvs_close(h);
    return err == ESP_OK && got == len;
}

bool cauth_store_save(const void *blob, size_t len) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = nvs_set_blob(h, kKey, blob, len);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) ESP_LOGW(TAG, "save pairings failed: %s", esp_err_to_name(err));
    return err == ESP_OK;
}

bool cauth_store_erase(void) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return true;  // nothing stored
    esp_err_t err = nvs_erase_key(h, kKey);
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err == ESP_OK;
}
