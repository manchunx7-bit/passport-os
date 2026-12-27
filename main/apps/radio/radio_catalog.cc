#include "radio_catalog.h"
#include "radio_presets.h"
#include "radio_national.h"
#include "radio_json_stream.h"
#include "esp_random.h"
#include <netdb.h>
#include <arpa/inet.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_timer.h"
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "app_locale.h"

namespace {

constexpr char kTag[] = "radio_catalog";
constexpr char kLocationUrl[] =
    "http://ip-api.com/json/?fields=status,countryCode,regionName,city";
constexpr char kBackupLocationUrl[] =
    "https://ipwho.is/?fields=success,country_code,region,city";
constexpr std::size_t kObjectCapacity = 8192;
constexpr int kHttpTimeoutMs = 2500;
bool cancelled(RadioCatalogCancelled fn) { return fn && fn(); }


struct CityTranslation {
    const char *english;
    const char *chinese;
    const char *province;
};

// Source-generated prefecture names plus common IP-provider spellings.
constexpr CityTranslation kChineseCities[] = {
#include "radio_cities.inc"
    {"Guangzhou", "广州", "广东"}, {"Hohhot", "呼和浩特", "内蒙古"},
    {"Harbin", "哈尔滨", "黑龙江"}, {"Urumqi", "乌鲁木齐", "新疆"},
    {"Lhasa", "拉萨", "西藏"}, {"Hong Kong", "香港", "香港"},
    {"Macau", "澳门", "澳门"}, {"Taipei", "台北", "台湾"},
    {"Kaohsiung", "高雄", "台湾"},
};
struct Province { const char *english; const char *chinese; };
constexpr Province kProvinces[] = {
    {"Beijing","北京"},{"Tianjin","天津"},{"Hebei","河北"},{"Shanxi","山西"},
    {"Inner Mongolia","内蒙古"},{"Liaoning","辽宁"},{"Jilin","吉林"},
    {"Heilongjiang","黑龙江"},{"Shanghai","上海"},{"Jiangsu","江苏"},
    {"Zhejiang","浙江"},{"Anhui","安徽"},{"Fujian","福建"},{"Jiangxi","江西"},
    {"Shandong","山东"},{"Henan","河南"},{"Hubei","湖北"},{"Hunan","湖南"},
    {"Guangdong","广东"},{"Guangxi","广西"},{"Hainan","海南"},{"Chongqing","重庆"},
    {"Sichuan","四川"},{"Guizhou","贵州"},{"Yunnan","云南"},{"Tibet","西藏"},
    {"Shaanxi","陕西"},{"Gansu","甘肃"},{"Qinghai","青海"},{"Ningxia","宁夏"},
    {"Xinjiang","新疆"},{"Hong Kong","香港"},{"Macau","澳门"},{"Taiwan","台湾"},
};
bool same_name(const char *a, const char *b) {
    // Ignore ASCII punctuation/case in pinyin, retaining UTF-8 name bytes.
    while (*a || *b) {
        while (*a && static_cast<unsigned char>(*a) < 128 && !std::isalnum(*a)) ++a;
        while (*b && static_cast<unsigned char>(*b) < 128 && !std::isalnum(*b)) ++b;
        if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b))) return false;
        if (!*a || !*b) return *a == *b;
        ++a; ++b;
    }
    return true;
}
const Province *find_province(const char *name) {
    for (const auto &p : kProvinces) {
        if (same_name(name, p.english) || same_name(name, p.chinese) ||
            std::strncmp(name, p.chinese, std::strlen(p.chinese)) == 0) return &p;
    }
    return nullptr;
}
const CityTranslation *find_city(const char *name, const char *region) {
    const Province *p = find_province(region);
    for (const auto &c : kChineseCities) {
        const std::size_t length = std::strlen(name), city_length = std::strlen(c.chinese);
        const bool suffix = length == city_length + 3 &&
            (!std::strcmp(name + city_length, "市") || !std::strcmp(name + city_length, "县")) &&
            !std::strncmp(name, c.chinese, city_length);
        if ((!p || !std::strcmp(p->chinese, c.province)) &&
            (same_name(name, c.english) || same_name(name, c.chinese) || suffix)) return &c;
    }
    return nullptr;
}
bool starts_with(const char *text, const char *prefix) {
    return text && prefix && std::strncmp(text, prefix, std::strlen(prefix)) == 0;
}

