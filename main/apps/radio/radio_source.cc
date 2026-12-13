#include "radio_source.h"
#include "radio_hls.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <charconv>
#include <cstring>
#include <cstdlib>
#include <new>
#include <strings.h>

namespace {
constexpr char kTag[] = "radio_hls";
uint32_t segment_path_hash(const char *url) {
    uint32_t hash = 2166136261u;
    while (*url && *url != '?' && *url != '#') hash = (hash ^ static_cast<uint8_t>(*url++)) * 16777619u;
    return hash;
}

// Return the exclusive end for a single byte range with a known file size.
uint32_t parse_range(const char *value, uint32_t &first, uint32_t &total) {
    if (strncasecmp(value, "bytes ", 6)) return 0;
    const char *end = value + std::strlen(value);
    const auto start = std::from_chars(value + 6, end, first);
    if (start.ec != std::errc{} || start.ptr == end || *start.ptr != '-') return 0;
    uint32_t last;
    const auto stop = std::from_chars(start.ptr + 1, end, last);
    if (stop.ec != std::errc{} || stop.ptr == end || *stop.ptr != '/') return 0;
    const auto size = std::from_chars(stop.ptr + 1, end, total);
    if (size.ec != std::errc{} || size.ptr != end || last < first || last >= total) return 0;
    return last + 1;
}
}
struct RadioSource::Hls {
    radio_hls::Playlist list;
    char url[radio_hls::kUrl]{};
    char redirect_base[radio_hls::kUrl]{};
    char line[1024]{};
    size_t index{};
    uint64_t next{};
    bool opened_segment{};
};
int64_t RadioSource::buffer_wait_us() const {
    return (hls_ ? std::max(20u, 2 * hls_->list.target + 1) : 20u) * INT64_C(1000000);
}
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
    if (!strcasecmp(event->header_key, "Content-Range")) {
        self.range_end_ = parse_range(event->header_value, self.range_first_, self.range_total_);
    }
    if (!strcasecmp(event->header_key, "icy-metaint")) {
        const unsigned long n = std::strtoul(event->header_value, nullptr, 10);
        if (n <= 16 * 1024 * 1024) self.icy_interval_ = n;
    }
    return ESP_OK;
}
bool RadioSource::request(const char *url, uint32_t range_offset, int timeout_ms, bool reuse) {
    if (!reuse) close_http();
    status_ = 0;
    mime_[0] = 0;
    icy_interval_ = 0;
    content_length_ = 0;
    redirected_ = false;
    if (cancelled() || (!radio_hls::starts(url, "http://") && !radio_hls::starts(url, "https://"))) return false;
    if (!reuse) {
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
    } else {
        esp_http_client_set_timeout_ms(client_, timeout_ms);
        sliced_ = false;
    }
    if (range_offset || range_bytes_) {
        char range[32];
        if (range_bytes_) {
            const auto end = std::min<uint64_t>(UINT32_MAX, uint64_t(range_offset) + range_bytes_ - 1);
            std::snprintf(range, sizeof(range), "bytes=%lu-%lu", (unsigned long)range_offset, (unsigned long)end);
        } else {
            std::snprintf(range, sizeof(range), "bytes=%lu-", static_cast<unsigned long>(range_offset));
        }
        esp_http_client_set_header(client_, "Range", range);
    }
    for (unsigned redirects = 0; redirects <= 4 && !cancelled(); ++redirects) {
        mime_[0] = 0; icy_interval_ = 0; content_length_ = 0; status_ = 0;
        range_end_ = 0;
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
        // Reconnects start with a fresh decoder. A matching sequence and
        // segment path identify the old live window even after a token rotates.
        if (initial && !hls_->list.ended && live_cursor_ && live_cursor_->next) {
            for (size_t i = 0; i < hls_->list.count; ++i) {
                const auto &segment = hls_->list.segments[i];
                if (segment.sequence + 1 == live_cursor_->next && segment_path_hash(segment.url) == live_cursor_->path_hash) {
                    hls_->index = std::max(hls_->index, i + 1);
                    hls_->next = live_cursor_->next;
                    break;
                }
            }
        }
        return true;
    }
    return false;
}
bool RadioSource::next_segment() {
    const int64_t started = esp_timer_get_time();
    while (!cancelled()) {
        if (hls_->index < hls_->list.count) {
            const auto &segment = hls_->list.segments[hls_->index];
            // A discontinuity needs a fresh demux/decoder, never concatenate
            // unrelated timestamp/configuration epochs into a live decoder.
            if (hls_->opened_segment && (segment.discontinuity || segment.sequence != hls_->next)) {
                ESP_LOGW(kTag, "HLS discontinuity/window gap: reconnecting decoder"); return false;
            }
            const int timeout = hls_->next ? kHlsConnectTimeoutMs : 6000;
            if (!request(segment.url, 0, timeout)) {
                if (cancelled() || !hls_->next || !request(segment.url, 0, kHlsRetryTimeoutMs)) return false;
            }
            ++hls_->index;
            hls_->next = segment.sequence + 1;
            hls_->opened_segment = true;
            return begin_media(segment.url, 0, false);
        }
        if (hls_->list.ended) { finished_ = true; return false; }
        const int64_t deadline = std::max(12u, 3 * hls_->list.target) * INT64_C(1000000);
        if (esp_timer_get_time() - started >= deadline) return false;
        if (!playlist(false) && (cancelled() || !playlist(false, false, kHlsRetryTimeoutMs))) return false;
        // Refresh immediately when the queue drains. Only wait if the live
        // server has not published the next segment yet.
        if (!hls_->list.count && !hls_->list.ended) {
            for (unsigned i = 0; i < hls_->list.target * 5 && !cancelled(); ++i) vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
    return false;
}
bool RadioSource::open(const char *url, uint32_t offset) {
    return open_impl(url, offset, false);
}
bool RadioSource::open_episode(const char *url, uint32_t offset) {
    // Signed request lines may exceed the live radio default. Leave room for
    // the HTTP headers and preserve any larger per-client configuration.
    if (!url) return false;
    tx_bytes_ = std::max(tx_bytes_, static_cast<int>(std::strlen(url)) + 256);
    return open_impl(url, offset, true);
}
bool RadioSource::resume_episode(uint32_t offset, uint8_t *scratch, size_t scratch_bytes) {
    if (offset == 0 || status_ == 206) return !cancelled();
    if (status_ != 200 || hls_ || !scratch || !scratch_bytes ||
        (media_total_ && offset >= media_total_)) return false;
    // Some CDNs ignore Range. Keep the bookmark and discard the prefix
    // before decoding. A trickle must not keep the player seeking forever.
    uint32_t window_start = offset;
    int64_t window_at = esp_timer_get_time();
    while (offset) {
        const int n = read(scratch, std::min<size_t>(offset, scratch_bytes));
        if (n <= 0) return false;
        offset -= static_cast<uint32_t>(n);
        if (window_start - offset >= 8192) {
            window_start = offset;
            window_at = esp_timer_get_time();
        } else if (offset && esp_timer_get_time() - window_at >= INT64_C(20000000)) {
            return false;
        }
    }
    return !cancelled();
}
bool RadioSource::begin_media(const char *url, uint32_t offset, bool allow_restart) {
    media_url_ = url;
    media_offset_ = offset;
    media_total_ = 0;
    media_retries_ = 0;
    return accept_media_response(allow_restart);
}
bool RadioSource::accept_media_response(bool allow_restart) {
    if (status_ == 200 && (allow_restart || media_offset_ == 0)) {
        if (media_total_ && content_length_ && content_length_ != media_total_) return false;
        media_offset_ = 0;
        if (content_length_) media_total_ = content_length_;
        range_end_ = media_total_;
        return true;
    }
    if (status_ != 206 || !range_end_ || range_first_ != media_offset_ || icy_interval_ ||
        (content_length_ && content_length_ != range_end_ - range_first_) ||
        (media_total_ && range_total_ != media_total_)) return false;
    media_total_ = range_total_;
    return true;
}
bool RadioSource::reopen_media(bool continuation, bool allow_restart) {
    if (!media_url_ || icy_interval_ || (media_total_ && media_offset_ >= media_total_)) return false;
    while (!cancelled()) {
        // A CDN may cap each valid 206. Its next strictly advancing range
        // is ordinary delivery; only a failed read or request costs a retry.
        if (!continuation) {
            if (media_retries_ >= kMaxMediaRetries) break;
            ++media_retries_;
            retry_mark_ = media_offset_;
            ESP_LOGW(kTag, "Media reconnect at %lu B (%u/%u)", static_cast<unsigned long>(media_offset_),
                     unsigned(media_retries_), unsigned(kMaxMediaRetries));
        }
        // Live HLS keeps its short budgets; a song/episode reconnect gets the
        // full open budget (DNS + TCP + TLS on a C3 can exceed 2.5 s).
        const int timeout = !hls_ ? 6000 : media_retries_ < 2 ? kHlsConnectTimeoutMs : kHlsRetryTimeoutMs;
        // An exhausted bounded 206 already points at the final CDN. Issue the
        // next GET over the same connection; only failures reopen the Studio URL.
        if (!request(media_url_, media_offset_, timeout, continuation && range_bytes_ && client_)) {
            if (oom_ || (status_ >= 400 && status_ < 500)) break;
            continuation = false;
            continue;
        }
        if (accept_media_response(allow_restart)) return true;
        ESP_LOGW(kTag, "Media range rejected (HTTP %d)", status_);
        break;
    }
    close_http();
    return false;
}
bool RadioSource::open_impl(const char *url, uint32_t offset, bool episode) {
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
    media_url_ = nullptr;
    media_offset_ = media_total_ = media_retries_ = 0;
    if (!request(url, offset, 6000)) return false;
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
    } else if (episode && !begin_media(url, offset, true)) return false;
    const int initial_status = status_;
    const bool bookmark = episode && media_offset_ > 0;
    const int64_t sniff_started = esp_timer_get_time();
    // Inspect actual bytes, not the directory's often incorrect codec label.
    while (prefix_size_ < sizeof(prefix_) && !cancelled()) {
        bool restart_prefix = false;
        const int n = read_body(prefix_ + prefix_size_, sizeof(prefix_) - prefix_size_, &restart_prefix);
        if (restart_prefix) { prefix_size_ = 0; continue; }
        if (n <= 0) {
            if (n < 0) close_http();
            break;
        }
        prefix_size_ += n;
        const int64_t sniff_us = esp_timer_get_time() - sniff_started;
        if (sniff_us >= INT64_C(6000000) || (prefix_size_ >= 4 && sniff_us >= INT64_C(1500000))) break;
    }
    if (prefix_size_ < 4 || cancelled()) return false;
    // Clients need to know whether the initial bookmark was honored even
    // when reading the prefix itself required a subsequent range request.
    status_ = initial_status;
    // At a confirmed bookmark the prefix starts inside a known MP3 file.
    // Frame payload can look like another codec's signature by coincidence.
    if (bookmark &&
        (strcasestr(mime_, "audio/mpeg") || strcasestr(mime_, "application/octet-stream"))) {
        type_ = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
    } else if ((prefix_size_ >= 377 && prefix_[0] == 0x47 && prefix_[188] == 0x47 && prefix_[376] == 0x47) ||
               (hls_ && prefix_[0] == 0x47 && strcasestr(mime_, "video/mp2t"))) type_ = ESP_AUDIO_SIMPLE_DEC_TYPE_TS;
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
        std::memcpy(data, prefix_ + prefix_pos_, n);
        prefix_pos_ += n;
        return int(n);
    }
    return read_body(data, size);
}
int RadioSource::read_body(uint8_t *data, size_t size, bool *restart_prefix) {
    if (finished_) return 0;
    if (!client_) return -1;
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
            if (elapsed_ms < (hls_ ? kHlsResumeStallMs : kStallLimitMs)) continue;
        }
        if (n > 0) {
            if (media_url_) {
                const uint32_t limit = range_end_ ? range_end_ : UINT32_MAX;
                if (media_offset_ > limit || static_cast<unsigned>(n) > limit - media_offset_) {
                    close_http();
                    return -1;
                }
                media_offset_ += n;
                if (media_retries_ && media_offset_ >= retry_mark_ &&
                    media_offset_ - retry_mark_ >= kRetryRefillBytes) media_retries_ = 0;
            }
            return n;
        }
        const bool body_complete = n == 0 && esp_http_client_is_complete_data_received(client_);
        if (body_complete && (!media_total_ || media_offset_ == media_total_)) {
            if (!hls_) { finished_ = true; return 0; }
            if (live_cursor_ && !hls_->list.ended) {
                live_cursor_->next = hls_->next;
                live_cursor_->path_hash = segment_path_hash(media_url_);
            }
            if (!next_segment()) return finished_ ? 0 : -1;
        } else {
            const bool continuation = body_complete && range_end_ && media_offset_ == range_end_;
            // A full response can replace the sniffed prefix while every
            // byte of this resource still lives exclusively in that prefix.
            const bool can_restart = restart_prefix && media_offset_ == prefix_size_;
            if (!reopen_media(continuation, can_restart)) return n < 0 ? n : -1;
            if (can_restart && prefix_size_ && media_offset_ == 0) {
                *restart_prefix = true;
                return 0;
            }
        }
        stalled_since = 0;
    }
    return -1;
}
