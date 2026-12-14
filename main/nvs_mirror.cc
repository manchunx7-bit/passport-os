#include "nvs_mirror.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifndef NVS_MIRROR_DIR
#define NVS_MIRROR_DIR "/storage"
#endif

extern "C" void home_profile_storage_prepare(void);  // mounts the storage partition

namespace {
const char *const TAG = "nvs_mirror";
constexpr char kPath[] = NVS_MIRROR_DIR "/nvs_mirror.bin";
constexpr char kTmpPath[] = NVS_MIRROR_DIR "/nvs_mirror.tmp";
constexpr char kSentinelNs[] = "nvs_mirror";
constexpr char kSentinelKey[] = "armed";
constexpr uint32_t kMagic = 0x314d564e;  // "NVM1"
constexpr size_t kMaxFile = 32 * 1024;
constexpr size_t kMaxValue = 4096;

// Only what a user configures by hand. The profile namespace also caches the
// weather every 15 minutes, which must not churn the mirror.
const char *const kProfileKeys[] = {"name", "signature", "city", "country_code", "region", "lat", "lon",
                                    "address", "cards_v1", "portrait_v2", "radio_city", nullptr};
struct Space {
    const char *name;
    const char *const *keys;  // nullptr: the whole namespace
};
const Space kSpaces[] = {{"home_profile", kProfileKeys}, {"wifi", nullptr}, {"passport_muse", nullptr}};
constexpr unsigned kSpaceCount = sizeof(kSpaces) / sizeof(kSpaces[0]);

bool wanted(const Space &space, const char *key) {
    if (!space.keys) return true;
    for (auto k = space.keys; *k; ++k)
        if (!std::strcmp(*k, key)) return true;
    return false;
}

size_t int_size(nvs_type_t type) {
    switch (type) {
    case NVS_TYPE_U8: case NVS_TYPE_I8: return 1;
    case NVS_TYPE_U16: case NVS_TYPE_I16: return 2;
    case NVS_TYPE_U32: case NVS_TYPE_I32: return 4;
    case NVS_TYPE_U64: case NVS_TYPE_I64: return 8;
    default: return 0;
    }
}

uint32_t crc32(uint32_t crc, const void *data, size_t len) {
    auto p = static_cast<const uint8_t *>(data);
    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

struct Entry {
    uint8_t space;
    nvs_type_t type;
    char key[NVS_KEY_NAME_MAX_SIZE];
};

// Sorted, so an unchanged store always serialises to the same bytes.
std::vector<Entry> collect() {
    std::vector<Entry> out;
    for (unsigned s = 0; s < kSpaceCount; ++s) {
        nvs_iterator_t it = nullptr;
        esp_err_t err = nvs_entry_find(NVS_DEFAULT_PART_NAME, kSpaces[s].name, NVS_TYPE_ANY, &it);
        while (err == ESP_OK && it) {
            nvs_entry_info_t info;
            if (nvs_entry_info(it, &info) == ESP_OK && wanted(kSpaces[s], info.key)) {
                Entry e{static_cast<uint8_t>(s), info.type, {}};
                std::snprintf(e.key, sizeof(e.key), "%s", info.key);
                out.push_back(e);
            }
            err = nvs_entry_next(&it);
        }
        nvs_release_iterator(it);
    }
    std::sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) {
        return a.space != b.space ? a.space < b.space : std::strcmp(a.key, b.key) < 0;
    });
    return out;
}