bool contains(const char *text, const char *needle) {
    return text && needle && std::strstr(text, needle) != nullptr;
}

bool station_matches(const char *station_name, const char *query) {
    if (!station_name || !station_name[0] || !query || !query[0]) return false;
    if (contains(station_name, query) || contains(query, station_name)) return true;
    const bool china_voice_alias = contains(query, "中国之声") || contains(query, "央广") ||
                                   contains(query, "中央人民广播电台");
    return china_voice_alias && contains(station_name, kChinaVoice.name);
}

bool http_get(const char *url, char *response, std::size_t capacity,
              std::size_t *response_size, RadioCatalogCancelled stop) {
    if (!url || !response || capacity < 2) return false;
    response[0] = '\0';

    esp_http_client_config_t config = {};
    config.url = url;
    config.timeout_ms = kHttpTimeoutMs;
    config.buffer_size = 1024;
    config.buffer_size_tx = 512;
    config.user_agent = "AI-Passport-Radio/0.2.0-rc.12";
    config.keep_alive_enable = false;
    config.disable_auto_redirect = false;
    config.max_redirection_count = 3;
    if (starts_with(url, "https://")) config.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return false;

    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    bool success = false;
    std::size_t used = 0;
    do {
        if (esp_http_client_open(client, 0) != ESP_OK) break;
        esp_http_client_fetch_headers(client);
        const int status = esp_http_client_get_status_code(client);
        if (status < 200 || status >= 300) {
            ESP_LOGW(kTag, "GET %s returned HTTP %d", url, status);
            break;
        }

        while (used + 1 < capacity && !cancelled(stop)) {
            const int received = esp_http_client_read(
                client, response + used, static_cast<int>(capacity - used - 1));
            if (received < 0) {
                used = 0;
                break;
            }
            if (received == 0) {
                success = used > 0 && esp_http_client_is_complete_data_received(client);
                break;
            }
            used += static_cast<std::size_t>(received);
        }
        if (used + 1 >= capacity) {
            ESP_LOGW(kTag, "Response from %s exceeded %u bytes", url,
                     static_cast<unsigned>(capacity));
            success = false;
        }
    } while (false);

    response[used] = '\0';
    if (response_size) *response_size = used;
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return success;
}

const char *json_string(cJSON *object, const char *name) {
    cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsString(item) && item->valuestring ? item->valuestring : "";
}

void copy_text(char *target, std::size_t capacity, const char *source) {
    if (!target || capacity == 0) return;
    if (!source) source = "";
    std::size_t n = std::min(capacity - 1, std::strlen(source));
    while (n && (static_cast<unsigned char>(source[n]) & 0xC0) == 0x80) --n;
    std::memcpy(target, source, n);
    target[n] = '\0';
}

bool locate(RadioLocation *location, RadioCatalogCancelled stop) {
    char *response = static_cast<char *>(std::malloc(2048));
    if (!response) return false;
    bool success = false;
    if (http_get(kLocationUrl, response, 2048, nullptr, stop)) {
        cJSON *root = cJSON_Parse(response);
        if (root) {
            const char *status = json_string(root, "status");
            const char *country = json_string(root, "countryCode");
            const char *region = json_string(root, "regionName");
            const char *city = json_string(root, "city");
            if (std::strcmp(status, "success") == 0 && country[0] &&
                (city[0] || region[0])) {
                copy_text(location->country_code, sizeof(location->country_code), country);
                copy_text(location->region, sizeof(location->region), region);
                copy_text(location->city, sizeof(location->city), city);
                success = true;
            }
            cJSON_Delete(root);
        }
    }
    if (!success && !cancelled(stop) && http_get(kBackupLocationUrl, response, 2048, nullptr, stop)) {
        cJSON *root = cJSON_Parse(response);
        if (root) {
            cJSON *ok = cJSON_GetObjectItemCaseSensitive(root, "success");
            const char *country = json_string(root, "country_code");
            const char *region = json_string(root, "region");
            const char *city = json_string(root, "city");
            if (cJSON_IsTrue(ok) && country[0] && (city[0] || region[0])) {
                copy_text(location->country_code, sizeof(location->country_code), country);
                copy_text(location->region, sizeof(location->region), region);
                copy_text(location->city, sizeof(location->city), city);
                success = true;
            }
            cJSON_Delete(root);
        }
    }
    std::free(response);
    return success;
}

