#include "muse_tls_memory.h"
#include "bsp_audio_workspace.h"
#include "mbedtls/esp_mbedtls_dynamic.h"
#include "mbedtls/platform_util.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <atomic>
#include <cstddef>
#include <cstring>
#include <limits>

// The IDF 5.5.3 RX reservation for an 8192-byte content limit needs 8866
// bytes including its metadata. Keep the SDK responsible for all headers,
// offsets and destruction; only supply storage during that one public call.
// Since rc.71 the content limit is 16384 (QQ Music records), a 17058-byte
// reservation that the 9 KiB slot cannot hold. It then comes from the heap,
// once, right after the handshake while the heap is still unfragmented; the
// slot is not enlarged because static SRAM has no 8 KiB to spare.
namespace {
namespace netbuf = audio_workspace::network_buffer;
std::atomic<TaskHandle_t> reserving_task{nullptr};
}

extern "C" void *__real_esp_mbedtls_mem_calloc(size_t count, size_t size);
extern "C" void __real_esp_mbedtls_mem_free(void *ptr);

extern "C" void *__wrap_esp_mbedtls_mem_calloc(size_t count, size_t size) {
    const auto owner = reserving_task.load();
    if (owner && owner == xTaskGetCurrentTaskHandle()) {
        if (!count || !size || count > std::numeric_limits<size_t>::max() / size) return nullptr;
        if (count * size > sizeof(netbuf::storage) || !netbuf::acquire(netbuf::Use::MuseTls))
            return __real_esp_mbedtls_mem_calloc(count, size);
        std::memset(netbuf::storage, 0, sizeof(netbuf::storage));
        return netbuf::storage;
    }
    return __real_esp_mbedtls_mem_calloc(count, size);
}

extern "C" void __wrap_esp_mbedtls_mem_free(void *ptr) {
    if (ptr == netbuf::storage) {
        // Keep the slot owned until secret record contents are erased.
        mbedtls_platform_zeroize(netbuf::storage, sizeof(netbuf::storage));
        netbuf::release(netbuf::Use::MuseTls);
        return;
    }
    __real_esp_mbedtls_mem_free(ptr);
}

esp_err_t muse_tls_reserve_rx(mbedtls_ssl_context *ssl) {
    if (!ssl) return ESP_ERR_INVALID_STATE;
    TaskHandle_t empty = nullptr;
    if (!reserving_task.compare_exchange_strong(empty, xTaskGetCurrentTaskHandle()))
        return ESP_ERR_INVALID_STATE;
    const esp_err_t result = esp_mbedtls_dynamic_set_rx_buf_static(ssl);
    reserving_task.store(nullptr);
    return result;
}
