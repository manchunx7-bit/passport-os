// Reflash survival: real nvs_mirror.cc against an in-memory NVS and real files.
#include "nvs.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

int64_t mock_now_us = 0;
size_t mock_largest = 64 * 1024;
int mock_tasks = 0;
static int storage_prepares = 0;
extern "C" void home_profile_storage_prepare(void) { ++storage_prepares; }

#include "../main/nvs_mirror.cc"

struct Val { nvs_type_t type; std::vector<uint8_t> bytes; };
using Store = std::map<std::string, Val>;
static std::map<std::string, Store> nvs;
static std::map<nvs_handle_t, std::string> handles;
static nvs_handle_t next_handle = 1;

esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *out) {
    if (mode == NVS_READONLY && !nvs.count(ns)) return ESP_ERR_NVS_NOT_FOUND;
    nvs[ns];
    handles[*out = next_handle++] = ns;
    return ESP_OK;
}
void nvs_close(nvs_handle_t h) { assert(handles.erase(h)); }
esp_err_t nvs_commit(nvs_handle_t h) { assert(handles.count(h)); return ESP_OK; }
static Store &space(nvs_handle_t h) { assert(handles.count(h)); return nvs[handles[h]]; }
esp_err_t nvs_find_key(nvs_handle_t h, const char *key, nvs_type_t *type) {
    auto &s = space(h); auto it = s.find(key);
    if (it == s.end()) return ESP_ERR_NVS_NOT_FOUND;
    *type = it->second.type; return ESP_OK;
}
template <typename T> static esp_err_t get_int(nvs_handle_t h, const char *key, T *out, nvs_type_t type) {
    auto &s = space(h); auto it = s.find(key);
    if (it == s.end() || it->second.type != type) return ESP_ERR_NVS_NOT_FOUND;
    std::memcpy(out, it->second.bytes.data(), sizeof(T)); return ESP_OK;
}
template <typename T> static esp_err_t set_int(nvs_handle_t h, const char *key, T v, nvs_type_t type) {
    Val val{type, std::vector<uint8_t>(sizeof(T))}; std::memcpy(val.bytes.data(), &v, sizeof(T));
    space(h)[key] = val; return ESP_OK;
}
esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *o) { return get_int(h, k, o, NVS_TYPE_U8); }
esp_err_t nvs_get_i8(nvs_handle_t h, const char *k, int8_t *o) { return get_int(h, k, o, NVS_TYPE_I8); }
esp_err_t nvs_get_u16(nvs_handle_t h, const char *k, uint16_t *o) { return get_int(h, k, o, NVS_TYPE_U16); }
esp_err_t nvs_get_i16(nvs_handle_t h, const char *k, int16_t *o) { return get_int(h, k, o, NVS_TYPE_I16); }
esp_err_t nvs_get_u32(nvs_handle_t h, const char *k, uint32_t *o) { return get_int(h, k, o, NVS_TYPE_U32); }
esp_err_t nvs_get_i32(nvs_handle_t h, const char *k, int32_t *o) { return get_int(h, k, o, NVS_TYPE_I32); }
esp_err_t nvs_get_u64(nvs_handle_t h, const char *k, uint64_t *o) { return get_int(h, k, o, NVS_TYPE_U64); }
esp_err_t nvs_get_i64(nvs_handle_t h, const char *k, int64_t *o) { return get_int(h, k, o, NVS_TYPE_I64); }
esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { return set_int(h, k, v, NVS_TYPE_U8); }
esp_err_t nvs_set_i8(nvs_handle_t h, const char *k, int8_t v) { return set_int(h, k, v, NVS_TYPE_I8); }
esp_err_t nvs_set_u16(nvs_handle_t h, const char *k, uint16_t v) { return set_int(h, k, v, NVS_TYPE_U16); }
esp_err_t nvs_set_i16(nvs_handle_t h, const char *k, int16_t v) { return set_int(h, k, v, NVS_TYPE_I16); }
esp_err_t nvs_set_u32(nvs_handle_t h, const char *k, uint32_t v) { return set_int(h, k, v, NVS_TYPE_U32); }
esp_err_t nvs_set_i32(nvs_handle_t h, const char *k, int32_t v) { return set_int(h, k, v, NVS_TYPE_I32); }
esp_err_t nvs_set_u64(nvs_handle_t h, const char *k, uint64_t v) { return set_int(h, k, v, NVS_TYPE_U64); }
esp_err_t nvs_set_i64(nvs_handle_t h, const char *k, int64_t v) { return set_int(h, k, v, NVS_TYPE_I64); }
static esp_err_t get_bytes(nvs_handle_t h, const char *k, void *out, size_t *len, nvs_type_t type) {
    auto &s = space(h); auto it = s.find(k);
    if (it == s.end() || it->second.type != type) return ESP_ERR_NVS_NOT_FOUND;
    if (out) { if (*len < it->second.bytes.size()) return ESP_FAIL; std::memcpy(out, it->second.bytes.data(), it->second.bytes.size()); }
    *len = it->second.bytes.size(); return ESP_OK;
}
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *o, size_t *l) { return get_bytes(h, k, o, l, NVS_TYPE_STR); }
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *o, size_t *l) { return get_bytes(h, k, o, l, NVS_TYPE_BLOB); }
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v) {
    space(h)[k] = Val{NVS_TYPE_STR, std::vector<uint8_t>(v, v + std::strlen(v) + 1)}; return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n) {
    auto p = static_cast<const uint8_t *>(v); space(h)[k] = Val{NVS_TYPE_BLOB, std::vector<uint8_t>(p, p + n)}; return ESP_OK;
}
struct nvs_opaque_iterator_t { std::vector<nvs_entry_info_t> items; size_t at = 0; };
esp_err_t nvs_entry_find(const char *part, const char *ns, nvs_type_t, nvs_iterator_t *it) {
    assert(!std::strcmp(part, "nvs"));
    *it = nullptr;
    auto found = nvs.find(ns);
    if (found == nvs.end() || found->second.empty()) return ESP_ERR_NVS_NOT_FOUND;
    auto *i = new nvs_opaque_iterator_t;
    // Reverse order: the mirror must not depend on iteration order.
    for (auto e = found->second.rbegin(); e != found->second.rend(); ++e) {
        nvs_entry_info_t info{}; std::snprintf(info.namespace_name, 16, "%s", ns);
        std::snprintf(info.key, 16, "%s", e->first.c_str()); info.type = e->second.type; i->items.push_back(info);
    }
    *it = i; return ESP_OK;
}
esp_err_t nvs_entry_next(nvs_iterator_t *it) {
    if (++(*it)->at < (*it)->items.size()) return ESP_OK;
    delete *it; *it = nullptr; return ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_entry_info(nvs_iterator_t it, nvs_entry_info_t *out) { *out = it->items[it->at]; return ESP_OK; }
void nvs_release_iterator(nvs_iterator_t it) { delete it; }

static void put(const char *ns, const char *key, const char *value) {
    nvs_handle_t h; nvs_open(ns, NVS_READWRITE, &h); nvs_set_str(h, key, value); nvs_close(h);
}
static std::string get(const char *ns, const char *key) {
    auto s = nvs.find(ns); if (s == nvs.end()) return "<none>";
    auto v = s->second.find(key); if (v == s->second.end()) return "<none>";
    return std::string(v->second.bytes.begin(), v->second.bytes.end() - (v->second.type == NVS_TYPE_STR));
}
static void reflash() { nvs.clear(); }  // a full image at 0x0 blanks NVS, storage stays
static std::vector<uint8_t> file_bytes(const char *path) {
    std::vector<uint8_t> out; FILE *f = std::fopen(path, "rb"); if (!f) return out;
    int c; while ((c = std::fgetc(f)) != EOF) out.push_back(uint8_t(c)); std::fclose(f); return out;
}

int main() {
    std::remove(kPath); std::remove(kTmpPath);
    // First boot of the feature on a device that already has data: nothing to
    // restore, the sentinel is armed, data stays as it is.
    put("home_profile", "name", "小明"); put("home_profile", "signature", "保持好奇");
    put("home_profile", "cards_v1", "0a1b"); put("home_profile", "portrait_v2", "a:12345");
    { nvs_handle_t h; nvs_open("home_profile", NVS_READWRITE, &h); nvs_set_i16(h, "wtemp", 23); nvs_close(h); }
    put("home_profile", "wlat", "31.2");
    put("wifi", "ssid", "Home"); put("wifi", "password", "secret-pass"); put("wifi", "ssid1", "Office");
    std::string token(3000, 't'); put("passport_muse", "access_token", token.c_str());
    put("passport_muse", "setup_complete", "yes");
    {   // every scalar type and a blob survive byte for byte
        nvs_handle_t h; nvs_open("passport_muse", NVS_READWRITE, &h);
        nvs_set_u8(h, "u8", 200); nvs_set_i8(h, "i8", -5); nvs_set_u16(h, "u16", 60000); nvs_set_i16(h, "i16", -300);
        nvs_set_u32(h, "u32", 4000000000u); nvs_set_i32(h, "i32", -70000); nvs_set_u64(h, "u64", 1ull << 40);
        nvs_set_i64(h, "i64", -(1ll << 40)); const uint8_t blob[] = {0, 1, 2, 255}; nvs_set_blob(h, "blob", blob, 4);
        nvs_close(h);
    }
    put("reminders", "r00", "not mirrored");
    nvs_mirror_boot();
    assert(storage_prepares == 1 && sentinel_present() && get("home_profile", "name") == "小明");
    assert(file_bytes(kPath).empty());

    // The tick waits out the boot quiet period, a burst of saves and low heap.
    mock_now_us = 5'000'000; nvs_mirror_tick(); assert(mock_tasks == 0);
    mock_now_us = 21'000'000; mock_largest = 8 * 1024; nvs_mirror_tick(); assert(mock_tasks == 0);
    mock_largest = 64 * 1024; nvs_mirror_tick(); assert(mock_tasks == 1);
    const auto first = file_bytes(kPath); assert(first.size() > 3000);
    nvs_mirror_tick(); assert(mock_tasks == 1);  // nothing changed, nothing to do
    // Weather churn alone leaves the mirror untouched.
    { nvs_handle_t h; nvs_open("home_profile", NVS_READWRITE, &h); nvs_set_i16(h, "wtemp", 25); nvs_close(h); }
    nvs_mirror_note_change(); mock_now_us += 1'000'000; nvs_mirror_tick(); assert(mock_tasks == 1);
    mock_now_us += 3'000'000; nvs_mirror_tick(); assert(mock_tasks == 2 && file_bytes(kPath) == first);
    // A real change rewrites it.
    put("home_profile", "signature", "今天也要开心"); assert(nvs_mirror_snapshot());
    assert(file_bytes(kPath) != first && file_bytes(kTmpPath).empty());

    // Reflash: everything mirrored comes back; weather and other namespaces do not.
    reflash(); nvs_mirror_boot();
    assert(get("home_profile", "name") == "小明" && get("home_profile", "signature") == "今天也要开心");
    assert(get("home_profile", "cards_v1") == "0a1b" && get("home_profile", "portrait_v2") == "a:12345");
    assert(get("home_profile", "wtemp") == "<none>" && get("home_profile", "wlat") == "<none>");
    assert(get("wifi", "ssid") == "Home" && get("wifi", "password") == "secret-pass" && get("wifi", "ssid1") == "Office");
    assert(get("passport_muse", "access_token") == token && get("passport_muse", "setup_complete") == "yes");
    assert(get("reminders", "r00") == "<none>" && sentinel_present());
    {
        nvs_handle_t h; nvs_open("passport_muse", NVS_READONLY, &h);
        uint8_t u8; int8_t i8; uint16_t u16; int16_t i16; uint32_t u32; int32_t i32; uint64_t u64; int64_t i64;
        uint8_t blob[4]; size_t n = 4;
        assert(nvs_get_u8(h, "u8", &u8) == ESP_OK && u8 == 200 && nvs_get_i8(h, "i8", &i8) == ESP_OK && i8 == -5);
        assert(nvs_get_u16(h, "u16", &u16) == ESP_OK && u16 == 60000 && nvs_get_i16(h, "i16", &i16) == ESP_OK && i16 == -300);
        assert(nvs_get_u32(h, "u32", &u32) == ESP_OK && u32 == 4000000000u && nvs_get_i32(h, "i32", &i32) == ESP_OK && i32 == -70000);
        assert(nvs_get_u64(h, "u64", &u64) == ESP_OK && u64 == 1ull << 40 && nvs_get_i64(h, "i64", &i64) == ESP_OK && i64 == -(1ll << 40));
        assert(nvs_get_blob(h, "blob", blob, &n) == ESP_OK && n == 4 && blob[3] == 255);
        nvs_close(h);
    }

    // With the sentinel present, a user's own deletion is never undone.
    nvs.erase("wifi"); nvs_mirror_boot(); assert(get("wifi", "ssid") == "<none>");
    put("wifi", "ssid", "Home"); put("wifi", "password", "secret-pass"); put("wifi", "ssid1", "Office");
    assert(nvs_mirror_snapshot());

    // Configured again after the reflash (e.g. on an older firmware): that wins,
    // only the still-empty namespaces are filled in.
    reflash(); put("wifi", "ssid", "Cafe"); nvs_mirror_boot();
    assert(get("wifi", "ssid") == "Cafe" && get("wifi", "ssid1") == "<none>");
    assert(get("home_profile", "name") == "小明" && get("passport_muse", "setup_complete") == "yes");

    // A damaged mirror restores nothing at all.
    auto damaged = file_bytes(kPath); damaged[damaged.size() / 2] ^= 0x40;
    { FILE *f = std::fopen(kPath, "wb"); std::fwrite(damaged.data(), 1, damaged.size(), f); std::fclose(f); }
    reflash(); nvs_mirror_boot();
    assert(get("home_profile", "name") == "<none>" && get("wifi", "ssid") == "<none>" && sentinel_present());

    // Power lost between removing the old file and renaming the new one: the
    // complete temporary file is used.
    put("home_profile", "name", "小红"); put("wifi", "ssid", "Home"); assert(nvs_mirror_snapshot());
    std::rename(kPath, kTmpPath);
    reflash(); nvs_mirror_boot();
    assert(get("home_profile", "name") == "小红" && get("wifi", "ssid") == "Home");
    std::remove(kPath); std::remove(kTmpPath);
    std::puts("NVS mirror: reflash restore (profile/Wi-Fi/Muse, all types), weather/other namespaces excluded, "
              "deletions kept, no overwrite, damaged file, torn replace, debounce/heap/boot quiet: PASS");
}