void url_encode(const char *source, char *target, std::size_t capacity) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::size_t out = 0;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(source);
         p && *p && out + 1 < capacity; ++p) {
        const unsigned char value = *p;
        if (std::isalnum(value) || value == '-' || value == '_' || value == '.' ||
            value == '~') {
            target[out++] = static_cast<char>(value);
        } else if (out + 3 < capacity) {
            target[out++] = '%';
            target[out++] = kHex[value >> 4];
            target[out++] = kHex[value & 0x0F];
        } else {
            break;
        }
    }
    target[out] = '\0';
}

void normalize_stream_url(const char *source, char *target, std::size_t capacity) {
    if (starts_with(source, "https://") &&
        (contains(source, ".qtfm.cn/") || contains(source, ".qingting.fm/"))) {
        std::snprintf(target, capacity, "http://%s", source + 8);
    } else {
        copy_text(target, capacity, source);
    }
}

bool duplicate_url(const RadioStation *stations, std::size_t count, const char *url) {
    const unsigned id = radio_national::channel_id(url);
    for (std::size_t i = 0; i < count; ++i) {
        if (!std::strcmp(stations[i].url, url) ||
            (id && id == radio_national::channel_id(stations[i].url))) return true;
    }
    return false;
}

// Chinese FM broadcasting occupies 87.0-108.0 MHz. Station names in the public
// directory spell the frequency in three ways, so they are tried in order of
// confidence: an explicit "FM" prefix, a bare decimal such as "94.7", and
// finally a compact form such as "971" that stations use as a brand. The last
// form is the least reliable, so it is only accepted when the digits are not
// glued to other numbers and still land inside the broadcast band.
constexpr uint16_t kBandLowDecihz = 870;
constexpr uint16_t kBandHighDecihz = 1080;

bool in_band(long decihz) {
    return decihz >= kBandLowDecihz && decihz <= kBandHighDecihz;
}

bool is_digit(char value) { return value >= '0' && value <= '9'; }

// Reads "94.7" or "1017" style digits at `text` and returns tenths of a MHz.
// Digit runs without a decimal point are ambiguous: "971" is 97.1 MHz while
// "101" is 101.0 MHz. Both readings are tried and the one inside the broadcast
// band wins, checking the tenths reading first because it is far more common.
long read_decihz(const char *text, std::size_t *consumed) {
    std::size_t whole = 0;
    while (is_digit(text[whole])) ++whole;
    if (whole < 2 || whole > 4) return 0;

    long value = 0;
    for (std::size_t i = 0; i < whole; ++i) value = value * 10 + (text[i] - '0');

    if (text[whole] == '.' && is_digit(text[whole + 1])) {
        if (whole > 3 || is_digit(text[whole + 2])) return 0;
        *consumed = whole + 2;
        return value * 10 + (text[whole + 1] - '0');
    }

    *consumed = whole;
    if (whole == 2) return value * 10;      // "94" is 94.0 MHz
    if (in_band(value)) return value;       // "971" is 97.1 MHz
    if (in_band(value * 10)) return value * 10;  // "101" is 101.0 MHz
    return value;
}

uint16_t parse_frequency(const char *name) {
    if (!name) return 0;

    for (const char *p = name; p[0] && p[1]; ++p) {
        if ((p[0] != 'F' && p[0] != 'f') || (p[1] != 'M' && p[1] != 'm')) continue;
        const char *digits = p + 2;
        while (*digits == ' ') ++digits;
        std::size_t consumed = 0;
        const long value = read_decihz(digits, &consumed);
        if (in_band(value)) return static_cast<uint16_t>(value);
    }

    for (const char *p = name; *p; ++p) {
        if (!is_digit(*p)) continue;
        const bool starts_run = p == name || (!is_digit(p[-1]) && p[-1] != '.');
        if (!starts_run) continue;
        std::size_t consumed = 0;
        const long value = read_decihz(p, &consumed);
        if (consumed && in_band(value)) return static_cast<uint16_t>(value);
        while (is_digit(p[1])) ++p;
    }
    return 0;
}

