"""Drive the production discover() day by day: channels show new pages until every page was seen."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HEADERS = {
    'esp_http_client.h': r'''
#pragma once
#include <cstddef>
using esp_err_t = int;
constexpr int ESP_OK = 0;
struct Http;
using esp_http_client_handle_t = Http *;
struct esp_http_client_config_t { const char *url; int timeout_ms, buffer_size, buffer_size_tx; int (*crt_bundle_attach)(void *); };
Http *esp_http_client_init(const esp_http_client_config_t *);
int esp_http_client_open(Http *, int);
int esp_http_client_fetch_headers(Http *);
int esp_http_client_get_status_code(Http *);
void esp_http_client_set_header(Http *, const char *, const char *);
int esp_http_client_read(Http *, char *, size_t);
bool esp_http_client_is_complete_data_received(Http *);
void esp_http_client_close(Http *);
void esp_http_client_cleanup(Http *);
''',
    'esp_crt_bundle.h': '#pragma once\ninline int esp_crt_bundle_attach(void *) { return 0; }\n',
    'esp_log.h': '#pragma once\ntemplate <class... Args> void esp_log(const Args &...) {}\n#define ESP_LOGW esp_log\n#define ESP_LOGI esp_log\n',
    'esp_timer.h': '#pragma once\n#include <cstdint>\ninline int64_t esp_timer_get_time() { return 0; }\n',
}
TEST = r'''
#include "apps/podcast/podcast_catalog.h"
#include "esp_http_client.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
using podcast::Discovery;

std::time_t now;
std::time_t test_clock() { return now; }
struct Http { std::string body; size_t at = 0; };
std::map<std::string, unsigned> hits;          // search text -> numFound; 5000 unless listed
unsigned last_page = 1000000, chunk = 73;      // pages past last_page are empty whatever numFound says
bool counted = true;                           // replies carry numFound
std::vector<unsigned> asked;                   // pages requested by the last discover()

std::string decode(const std::string &text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') { out += text[i]; continue; }
        out += char(std::strtol(text.substr(i + 1, 2).c_str(), nullptr, 16));
        i += 2;
    }
    return out;
}
unsigned hits_for(const std::string &query) { return hits.count(query) ? hits[query] : 5000u; }
Http *esp_http_client_init(const esp_http_client_config_t *config) {
    const std::string url = config->url;
    const auto kw = url.find("kw=") + 3;
    const unsigned found = hits_for(decode(url.substr(kw, url.find("&core=") - kw)));
    const unsigned page = unsigned(std::atoi(url.c_str() + url.find("&page=") + 6));
    asked.push_back(page);
    std::string docs;
    for (unsigned i = 8 * (page - 1); i < std::min(found, 8 * page) && page <= last_page; ++i) {
        docs += (docs.empty() ? "" : ",") + std::string("{\"id\":") + std::to_string(page * 100 + i % 8) +
                ",\"title\":\"show\",\"tracks\":5}";
    }
    return new Http{"{\"response\":{\"docs\":[" + docs + "]" +
                    (counted ? ",\"numFound\":" + std::to_string(found) : "") + ",\"start\":0}}"};
}
int esp_http_client_open(Http *, int) { return ESP_OK; }
int esp_http_client_fetch_headers(Http *h) { return int(h->body.size()); }
int esp_http_client_get_status_code(Http *) { return 200; }
void esp_http_client_set_header(Http *, const char *, const char *) {}
int esp_http_client_read(Http *h, char *out, size_t size) {
    const size_t n = std::min({size, size_t(chunk), h->body.size() - h->at});
    std::memcpy(out, h->body.data() + h->at, n);
    h->at += n;
    return int(n);
}
bool esp_http_client_is_complete_data_received(Http *h) { return h->at == h->body.size(); }
void esp_http_client_close(Http *) {}
void esp_http_client_cleanup(Http *h) { delete h; }

// The page a channel lists; a list is never empty.
unsigned show(Discovery source) {
    const std::atomic<bool> cancel{false};
    podcast::ProgramList list{};
    asked.clear();
    assert(podcast::discover(source, nullptr, cancel, list) && list.count);
    return list.items[0].id / 100;
}

int main() {
    constexpr std::time_t kDay = 86400, kNoon = 1798084800;  // 2026-12-24 12:00 Beijing
    // Measured on 2026-12-24. Science has 31 hits: four pages.
    hits = {{"播客 访谈", 53}, {"播客 科技", 50}, {"播客 故事", 492}, {"播客 商业", 228},
            {"播客 电影", 64}, {"播客 历史", 286}, {"播客 科学", 31}, {"播客 读书", 147}};
    const std::map<std::string, unsigned> pages{{"访谈", 7}, {"科技", 7}, {"故事", 12}, {"商业", 12},
                                                {"电影", 8}, {"历史", 12}, {"科学", 4}, {"读书", 12}};
    std::map<std::string, std::vector<unsigned>> themes;
    for (int day = 0; day < 8 * 36; ++day) {
        now = kNoon + day * kDay;
        themes[podcast::recommended_theme_name()].push_back(show(Discovery::Recommended));
        assert(asked.size() <= 2);
    }
    assert(themes.size() == 8);
    for (const auto &[theme, seen] : themes) {
        const unsigned cycle = pages.at(theme);
        // Any `cycle` visits in a row are all different: every page once, then again.
        for (size_t first = 0; first + cycle <= seen.size(); ++first)
            assert(std::set<unsigned>(seen.begin() + first, seen.begin() + first + cycle).size() == cycle);
    }
    // The other channels change daily: twelve different pages in twelve days, and
    // four refreshes never preview the next day.
    for (int id = 0; id <= int(Discovery::BookClassics); ++id) {
        const auto source = Discovery(id);
        if (source == Discovery::Search || source == Discovery::Recommended) continue;
        const size_t requests = source == Discovery::BookClassics ? 2 : 1;
        std::vector<unsigned> first;
        std::set<unsigned> yesterday;
        for (int day = 0; day < 24; ++day) {
            now = kNoon + day * kDay;
            first.push_back(show(source));
            assert(asked.size() == requests && !yesterday.count(first.back()));
            yesterday = {first.back()};
            for (int refresh = 0; refresh < 3; ++refresh) yesterday.insert(show(source));
            assert(yesterday.size() == 4);
        }
        for (size_t day = 0; day + 12 <= first.size(); ++day)
            assert(std::set<unsigned>(first.begin() + day, first.begin() + day + 12).size() == 12);
    }
    // Refreshing walks through all pages of a shallow theme and starts over; only
    // the first list of the day may need a second request.
    for (int day = 400; day < 408; ++day) {
        now = kNoon + day * kDay;
        const unsigned cycle = pages.at(podcast::recommended_theme_name());
        const unsigned opened = show(Discovery::Recommended);
        std::set<unsigned> seen{opened};
        for (unsigned refresh = 1; refresh < cycle; ++refresh) {
            seen.insert(show(Discovery::Recommended));
            assert(asked.size() == 1);
        }
        assert(seen.size() == cycle && show(Discovery::Recommended) == opened);
    }
    // A page that is empty despite numFound, or without one, falls back to page 1;
    // the next refresh moves on from there.
    for (const bool with_count : {true, false}) {
        counted = with_count;
        last_page = 2;
        now = kNoon + (with_count ? 500 : 520) * kDay;
        while (podcast::daily_start_page(Discovery::Hot, now) <= last_page) now += kDay;
        assert(show(Discovery::Hot) == 1 && asked.size() == 2);
        assert(show(Discovery::Hot) == 2 && asked.size() == 1);
        last_page = 1000000;
    }
    counted = true;
    // The count is found however the reply is split.
    now = kNoon + 600 * kDay;
    while (std::string(podcast::recommended_theme_name()) != "科学") now += kDay;
    for (const unsigned size : {1u, 7u, 768u}) {
        chunk = size;
        now += 8 * kDay;
        assert(show(Discovery::Recommended) == podcast::daily_start_page(Discovery::Recommended, now, 4));
    }
    // Before the clock is set every channel opens with page 1.
    now = 1000;
    assert(show(Discovery::Hot) == 1 && show(Discovery::BookHot) == 1 && show(Discovery::Recommended) == 1);
    static_assert(podcast::kDiscoveryPages == 12);
    std::puts("Daily rotation: themes by their own turns, shallow themes, channels, refresh, empty pages, unset clock PASS");
}
'''

with tempfile.TemporaryDirectory(prefix='daily-rotation-') as directory:
    tmp = Path(directory)
    for name, text in HEADERS.items():
        (tmp / name).write_text(text, encoding='utf-8')
    catalog = (ROOT / 'main/apps/podcast/podcast_catalog.cc').read_text(encoding='utf-8')
    assert catalog.count('std::time(nullptr)') == 2
    (tmp / 'catalog.cc').write_text('#include <ctime>\nstd::time_t test_clock();\n' +
                                    catalog.replace('std::time(nullptr)', 'test_clock()'), encoding='utf-8')
    (tmp / 'test.cc').write_text(TEST, encoding='utf-8')
    subprocess.run(['cc', '-std=c11', '-Wno-deprecated-declarations',
                    '-c', str(ROOT / 'tests/vendor/cjson/cJSON.c'), '-o', str(tmp / 'cjson.o')], check=True)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-Wno-missing-field-initializers',
                    '-fsanitize=address,undefined', '-I' + str(tmp), '-I' + str(ROOT / 'main'),
                    '-I' + str(ROOT / 'main/apps/podcast'), '-I' + str(ROOT / 'tests/vendor/cjson'),
                    str(tmp / 'test.cc'), str(tmp / 'catalog.cc'), str(tmp / 'cjson.o'), '-o', str(tmp / 'test')], check=True)
    subprocess.run([str(tmp / 'test')], check=True)