bool read_value(nvs_handle_t h, const Entry &e, std::vector<uint8_t> &value) {
    if (const size_t n = int_size(e.type)) {
        uint64_t v = 0;
        esp_err_t err;
        switch (e.type) {
        case NVS_TYPE_U8: err = nvs_get_u8(h, e.key, reinterpret_cast<uint8_t *>(&v)); break;
        case NVS_TYPE_I8: err = nvs_get_i8(h, e.key, reinterpret_cast<int8_t *>(&v)); break;
        case NVS_TYPE_U16: err = nvs_get_u16(h, e.key, reinterpret_cast<uint16_t *>(&v)); break;
        case NVS_TYPE_I16: err = nvs_get_i16(h, e.key, reinterpret_cast<int16_t *>(&v)); break;
        case NVS_TYPE_U32: err = nvs_get_u32(h, e.key, reinterpret_cast<uint32_t *>(&v)); break;
        case NVS_TYPE_I32: err = nvs_get_i32(h, e.key, reinterpret_cast<int32_t *>(&v)); break;
        case NVS_TYPE_U64: err = nvs_get_u64(h, e.key, &v); break;
        default: err = nvs_get_i64(h, e.key, reinterpret_cast<int64_t *>(&v)); break;
        }
        if (err != ESP_OK) return false;
        value.assign(reinterpret_cast<uint8_t *>(&v), reinterpret_cast<uint8_t *>(&v) + n);  // little endian
        return true;
    }
    size_t len = 0;
    const bool str = e.type == NVS_TYPE_STR;
    if (!str && e.type != NVS_TYPE_BLOB) return false;
    if ((str ? nvs_get_str(h, e.key, nullptr, &len) : nvs_get_blob(h, e.key, nullptr, &len)) != ESP_OK ||
        len > kMaxValue)
        return false;
    value.resize(len);
    return (str ? nvs_get_str(h, e.key, reinterpret_cast<char *>(value.data()), &len)
                : nvs_get_blob(h, e.key, value.data(), &len)) == ESP_OK && len == value.size();
}

// Record: space, type, key length, key, value length (LE u16), value.
template <typename Sink>
bool serialise(const std::vector<Entry> &entries, Sink &&sink) {
    nvs_handle_t h = 0;
    int open = -1;
    std::vector<uint8_t> value;
    bool ok = true;
    for (const auto &e : entries) {
        if (open != e.space) {
            if (open >= 0) nvs_close(h);
            open = -1;
            if (nvs_open(kSpaces[e.space].name, NVS_READONLY, &h) != ESP_OK) { ok = false; break; }
            open = e.space;
        }
        if (!read_value(h, e, value)) continue;  // vanished since collect(): skip
        const uint8_t key_len = static_cast<uint8_t>(std::strlen(e.key));
        const uint8_t head[3] = {e.space, static_cast<uint8_t>(e.type), key_len};
        const uint8_t size[2] = {static_cast<uint8_t>(value.size()), static_cast<uint8_t>(value.size() >> 8)};
        if (!sink(head, 3) || !sink(e.key, key_len) || !sink(size, 2) || !sink(value.data(), value.size())) {
            ok = false;
            break;
        }
    }
    if (open >= 0) nvs_close(h);
    return ok;
}

void put_u32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i)); }
uint32_t get_u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }

bool sentinel_present() {
    nvs_handle_t h;
    if (nvs_open(kSentinelNs, NVS_READONLY, &h) != ESP_OK) return false;
    uint8_t v = 0;
    const bool present = nvs_get_u8(h, kSentinelKey, &v) == ESP_OK;
    nvs_close(h);
    return present;
}