// The category page already shows its built-in channels above the online ones.
bool in_group(const char *url, const char *group) {
    const unsigned id = group ? radio_national::channel_id(url) : 0;
    if (id)
        for (const auto &channel : radio_national::kChannels)
            if (channel.id == id) return channel.description == group;
    return false;
}

bool enabled(cJSON *entry, const char *name, bool default_value) {
    cJSON *v = cJSON_GetObjectItemCaseSensitive(entry, name);
    if (cJSON_IsBool(v)) return cJSON_IsTrue(v);
    return cJSON_IsNumber(v) ? v->valueint != 0 : default_value;
}

void append_station(const char *json, const char *description,
                    RadioStation *stations, std::size_t capacity, std::size_t &count,
                    const char *listed_group = nullptr) {
    if (count >= capacity) return;
    cJSON *entry = cJSON_Parse(json);
    if (!entry || !cJSON_IsObject(entry)) { cJSON_Delete(entry); return; }
    const char *name = json_string(entry, "name");
    const char *url = json_string(entry, "url_resolved");
    if (!url[0]) url = json_string(entry, "url");
    const char *codec = json_string(entry, "codec");
    // MP3 URLs need not end in .mp3; use declared codec, excluding AAC and HLS.
    const bool mp3 = same_name(codec, "MP3") || (!codec[0] && contains(url, ".mp3"));
    if (name[0] && url[0] && mp3 && enabled(entry, "lastcheckok", true) &&
        !enabled(entry, "hls", false) && std::strlen(url) < sizeof(stations[0].url)) {
        RadioStation candidate = {};
        normalize_stream_url(url, candidate.url, sizeof(candidate.url));
        if ((starts_with(candidate.url, "http://") || starts_with(candidate.url, "https://")) &&
            !duplicate_url(stations, count, candidate.url) && !in_group(candidate.url, listed_group)) {
            copy_text(candidate.name, sizeof(candidate.name), name);
            copy_text(candidate.description, sizeof(candidate.description), description);
            candidate.frequency_decihz = parse_frequency(name);
            stations[count++] = candidate;
        }
    }
    cJSON_Delete(entry);
}

struct DirectoryServers {
    char hosts[4][64] = {};
    std::size_t count = 0;
    mutable std::size_t preferred = 0;
};
DirectoryServers directory_servers(RadioCatalogCancelled stop) {
    DirectoryServers servers;
    if (cancelled(stop)) return servers;
    // Prefer virtual-host replica names first; raw IPs from service DNS often
    // reject IP Host headers or time out on DNS-filtering/proxy networks.
    copy_text(servers.hosts[servers.count++], sizeof(servers.hosts[0]), "de1.api.radio-browser.info");
    copy_text(servers.hosts[servers.count++], sizeof(servers.hosts[0]), "fi1.api.radio-browser.info");
    addrinfo hints = {}, *addresses = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo("all.api.radio-browser.info", nullptr, &hints, &addresses) == 0) {
        for (const addrinfo *p = addresses; p && servers.count < 4; p = p->ai_next) {
            char ip[64] = {};
            const auto *addr = reinterpret_cast<const sockaddr_in *>(p->ai_addr);
            // Proxy fake-IP DNS answers (RFC 2544 range) are not service hosts.
            if ((ntohl(addr->sin_addr.s_addr) & 0xfffe0000u) == 0xc6120000u) continue;
            if (!inet_ntop(AF_INET, &addr->sin_addr, ip, sizeof(ip))) continue;
            bool duplicate = false;
            for (std::size_t i = 0; i < servers.count; ++i)
                duplicate |= std::strcmp(servers.hosts[i], ip) == 0;
            if (!duplicate) copy_text(servers.hosts[servers.count++], sizeof(servers.hosts[0]), ip);
        }
        freeaddrinfo(addresses);
    }
    return servers;
}

