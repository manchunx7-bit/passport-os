#include "apps/aihot/aihot_news.h"

#include "apps/aihot/aihot_format.h"
#include "apps/aihot/aihot_gzip.h"
#include "apps/netease/netease_catalog.h"
#include "apps/xiaozhi/xiaozhi_store.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "miniz.h"  // ROM tinfl: inflate without flash cost

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <utility>

namespace aihot {
namespace {

constexpr char kTag[] = "aihot";
constexpr char kNs[] = "aihot";
// TLS handshake (certificate verify) plus the scanner and collector frames.
constexpr uint32_t kTaskStack = 7168;
// The Xiaozhi session keeps ~72 KiB free (largest ~61 KiB, measured): a second
// TLS session needs its 8 KiB record buffer contiguous plus handshake scratch.
constexpr size_t kNeedFree = 40 * 1024;
constexpr size_t kNeedLargest = 16 * 1024;
constexpr int64_t kRequestDeadlineUs = 9 * 1000 * 1000;
// gzip bodies are 3-8 KB today (the 11 KB weekly Markdown is 6 KB). They arrive
// while TLS holds its buffers, so they are kept in 1 KB pieces that fit the
// small free gaps: one 7 KB block there split the 40 KB free block that the
// inflate needs (measured during Xiaozhi speech: 21-25 KB left, inflate
// refused). The inflated JSON is held whole, so tinfl needs no separate 32 KB
// window, only its ~11 KB state; TLS is already closed when it runs.
constexpr size_t kPieceBytes = 1024;
constexpr size_t kMaxGzip = 16 * 1024;
constexpr size_t kMaxInflated = 40 * 1024;

std::atomic<bool> s_busy{false};
std::atomic<bool> s_cancel{false};

// Shared by caller and task; whichever finishes second frees it.
struct Job {
    Query query;
    char text[kTextBytes] = {};
    Result result = Result::Network;
    std::atomic<bool> done{false};
    std::atomic<bool> released{false};
};

void release(Job *job) {
    if (job->released.exchange(true, std::memory_order_acq_rel)) delete job;
}

// AIHOT asks clients for an anonymous actor id in the User-Agent. Like the
// browser, each device makes its own random one; no account is involved.
void user_agent(char *out, size_t capacity) {
    std::string actor = store_get_string(kNs, "actor", "");
    if (actor.size() != 36) {
        uint8_t b[16];
        for (int i = 0; i < 16; i += 4) {
            const uint32_t r = esp_random();
            std::memcpy(b + i, &r, 4);
        }
        b[6] = (b[6] & 0x0F) | 0x40;  // UUID version 4
        b[8] = (b[8] & 0x3F) | 0x80;
        char id[37];
        std::snprintf(id, sizeof(id), "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                      b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
        actor = id;
        store_set_string(kNs, "actor", actor);
    }
    std::snprintf(out, capacity, "aihot-api/2.0.0 aihot-actor/%s", actor.c_str());
}

bool url(const Query &q, char *out, size_t capacity) {
    const unsigned limit = q.kind == Kind::Hot ? (q.limit ? q.limit : kMaxHot) : (q.limit ? q.limit : 5);
    int n = 0;
    if (q.kind == Kind::Hot) n = std::snprintf(out, capacity, "https://aihot.news/api/v1/hot-topics");
    // Reports use AIHOT's agent Markdown: ~40% smaller than the JSON reports,
    // so the inflated text fits beside Xiaozhi speech (17 KB JSON did not).
    else if (q.kind == Kind::Daily) n = std::snprintf(out, capacity, "https://aihot.news/api/v1/agent/daily");
    else if (q.kind == Kind::Weekly) n = std::snprintf(out, capacity, "https://aihot.news/api/v1/agent/weekly");
    else {
        // Keywords search all items, by default over the week; the latest
        // selection defaults to the past day.
        char keywords[3 * 63 + 1] = "";
        if (q.text[0] && !netease::url_encode(q.text, keywords, sizeof(keywords))) return false;
        const bool week = q.days ? q.days == 7 : q.text[0] != 0;
        n = std::snprintf(out, capacity, "https://aihot.news/api/v1/items?mode=%s&window=%s&limit=%u%s%s%s%s",
                          q.text[0] ? "all" : "selected", week ? "7d" : "24h", limit,
                          q.category[0] ? "&category=" : "", q.category, q.text[0] ? "&q=" : "", keywords);
    }
    return n > 0 && static_cast<size_t>(n) < capacity;
}

void log_heap(const char *what, size_t need) {
    ESP_LOGW(kTag, "%s: need %u, free=%u largest=%u", what, (unsigned)need, (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

// The gzip body as a chain of 1 KB pieces, kept until TLS is closed.
struct Body {
    struct Piece {
        Piece *next;
        size_t used;
        uint8_t data[kPieceBytes];
    };
    Piece *head = nullptr, *tail = nullptr;
    size_t size = 0;

    ~Body() {
        while (head) pop_front();
    }
    void pop_front() {
        Piece *next = head->next;
        std::free(head);
        head = next;
        if (!head) tail = nullptr;
    }
    Result append(const char *chunk, size_t n) {
        if (size + n > kMaxGzip) return Result::Parse;
        while (n) {
            if (!tail || tail->used == kPieceBytes) {
                auto *piece = static_cast<Piece *>(std::malloc(sizeof(Piece)));
                if (!piece) {
                    log_heap("No room for gzip piece", sizeof(Piece));
                    return Result::NoMemory;
                }
                piece->next = nullptr;
                piece->used = 0;
                (tail ? tail->next : head) = piece;
                tail = piece;
            }
            const size_t take = std::min(n, kPieceBytes - tail->used);
            std::memcpy(tail->data + tail->used, chunk, take);
            tail->used += take;
            size += take;
            chunk += take;
            n -= take;
        }
        return Result::Ok;
    }
    // Copies n bytes starting at byte from of the body.
    bool copy(size_t from, uint8_t *out, size_t n) const {
        if (from + n > size) return false;
        for (const Piece *p = head; p && n; p = p->next) {
            if (from >= p->used) { from -= p->used; continue; }
            const size_t take = std::min(n, p->used - from);
            std::memcpy(out, p->data + from, take);
            out += take;
            n -= take;
            from = 0;
        }
        return n == 0;
    }
};

using Text = std::unique_ptr<uint8_t, decltype(&std::free)>;

// Inflates the pieces in order with the ROM tinfl, freeing each once used,
// and checks length and CRC. The largest block (the reply, at most 11 KB for
// reports, 7 KB otherwise today) is taken first, then the ~11 KB tinfl state.
Result inflate(Body &body, Text *text, size_t *text_size) {
    size_t offset = 0;
    uint8_t trailer[8];
    if (body.size < 18 || !gzip_header(body.head->data, body.head->used, &offset) ||
        !body.copy(body.size - 8, trailer, sizeof(trailer))) {
        ESP_LOGW(kTag, "Bad gzip body: %u bytes", (unsigned)body.size);
        return Result::Parse;
    }
    uint32_t crc = 0, size = 0;
    gzip_trailer(trailer, &crc, &size);
    if (!size || size > kMaxInflated || offset + 8 >= body.size) {
        ESP_LOGW(kTag, "Bad gzip size: %u -> %u", (unsigned)body.size, (unsigned)size);
        return Result::Parse;
    }
    Text json(static_cast<uint8_t *>(std::malloc(size)), std::free);
    if (!json) {
        log_heap("No room for reply", size);
        return Result::NoMemory;
    }
    std::unique_ptr<tinfl_decompressor, decltype(&std::free)> inflator(
        static_cast<tinfl_decompressor *>(std::malloc(sizeof(tinfl_decompressor))), std::free);
    if (!inflator) {
        log_heap("No room for inflator", sizeof(tinfl_decompressor));
        return Result::NoMemory;
    }
    tinfl_init(inflator.get());
    size_t deflate_left = body.size - 8 - offset, produced = 0;
    tinfl_status status = TINFL_STATUS_FAILED;
    while (body.head && deflate_left) {
        const size_t avail = std::min(body.head->used - offset, deflate_left);
        const uint8_t *in = body.head->data + offset;
        offset = 0;
        deflate_left -= avail;
        size_t in_n = avail, out_n = size - produced;
        const mz_uint32 flags = TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF | (deflate_left ? TINFL_FLAG_HAS_MORE_INPUT : 0);
        status = tinfl_decompress(inflator.get(), in, &in_n, json.get(), json.get() + produced, &out_n, flags);
        produced += out_n;
        body.pop_front();
        if (status != TINFL_STATUS_NEEDS_MORE_INPUT || in_n != avail) break;
    }
    inflator.reset();
    while (body.head) body.pop_front();
    if (status != TINFL_STATUS_DONE || produced != size || crc32(json.get(), produced) != crc) {
        ESP_LOGW(kTag, "Inflate failed: status=%d out=%u/%u", (int)status, (unsigned)produced, (unsigned)size);
        return Result::Parse;
    }
    ESP_LOGI(kTag, "Inflated %u bytes, free=%u largest=%u", (unsigned)produced, (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    *text = std::move(json);
    *text_size = produced;
    return Result::Ok;
}

Result get(Job &job) {
    const Query &q = job.query;
    char address[320];
    if (!url(q, address, sizeof(address))) return Result::Parse;
    char agent[96];
    user_agent(agent, sizeof(agent));
    const unsigned limit = q.limit ? q.limit : (q.kind == Kind::Hot ? kMaxHot : 5);
    Writer out{job.text, sizeof(job.text)};
    HotCollector hot{out, limit};
    NewsCollector news{out, limit};
    JsonScanner::Sink sink = HotCollector::sink;
    void *collector = &hot;
    if (q.kind == Kind::News) sink = NewsCollector::sink, collector = &news;
    JsonScanner scanner(sink, collector);
    esp_http_client_config_t cfg{};
    cfg.url = address;
    cfg.timeout_ms = 6000;
    cfg.buffer_size = 1024;
    cfg.buffer_size_tx = 512;
    cfg.user_agent = agent;
    cfg.disable_auto_redirect = true;
    cfg.keep_alive_enable = false;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return Result::NoMemory;
    esp_http_client_set_header(client, "Accept", "application/json");
    // AIHOT answers Accept-Encoding: identity with HTTP 406 (compressed only).
    esp_http_client_set_header(client, "Accept-Encoding", "gzip");
    Result result = Result::Network;
    Body body;
    bool gzip = false, first = true, downloaded = false;
    const int64_t deadline = esp_timer_get_time() + kRequestDeadlineUs;
    do {
        if (esp_http_client_open(client, 0) != ESP_OK) break;
        const int64_t length = esp_http_client_fetch_headers(client);
        if (length < 0) break;
        const int status = esp_http_client_get_status_code(client);
        if (status != 200) {
            ESP_LOGW(kTag, "HTTP %d", status);
            result = status == 429 ? Result::RateLimited : Result::Http;
            break;
        }
        char chunk[512];
        for (;;) {
            if (s_cancel.load(std::memory_order_acquire) || esp_timer_get_time() > deadline) { result = Result::Timeout; break; }
            const int n = esp_http_client_read(client, chunk, sizeof(chunk));
            if (n < 0) break;
            if (n == 0) {
                if (!esp_http_client_is_complete_data_received(client)) break;
                if (gzip) downloaded = true;
                else result = scanner.complete() ? Result::Ok : scanner.failed() ? Result::Parse : Result::Network;
                break;
            }
            if (first) {
                // JSON never starts with 0x1F; an uncompressed reply still streams.
                first = false;
                gzip = static_cast<uint8_t>(chunk[0]) == 0x1F;
                if (gzip && length > static_cast<int64_t>(kMaxGzip)) { result = Result::Parse; break; }
            }
            if (gzip) {
                const Result kept = body.append(chunk, static_cast<size_t>(n));
                if (kept != Result::Ok) { result = kept; break; }
            } else if (!scanner.feed(chunk, static_cast<size_t>(n))) {
                result = Result::Parse;
                break;
            }
        }
    } while (false);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    const bool report = q.kind == Kind::Daily || q.kind == Kind::Weekly;
    if (report && result == Result::Ok) {
        ESP_LOGW(kTag, "Report arrived uncompressed");  // AIHOT sends these compressed only
        result = Result::Parse;
    }
    if (downloaded) {
        Text text(nullptr, std::free);
        size_t size = 0;
        result = inflate(body, &text, &size);
        if (result == Result::Ok && report) {
            report_markdown(reinterpret_cast<const char *>(text.get()), size, out);
        } else if (result == Result::Ok) {
            result = scanner.feed(reinterpret_cast<const char *>(text.get()), size) && scanner.complete() ? Result::Ok
                                                                                                    : Result::Parse;
        }
    }
    if (result == Result::Ok && !out.entries) result = Result::Empty;
    return result;
}

void task(void *arg) {
    auto *job = static_cast<Job *>(arg);
    job->result = get(*job);
    job->done.store(true, std::memory_order_release);
    release(job);
    s_busy.store(false, std::memory_order_release);
    vTaskDelete(nullptr);
}

}  // namespace

Result fetch(const Query &query, std::string *text, uint32_t timeout_ms) {
    text->clear();
    if (esp_get_free_heap_size() < kNeedFree || heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < kNeedLargest) {
        ESP_LOGW(kTag, "Skip fetch: free=%u largest=%u", (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        return Result::NoMemory;
    }
    bool idle = false;
    if (!s_busy.compare_exchange_strong(idle, true)) return Result::Busy;
    auto *job = new (std::nothrow) Job;
    if (!job) { s_busy.store(false); return Result::NoMemory; }
    job->query = query;
    s_cancel.store(false, std::memory_order_release);
    if (xTaskCreate(task, "aihot", kTaskStack, job, 4, nullptr) != pdPASS) {
        delete job;
        s_busy.store(false);
        return Result::NoMemory;
    }
    const int64_t deadline = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    while (!job->done.load(std::memory_order_acquire) && esp_timer_get_time() < deadline) vTaskDelay(pdMS_TO_TICKS(20));
    Result result = Result::Timeout;
    if (job->done.load(std::memory_order_acquire)) {
        result = job->result;
        if (result == Result::Ok) text->assign(job->text);
    } else {
        s_cancel.store(true, std::memory_order_release);  // the task ends its request and frees the job
        ESP_LOGW(kTag, "Fetch timed out after %u ms", (unsigned)timeout_ms);
    }
    release(job);
    return result;
}

}  // namespace aihot