void arm_sentinel() {
    nvs_handle_t h;
    if (nvs_open(kSentinelNs, NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_u8(h, kSentinelKey, 1) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}

// Restores never overwrite: a namespace (or, for the profile, its listed keys)
// that already holds anything was configured after the reflash and wins.
bool space_empty(const Space &space) {
    if (!space.keys) {
        nvs_iterator_t it = nullptr;
        const bool empty = nvs_entry_find(NVS_DEFAULT_PART_NAME, space.name, NVS_TYPE_ANY, &it) != ESP_OK || !it;
        nvs_release_iterator(it);
        return empty;
    }
    nvs_handle_t h;
    if (nvs_open(space.name, NVS_READONLY, &h) != ESP_OK) return true;
    bool empty = true;
    for (auto k = space.keys; *k && empty; ++k) {
        nvs_type_t type;
        if (nvs_find_key(h, *k, &type) == ESP_OK) empty = false;
    }
    nvs_close(h);
    return empty;
}

bool write_value(nvs_handle_t h, nvs_type_t type, const char *key, const uint8_t *v, size_t n) {
    uint64_t x = 0;
    if (const size_t want = int_size(type)) {
        if (n != want) return false;
        std::memcpy(&x, v, n);
    }
    switch (type) {
    case NVS_TYPE_U8: return nvs_set_u8(h, key, static_cast<uint8_t>(x)) == ESP_OK;
    case NVS_TYPE_I8: return nvs_set_i8(h, key, static_cast<int8_t>(x)) == ESP_OK;
    case NVS_TYPE_U16: return nvs_set_u16(h, key, static_cast<uint16_t>(x)) == ESP_OK;
    case NVS_TYPE_I16: return nvs_set_i16(h, key, static_cast<int16_t>(x)) == ESP_OK;
    case NVS_TYPE_U32: return nvs_set_u32(h, key, static_cast<uint32_t>(x)) == ESP_OK;
    case NVS_TYPE_I32: return nvs_set_i32(h, key, static_cast<int32_t>(x)) == ESP_OK;
    case NVS_TYPE_U64: return nvs_set_u64(h, key, x) == ESP_OK;
    case NVS_TYPE_I64: return nvs_set_i64(h, key, static_cast<int64_t>(x)) == ESP_OK;
    case NVS_TYPE_STR:
        return n && v[n - 1] == 0 && std::strlen(reinterpret_cast<const char *>(v)) == n - 1 &&
               nvs_set_str(h, key, reinterpret_cast<const char *>(v)) == ESP_OK;
    case NVS_TYPE_BLOB: return nvs_set_blob(h, key, v, n) == ESP_OK;
    default: return false;
    }
}

// Validates the whole file before touching NVS: a torn or foreign file
// restores nothing.
void restore(const std::vector<uint8_t> &file) {
    if (file.size() < 12 || get_u32(file.data()) != kMagic) return;
    const uint32_t len = get_u32(file.data() + 8);
    if (len != file.size() - 12 || crc32(0, file.data() + 12, len) != get_u32(file.data() + 4)) {
        ESP_LOGW(TAG, "mirror file damaged; nothing restored");
        return;
    }
    struct Rec { uint8_t space; nvs_type_t type; char key[NVS_KEY_NAME_MAX_SIZE]; size_t at, size; };
    std::vector<Rec> recs;
    for (size_t p = 12; p < file.size();) {
        if (file.size() - p < 3) return;
        Rec r{file[p], static_cast<nvs_type_t>(file[p + 1]), {}, 0, 0};
        const uint8_t key_len = file[p + 2];
        p += 3;
        if (r.space >= kSpaceCount || !key_len || key_len >= NVS_KEY_NAME_MAX_SIZE || file.size() - p < key_len + 2u)
            return;
        std::memcpy(r.key, &file[p], key_len);
        p += key_len;
        r.size = file[p] | file[p + 1] << 8;
        p += 2;
        if (file.size() - p < r.size || !wanted(kSpaces[r.space], r.key)) return;
        r.at = p;
        p += r.size;
        recs.push_back(r);
    }
    unsigned restored[kSpaceCount] = {};
    for (unsigned s = 0; s < kSpaceCount; ++s) {
        if (!space_empty(kSpaces[s])) continue;
        nvs_handle_t h;
        if (nvs_open(kSpaces[s].name, NVS_READWRITE, &h) != ESP_OK) continue;
        for (const auto &r : recs)
            if (r.space == s && write_value(h, r.type, r.key, &file[r.at], r.size)) ++restored[s];
        if (restored[s] && nvs_commit(h) != ESP_OK) restored[s] = 0;
        nvs_close(h);
    }
    ESP_LOGW(TAG, "restored after reflash: profile=%u wifi=%u muse=%u", restored[0], restored[1], restored[2]);
}

std::atomic<bool> s_dirty{false}, s_running{false};
std::atomic<int64_t> s_changed_us{0}, s_retry_us{0};
constexpr int64_t kSettleUs = 3 * 1000000LL;         // batch bursts of saves
constexpr int64_t kBootQuietUs = 20 * 1000000LL;     // leave startup alone
constexpr int64_t kRetryUs = 60 * 1000000LL;
constexpr size_t kMinLargestBlock = 16 * 1024;       // a 5 KiB stack plus SPIFFS buffers

void snapshot_task(void *) {
    if (!nvs_mirror_snapshot()) {
        s_retry_us = esp_timer_get_time() + kRetryUs;
        s_dirty = true;
    }
    s_running = false;
    vTaskDelete(nullptr);
}
}  // namespace

extern "C" bool nvs_mirror_snapshot(void) {
    home_profile_storage_prepare();
    const auto entries = collect();
    uint32_t crc = 0, len = 0;
    if (!serialise(entries, [&](const void *d, size_t n) {
            crc = crc32(crc, d, n);
            len += n;
            return len <= kMaxFile;
        }))
        return false;
    if (FILE *old = std::fopen(kPath, "rb")) {
        uint8_t head[12];
        const bool same = std::fread(head, 1, 12, old) == 12 && get_u32(head) == kMagic &&
                          get_u32(head + 4) == crc && get_u32(head + 8) == len;
        std::fclose(old);
        if (same) return true;
    }
    FILE *f = std::fopen(kTmpPath, "wb");
    if (!f) return false;
    uint8_t head[12] = {};
    bool ok = std::fwrite(head, 1, 12, f) == 12;
    uint32_t wcrc = 0, wlen = 0;
    ok = ok && serialise(entries, [&](const void *d, size_t n) {
        wcrc = crc32(wcrc, d, n);
        wlen += n;
        return std::fwrite(d, 1, n, f) == n;
    });
    put_u32(head, kMagic);
    put_u32(head + 4, wcrc);
    put_u32(head + 8, wlen);
    ok = ok && std::fseek(f, 0, SEEK_SET) == 0 && std::fwrite(head, 1, 12, f) == 12;
    ok = std::fclose(f) == 0 && ok;
    // SPIFFS rename does not replace an existing file. A power cut between the
    // two steps leaves only the complete temporary file, which boot also reads.
    if (ok) std::remove(kPath);
    ok = ok && std::rename(kTmpPath, kPath) == 0;
    if (!ok) {
        std::remove(kTmpPath);
        ESP_LOGW(TAG, "mirror write failed");
        return false;
    }
    ESP_LOGI(TAG, "mirror saved: %u entries, %u bytes", unsigned(entries.size()), unsigned(wlen + 12));
    return true;
}

extern "C" void nvs_mirror_boot(void) {
    s_dirty = true;  // first snapshot after the boot quiet period
    if (sentinel_present()) return;
    // NVS was just created: a reflash, a corruption reset, or the first boot of
    // this feature. Only now is the synchronous mount worth its boot time.
    home_profile_storage_prepare();
    FILE *f = std::fopen(kPath, "rb");
    if (!f) f = std::fopen(kTmpPath, "rb");  // see the replace step in nvs_mirror_snapshot()
    if (f) {
        std::vector<uint8_t> file;
        uint8_t buf[256];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0 && file.size() + n <= kMaxFile)
            file.insert(file.end(), buf, buf + n);
        std::fclose(f);
        restore(file);
    }
    arm_sentinel();
}

extern "C" void nvs_mirror_note_change(void) {
    s_changed_us = esp_timer_get_time();
    s_dirty = true;
}

extern "C" void nvs_mirror_tick(void) {
    if (!s_dirty.load() || s_running.load()) return;
    const int64_t now = esp_timer_get_time();
    if (now < kBootQuietUs || now - s_changed_us.load() < kSettleUs || now < s_retry_us.load()) return;
    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < kMinLargestBlock) return;
    s_running = true;
    s_dirty = false;
    if (xTaskCreate(snapshot_task, "nvs_mirror", 5120, nullptr, tskIDLE_PRIORITY + 1, nullptr) != pdPASS) {
        s_running = false;
        s_dirty = true;
        s_retry_us = now + kRetryUs;
    }
}