bool query_directory(const DirectoryServers &servers, const RadioLocation &location,
                     const char *field, const char *value, const char *description,
                     RadioStation *stations, std::size_t capacity, std::size_t &count,
                     RadioCatalogCancelled stop, const RadioQuery *page = nullptr,
                     RadioDirectoryPage *result = nullptr) {
    // Rows asked for per page: enough to fill it after dead, duplicate and
    // built-in entries drop out. Reading stops as soon as the page is full.
    constexpr std::size_t kPageRows = 40;
    if (cancelled(stop) || count >= capacity || (!page && !value[0]) || !servers.count) return false;
    char encoded[160] = {}, country[16] = {};
    url_encode(value, encoded, sizeof(encoded));
    url_encode(location.country_code, country, sizeof(country));
    auto *object = static_cast<char *>(std::malloc(kObjectCapacity));
    if (!object) return false;
    bool complete = false;
    const std::size_t start = servers.preferred < servers.count ? servers.preferred : 0;
    for (std::size_t step = 0; step < servers.count && !cancelled(stop); ++step) {
        const std::size_t i = (start + step) % servers.count;
        char url[384];
        if (page) {
            count = 0;
            result->more = false;
            std::snprintf(url, sizeof(url),
                "http://%s/json/stations/search?countrycode=%s%s%s%s%s&codec=MP3"
                "&hidebroken=true&bitrateMax=96&order=clickcount&reverse=true&limit=%zu&offset=%zu",
                servers.hosts[i], country, *value ? "&" : "", field, *value ? "=" : "", encoded,
                kPageRows, page->offset);
        } else {
            std::snprintf(url, sizeof(url),
                "http://%s/json/stations/search?countrycode=%s&%s=%s&codec=MP3"
                "&hidebroken=true&bitrateMax=96&order=clickcount&reverse=true&limit=12",
                servers.hosts[i], country, field, encoded);
        }
        esp_http_client_config_t config = {};
        config.url = url;
        config.timeout_ms = kHttpTimeoutMs;
        config.buffer_size = 1024;
        config.buffer_size_tx = 512;
        config.user_agent = "AI-Passport-Radio/0.2.0-rc.12";
        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (!client) break;
        esp_http_client_set_header(client, "Accept-Encoding", "identity");
        bool success = false;
        if (esp_http_client_open(client, 0) == ESP_OK) {
            esp_http_client_fetch_headers(client);
            if (esp_http_client_get_status_code(client) == 200) {
                RadioJsonStream parser(object, kObjectCapacity);
                const char *listed = page && page->filter == RadioFilter::Genre
                                         ? radio_national::kCategories[page->option].group : nullptr;
                std::size_t filled = 0;  // the row that completed the page
                char chunk[512];
                while (!cancelled(stop)) {
                    int n = esp_http_client_read(client, chunk, sizeof(chunk));
                    if (n <= 0) {
                        success = n == 0 && parser.Complete() && esp_http_client_is_complete_data_received(client);
                        if (page) {
                            result->more = parser.Objects() >= kPageRows;
                            result->next = page->offset + (filled ? filled : parser.Objects());
                        }
                        break;
                    }
                    parser.Feed(chunk, n, [&](const char *json) {
                        if (count >= capacity) return;
                        append_station(json, description, stations, capacity, count, listed);
                        if (count >= capacity) filled = parser.Objects();
                    });
                    // One row beyond a full page proves that another page exists.
                    if (page && filled && parser.Objects() > filled) {
                        result->more = success = true;
                        result->next = page->offset + filled;
                        break;
                    }
                    if (!page && count >= capacity) { success = true; break; }
                }
            }
        }
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        if (success) {
            complete = true;
            servers.preferred = i;
            break; // an empty successful response is not a replica fault
        }
        ESP_LOGW(kTag, "Directory replica failed; trying another server");
    }
    std::free(object);
    return complete;
}

