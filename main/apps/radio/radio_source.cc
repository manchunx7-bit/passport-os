#include "radio_source.h"
#include "radio_hls.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <new>
#include <strings.h>

namespace { constexpr char kTag[] = "radio_hls"; }
struct RadioSource::Hls {
    radio_hls::Playlist list;
    char url[radio_hls::kUrl]{};
    char redirect_base[radio_hls::kUrl]{};
    char line[1024]{};
    size_t index{};
    uint64_t next{};
    int64_t advanced_at{};
    uint32_t segment_offset{};
    uint8_t segment_retries{};
};
RadioSource::~RadioSource() {
    close_http();
    if (hls_ && workspace_) hls_->~Hls();
    else delete hls_;
}
void RadioSource::close_http() {
    if (client_) { esp_http_client_close(client_); esp_http_client_cleanup(client_); client_ = nullptr; }
    sliced_ = false;
}
esp_err_t RadioSource::event(esp_http_client_event_t *event) {
    if (event->event_id != HTTP_EVENT_ON_HEADER || !event->user_data || !event->header_key || !event->header_value) return ESP_OK;
    auto &self = *static_cast<RadioSource *>(event->user_data);
    if (!strcasecmp(event->header_key, "Content-Type")) std::snprintf(self.mime_, sizeof(self.mime_), "%s", event->header_value);
    if (!strcasecmp(event->header_key, "Content-Length")) self.content_length_ = std::strtoul(event->header_value, nullptr, 10);
    if (!strcasecmp(event->header_key, "icy-metaint")) {
        const unsigned long n = std::strtoul(event->header_value, nullptr, 10);
        if (n <= 16 * 1024 * 1024) self.icy_interval_ = n;
    }
    return ESP_OK;
}
bool RadioSource::request(const char *url, uint32_t range_offset, int timeout_ms) {
    close_http();
    status_ = 0;
    mime_[0] = 0;
    icy_interval_ = 0;
    content_length_ = 0;
    redirected_ = false;
    if (cancelled() || (!radio_hls::starts(url, "http://") && !radio_hls::starts(url, "https://"))) return false;
    esp_http_client_config_t cfg{};
    cfg.url = url; cfg.timeout_ms = timeout_ms; cfg.buffer_size = 1024; cfg.buffer_size_tx = tx_bytes_;
    cfg.user_agent = agent_;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.event_handler = event; cfg.user_data = this; cfg.keep_alive_enable = true;
    client_ = esp_http_client_init(&cfg);
    if (!client_) { oom_ = true; return false; }
    esp_http_client_set_header(client_, "Accept-Encoding", "identity");
    esp_http_client_set_header(client_, "Icy-MetaData", "0");
    if (referer_) esp_http_client_set_header(client_, "Referer", referer_);
    if (range_offset) {
        char range[32];
        std::snprintf(range, sizeof(range), "bytes=%lu-", static_cast<unsigned long>(range_offset));
        esp_http_client_set_header(client_, "Range", range);
    }
    for (unsigned redirects = 0; redirects <= 4 && !cancelled(); ++redirects) {
        mime_[0] = 0; icy_interval_ = 0; content_length_ = 0; status_ = 0;
        if (esp_http_client_open(client_, 0) != ESP_OK || esp_http_client_fetch_headers(client_) < 0) return false;
        const int status = esp_http_client_get_status_code(client_);
        status_ = status;
        if (status >= 200 && status < 300) { redirected_ = redirects != 0; return true; }
        if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308) {
            ESP_LOGW(kTag, "HTTP status %d", status); return false;
        }
        if (esp_http_client_set_redirection(client_) != ESP_OK) return false;
        esp_http_client_close(client_);
    }
    return false;
}
bool RadioSource::playlist(bool initial, bool already_open, int timeout_ms) {
    const int req_timeout = timeout_ms ? timeout_ms : (initial ? 6000 : kHlsConnectTimeoutMs);
    for (unsigned depth = 0; depth < 3 && !cancelled(); ++depth) {
        if (!(depth == 0 && already_open) &&
            !request(hls_->url, 0, req_timeout)) return false;
        // IDF 5.5 get_url() adds the default port and strips the query. Keep
        // the original signed URL for reloads, resolve children against the
        // final path only when the server actually redirected us.
        const char *base = hls_->url;
        if (redirected_) {
            if (esp_http_client_get_url(client_, hls_->redirect_base, sizeof(hls_->redirect_base)) != ESP_OK) return false;
            base = hls_->redirect_base;
        }
        hls_->list.reset(hls_->next, initial);
        size_t used = 0, total = 0;
        uint8_t chunk[256];
        bool done = false;
        const int64_t deadline = esp_timer_get_time() + 10000000;
        while (!cancelled() && esp_timer_get_time() < deadline) {
            const int n = esp_http_client_read(client_, reinterpret_cast<char *>(chunk), sizeof(chunk));
            if (n < 0) return false;
            if (!n) { done = esp_http_client_is_complete_data_received(client_); break; }
            total += n;
            if (total > 48 * 1024) return false;
            for (int i = 0; i < n; ++i) {
                if (chunk[i] == '\n') {
                    hls_->line[used] = 0; hls_->list.line(hls_->line, base); used = 0;
                    if (hls_->list.failed) break;
                } else {
                    if (!chunk[i] || used + 1 >= sizeof(hls_->line)) return false;
                    hls_->line[used++] = char(chunk[i]);
                }
            }
            if (hls_->list.failed) break;
        }
        if (used) { hls_->line[used] = 0; hls_->list.line(hls_->line, base); }
        close_http();
        if (!done || !hls_->list.complete()) {
            ESP_LOGW(kTag, "Unsupported, incomplete or oversized HLS playlist"); return false;
        }
        if (hls_->list.master) {
            std::snprintf(hls_->url, sizeof(hls_->url), "%s", hls_->list.variant);
            continue;
        }
        hls_->index = initial && !hls_->list.ended && hls_->list.count > 3 ? hls_->list.count - 3 : 0;
        return true;
    }
    return false;
}
bool RadioSource::next_segment() {
    while (!cancelled()) {
        if (hls_->index < hls_->list.count) {
            const auto &segment = hls_->list.segments[hls_->index];
            // A discontinuity needs a fresh demux/decoder, never concatenate
            // unrelated timestamp/configuration epochs into a live decoder.
            if (hls_->next && (segment.discontinuity || segment.sequence != hls_->next)) {
                ESP_LOGW(kTag, "HLS discontinuity/window gap: reconnecting decoder"); return false;
            }
            const int timeout = hls_->next ? kHlsConnectTimeoutMs : 6000;
            if (!request(segment.url, 0, timeout)) {
                if (cancelled() || !hls_->next || !request(segment.url, 0, kHlsRetryTimeoutMs)) return false;
            }
            ++hls_->index;
            hls_->next = segment.sequence + 1;
            hls_->advanced_at = esp_timer_get_time();
            hls_->segment_offset = 0;
            hls_->segment_retries = 0;
            return true;
        }
        if (hls_->list.ended) { finished_ = true; return false; }
        if (esp_timer_get_time() - hls_->advanced_at > 90000000) return false;
        if (!playlist(false) && (cancelled() || !playlist(false, false, kHlsRetryTimeoutMs))) return false;
        // Refresh immediately when the queue drains. Only wait if the live
        // server has not published the next segment yet.
        if (!hls_->list.count && !hls_->list.ended) {
            for (unsigned i = 0; i < std::min(hls_->list.target * 5, 3u) && !cancelled(); ++i) vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
    return false;
}
bool RadioSource::resume_segment() {
    if (!hls_ || hls_->index == 0 || hls_->index > hls_->list.count ||
        hls_->segment_retries >= kMaxHlsSegmentRetries || cancelled()) {
        return false;
    }
    ++hls_->segment_retries;
    ESP_LOGW(kTag, "HLS segment stalled at %lu B; resuming (%u/%u)",
             static_cast<unsigned long>(hls_->segment_offset),
             static_cast<unsigned>(hls_->segment_retries),
             static_cast<unsigned>(kMaxHlsSegmentRetries));
    const int timeout = hls_->segment_retries == 1 ? kHlsConnectTimeoutMs : kHlsRetryTimeoutMs;
    if (!request(hls_->list.segments[hls_->index - 1].url, hls_->segment_offset, timeout)) {
        return false;
    }
    if (hls_->segment_offset > 0 && status_ != 206) {
        close_http();
        return false;
    }
    return true;
}
bool RadioSource::open(const char *url, uint32_t offset) {
    close_http();
    if (hls_) {
        if (workspace_) hls_->~Hls();
        else delete hls_;
        hls_ = nullptr;
    }
    finished_ = oom_ = redirected_ = sliced_ = false;
    icy_interval_ = 0;
    content_length_ = 0;
    status_ = 0;
    mime_[0] = 0;
    prefix_size_ = prefix_pos_ = 0;
    type_ = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
    range_start_ = offset;
    if (!request(url, range_start_, 6000)) return false;
    if (std::strstr(url, ".m3u8") || strcasestr(mime_, "mpegurl")) {
        static_assert(sizeof(Hls) <= kHlsWorkspaceBytes);
        if (workspace_) {
            if (workspace_bytes_ < sizeof(Hls) || reinterpret_cast<uintptr_t>(workspace_) % alignof(Hls)) return false;
            hls_ = new (workspace_) Hls;
        } else hls_ = new (std::nothrow) Hls;
        if (!hls_) { oom_ = true; return false; }
        if (std::strlen(url) >= sizeof(hls_->url)) return false;
        std::strcpy(hls_->url, url);
        if (!playlist(true, true) || !next_segment()) return false;
    }
    // Inspect actual bytes, not the directory's often incorrect codec label.
    while (prefix_size_ < sizeof(prefix_) && !cancelled()) {
        const int n = esp_http_client_read(client_, reinterpret_cast<char *>(prefix_ + prefix_size_), sizeof(prefix_) - prefix_size_);
        if (n <= 0) break;
        prefix_size_ += n;
        if (hls_) hls_->segment_offset += static_cast<uint32_t>(n);
    }
    if (prefix_size_ < 4) return false;
    if (prefix_size_ >= 377 && prefix_[0] == 0x47 && prefix_[188] == 0x47 && prefix_[376] == 0x47) type_ = ESP_AUDIO_SIMPLE_DEC_TYPE_TS;
    else if ((prefix_[0] == 0xff && (prefix_[1] & 0xf6) == 0xf0) || strcasestr(mime_, "aac")) type_ = ESP_AUDIO_SIMPLE_DEC_TYPE_AAC;
    else if (prefix_[0] == 0xff || std::memcmp(prefix_, "ID3", 3) == 0) {
        // Packed AAC can begin with ID3. HLS defaults to AAC in that case;
        // direct MP3 streams keep their existing ID3 path.
        type_ = hls_ && prefix_[0] == 'I' ? ESP_AUDIO_SIMPLE_DEC_TYPE_AAC : ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
    } else if (!hls_ && strcasestr(mime_, "audio/mpeg")) {
        // Icecast can attach mid-frame. Let the MP3 parser find the next sync
        // rather than rejecting a working stream because byte zero is payload.
        type_ = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
    } else { ESP_LOGW(kTag, "Unsupported media bytes (%s)", mime_); return false; }
    ESP_LOGI(kTag, "Source transport=%s decoder=%d", hls_ ? "HLS" : "direct", int(type_));
    return true;
}
int RadioSource::read(uint8_t *data, size_t size) {
    if (cancelled()) return -1;
    if (prefix_pos_ < prefix_size_) {
        const size_t n = std::min(size, prefix_size_ - prefix_pos_);
        std::memcpy(data, prefix_ + prefix_pos_, n); prefix_pos_ += n; return int(n);
    }
    int64_t stalled_since = 0;
    while (!cancelled()) {
        if (!sliced_) {
            esp_http_client_set_timeout_ms(client_, kReadSliceMs);
            sliced_ = true;
        }
        const int64_t slice_start = esp_timer_get_time();
        const int n = esp_http_client_read(client_, reinterpret_cast<char *>(data), size);
        if (n == -ESP_ERR_HTTP_EAGAIN) {
            // No byte in this slice: keep waiting unless the user moved on or
            // the server has been silent for the whole stall budget.
            if (!stalled_since) stalled_since = slice_start;
            const int64_t elapsed_ms = (esp_timer_get_time() - stalled_since) / 1000;
            if (hls_) {
                if (elapsed_ms < kHlsResumeStallMs) continue;
                if (resume_segment()) { stalled_since = 0; continue; }
                return n;
            }
            if (elapsed_ms < kStallLimitMs) continue;
            return n;
        }
        if (n > 0) {
            if (hls_) hls_->segment_offset += static_cast<uint32_t>(n);
            return n;
        }
        if (n < 0) {
            if (hls_ && !cancelled() && resume_segment()) { stalled_since = 0; continue; }
            return n;
        }
        if (!esp_http_client_is_complete_data_received(client_)) {
            if (hls_ && !cancelled() && resume_segment()) { stalled_since = 0; continue; }
            return -1;
        }
        if (!hls_) { finished_ = true; return 0; }
        if (!next_segment()) return finished_ ? 0 : -1;
        stalled_since = 0;
    }
    return -1;
}