std::size_t discover_for_location(RadioStation *stations, std::size_t capacity,
                                 RadioLocation *location, RadioCatalogCancelled stop,
                                 const char *voice_station = nullptr,
                                 std::size_t *from_directory = nullptr) {
    if (cancelled(stop)) return 0;
    const CityTranslation *city = find_city(location->search_city[0] ? location->search_city : location->city,
                                            location->region);
    if (city) {
        copy_text(location->search_city, sizeof(location->search_city), city->chinese);
        if (!location->region[0]) copy_text(location->region, sizeof(location->region), city->province);
        if (same_name(location->city, city->english)) copy_text(location->city, sizeof(location->city), city->chinese);
    } else if (!location->region[0] && find_province(location->city)) {
        // A spoken province ("广东") is a region, not a city name.
        copy_text(location->region, sizeof(location->region), location->city);
    }
    const Province *province = find_province(location->region);
    if (province) copy_text(location->region, sizeof(location->region), province->chinese);
    if (province) {
        const char *country = !std::strcmp(province->chinese, "香港") ? "HK" :
                              !std::strcmp(province->chinese, "澳门") ? "MO" :
                              !std::strcmp(province->chinese, "台湾") ? "TW" : "CN";
        copy_text(location->country_code, sizeof(location->country_code), country);
    }
    const DirectoryServers servers = directory_servers(stop);
    std::size_t count = 0;
    const auto voice_ready = [&] {
        if (!voice_station) return false;  // ordinary browsing keeps its full catalog
        for (std::size_t i = 0; i < count; ++i)
            if (!voice_station[0] || std::strstr(stations[i].name, voice_station)) return true;
        return false;
    };
    const char *query = location->search_city[0] ? location->search_city : location->city;
    query_directory(servers, *location, "name", query, PASSPORT_TR("当地电台 · 网络直播", "當地電台 · 網路直播"), stations, capacity, count, stop);
    if (!voice_ready() && province && count < capacity && !same_name(query, province->chinese)) {
        // Most Chinese stations put the province in their name, not state metadata.
        query_directory(servers, *location, "name", province->chinese, PASSPORT_TR("省内电台 · 网络直播", "省內電台 · 網路直播"),
                        stations, capacity, count, stop);
    }
    if (!voice_ready() && province && count < capacity) {
        query_directory(servers, *location, "state", province->english, PASSPORT_TR("省内电台 · 网络直播", "省內電台 · 網路直播"),
                        stations, capacity, count, stop);
    } else if (!voice_ready() && location->region[0] && count < capacity) {
        query_directory(servers, *location, "state", location->region, PASSPORT_TR("地区电台 · 网络直播", "地區電台 · 網路直播"),
                        stations, capacity, count, stop);
    }
    if (cancelled(stop)) return 0;
    if (from_directory) *from_directory = count;
    // Keep the verified national station selectable even in a full local directory.
    size_t national = 0;
    while (national < count && !std::strstr(stations[national].name, kChinaVoice.name) &&
           std::strcmp(stations[national].url, kChinaVoice.url)) ++national;
    if (national == count && count < capacity) ++count;
    stations[std::min(national, capacity - 1)] = kChinaVoice;
    for (const auto &preset : kRadioPresets) {
        if (count >= capacity) break;
        if (!duplicate_url(stations, count, preset.url)) stations[count++] = preset;
    }
    ESP_LOGI(kTag, "Catalog %s / %s: %u stations", location->city, location->region, (unsigned)count);
    return count;
}

#ifdef ESP_PLATFORM
struct CatalogCache {
    static constexpr uint32_t kMagic = 0x52434155;  // "RCAT"
    static constexpr std::size_t kMaxStations = 8;
    static constexpr int64_t kTtlUs = 30LL * 60 * 1000 * 1000;
    uint32_t magic;
    uint32_t check;
    int64_t saved_us;
    std::size_t count;
    RadioLocation preferred;
    RadioLocation resolved;
    RadioStation stations[kMaxStations];

    uint32_t checksum() const {
        uint32_t hash = 2166136261u ^ kMagic;
        const auto mix = [&](const void *data, std::size_t size) {
            for (std::size_t i = 0; i < size; ++i)
                hash = (hash ^ static_cast<const uint8_t *>(data)[i]) * 16777619u;
        };
        mix(&saved_us, sizeof(saved_us));
        mix(&count, sizeof(count));
        mix(&preferred, sizeof(preferred));
        mix(&resolved, sizeof(resolved));
        mix(stations, sizeof(stations));
        return hash;
    }

    static bool same_location(const RadioLocation &a, const RadioLocation &b) {
        return !std::strcmp(a.city, b.city) && !std::strcmp(a.region, b.region) &&
               !std::strcmp(a.search_city, b.search_city) &&
               !std::strcmp(a.country_code, b.country_code);
    }

    bool load(const RadioLocation &want, RadioStation *out, std::size_t capacity,
              RadioLocation *location, const char *voice_station) {
        if (magic != kMagic || !count || count > kMaxStations || capacity > kMaxStations ||
            check != checksum()) {
            magic = 0;
            return false;
        }
        const int64_t now_us = esp_timer_get_time();
        if (now_us < saved_us) {
            if (esp_reset_reason() == ESP_RST_SW) {
                saved_us = now_us;
                check = checksum();
            } else {
                magic = 0;
                return false;
            }
        } else if (now_us - saved_us > kTtlUs) {
            magic = 0;
            return false;
        }
        if (!same_location(want, preferred)) return false;
        if (voice_station && voice_station[0]) {
            bool matched = false;
            for (std::size_t i = 0; i < count; ++i)
                matched |= std::strstr(stations[i].name, voice_station) != nullptr;
            if (!matched) return false;
        }
        const std::size_t n = std::min(capacity, count);
        for (std::size_t i = 0; i < n; ++i) out[i] = stations[i];
        *location = resolved;
        ESP_LOGI(kTag, "Catalog cache hit %s / %s: %u stations", location->city, location->region, (unsigned)n);
        return true;
    }

    void save(const RadioLocation &want, const RadioLocation &loc,
              const RadioStation *rows, std::size_t n) {
        if (!n || n > kMaxStations) return;
        *this = {};
        preferred = want;
        resolved = loc;
        count = n;
        for (std::size_t i = 0; i < n; ++i) stations[i] = rows[i];
        saved_us = esp_timer_get_time();
        check = checksum();
        magic = kMagic;
    }
};
RTC_NOINIT_ATTR CatalogCache s_catalog_cache;
#endif
} // namespace

std::size_t radio_filter_count(RadioFilter filter) {
    return filter == RadioFilter::Region ? sizeof(kProvinces) / sizeof(kProvinces[0])
                                         : radio_national::kCategoryCount;
}

std::size_t radio_region_index(const char *region, const char *city) {
    const Province *province = region && region[0] ? find_province(region) : nullptr;
    if (!province && city && city[0]) {
        const CityTranslation *known = find_city(city, "");
        province = find_province(known ? known->province : city);
    }
    return province ? static_cast<std::size_t>(province - kProvinces) : radio_filter_count(RadioFilter::Region);
}

const char *radio_filter_name(RadioFilter filter, std::size_t index) {
    if (index >= radio_filter_count(filter)) return "";
    return filter == RadioFilter::Region ? kProvinces[index].chinese : radio_national::kCategories[index].name;
}

bool radio_catalog_page(const RadioQuery &query, RadioDirectoryPage &out, RadioCatalogCancelled stop) {
    out.count = 0;
    out.more = false;
    out.next = 0;
    if (cancelled(stop) || query.option >= radio_filter_count(query.filter)) return false;
    RadioLocation loc = {};
    const char *country = "CN", *field = "", *value = "";
    if (query.filter == RadioFilter::Region) {
        const auto &region = kProvinces[query.option];
        if (!std::strcmp(region.english, "Hong Kong")) country = "HK";
        else if (!std::strcmp(region.english, "Macau")) country = "MO";
        else if (!std::strcmp(region.english, "Taiwan")) country = "TW";
        else {
            field = "state";
            value = region.english;
            if (!std::strcmp(value, "Inner Mongolia")) value = "Nei Mongol";
            if (!std::strcmp(value, "Tibet")) value = "Xizang";
        }
    } else {
        field = "name";
        value = radio_national::kCategories[query.option].keyword;
        if (!value) return false;
    }
    copy_text(loc.country_code, sizeof(loc.country_code), country);
    const auto servers = directory_servers(stop);
    if (!query_directory(servers, loc, field, value, PASSPORT_TR("在线电台", "線上電台"), out.rows, RadioDirectoryPage::kSize,
                         out.count, stop, &query, &out) || cancelled(stop)) {
        out.count = 0;
        out.more = false;
        return false;
    }
    for (std::size_t i = 0; i < out.count; ++i) {
        auto &station = out.rows[i];
        // Use the existing HLS/MP3 fallback even for mirrors with tracking parameters.
        const auto id = radio_national::channel_id(station.url);
        if (id && contains(station.url, "/64k.mp3"))
            std::snprintf(station.url, sizeof(station.url), "http://lhttp.qingting.fm/live/%u/64k.mp3", id);
    }
    return true;
}

std::size_t radio_catalog_discover(RadioStation *stations, std::size_t capacity,
                                  RadioLocation *location, RadioCatalogCancelled stop) {
    if (!stations || !capacity || !location || cancelled(stop)) return 0;
    *location = {};
    if (!locate(location, stop)) {
        if (cancelled(stop)) return 0;
        copy_text(location->country_code, sizeof(location->country_code), "CN");
        copy_text(location->city, sizeof(location->city), PASSPORT_TR("推荐电台", "推薦電台"));
    }
    return discover_for_location(stations, capacity, location, stop);
}

std::size_t radio_catalog_discover_location(const RadioLocation &preferred,
                                           RadioStation *stations, std::size_t capacity,
                                           RadioLocation *location, RadioCatalogCancelled stop,
                                           const char *voice_station) {
    if (!stations || !capacity || !location || cancelled(stop)) return 0;
    if (!preferred.city[0]) return radio_catalog_discover(stations, capacity, location, stop);
    *location = preferred;
    if (!location->country_code[0]) copy_text(location->country_code, sizeof(location->country_code), "CN");
#ifdef ESP_PLATFORM
    const RadioLocation want = *location;
    if (s_catalog_cache.load(want, stations, capacity, location, voice_station)) {
        return std::min(capacity, s_catalog_cache.count);
    }
#endif
    std::size_t from_directory = 0;
    const std::size_t found = discover_for_location(stations, capacity, location, stop, voice_station,
                                                    &from_directory);
#ifdef ESP_PLATFORM
    // Presets alone mean every directory lookup failed (offline, DNS, replica
    // outage): show them, but do not pin that list for the 30-minute TTL.
    if (found > 0 && from_directory > 0 && !cancelled(stop) &&
        (!voice_station || !voice_station[0] || found >= CatalogCache::kMaxStations)) {
        s_catalog_cache.save(want, *location, stations, found);
    }
#endif
    return found;
}

bool radio_catalog_known_place(const char *name) {
    return name && name[0] && (find_city(name, "") || find_province(name));
}

bool radio_catalog_station_matches(const char *station_name, const char *query) {
    return station_matches(station_name, query);
}

std::size_t radio_catalog_search_station(const char *query, RadioStation *stations,
                                         std::size_t capacity, RadioLocation *location,
                                         RadioCatalogCancelled stop) {
    if (!query || !query[0] || !stations || !capacity || !location || cancelled(stop)) return 0;
    *location = {};
    copy_text(location->country_code, sizeof(location->country_code), "CN");
    copy_text(location->city, sizeof(location->city), PASSPORT_TR("电台搜索", "電台搜尋"));
    std::size_t count = 0;
    for (const auto &preset : kRadioPresets) {
        if (station_matches(preset.name, query) && !duplicate_url(stations, count, preset.url)) {
            stations[count++] = preset;
            if (count >= capacity) return count;
        }
    }
    // Exact channel names can skip the directory. Leave broad keywords to it.
    for (const auto &channel : radio_national::kChannels) {
        if (!std::strcmp(channel.name, query)) {
            channel.load(stations[0]);
            return 1;
        }
    }
    // Verified presets should start immediately and must not wait on a directory
    // that may be slow or unavailable.
    if (count) return count;
    const DirectoryServers servers = directory_servers(stop);
    query_directory(servers, *location, "name", query, PASSPORT_TR("名称搜索 · 网络直播", "名稱搜尋 · 網路直播"),
                    stations, capacity, count, stop);
    ESP_LOGI(kTag, "Station search %s: %u stations", query, (unsigned)count);
    return cancelled(stop) ? 0 : count;
}

std::size_t radio_catalog_discover_city(const char *city, RadioStation *stations,
                                      std::size_t capacity, RadioLocation *location) {
    RadioLocation preferred = {};
    if (city) copy_text(preferred.city, sizeof(preferred.city), city);
    return radio_catalog_discover_location(preferred, stations, capacity, location);
}
