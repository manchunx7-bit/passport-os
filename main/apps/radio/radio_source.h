#pragma once
#include "esp_http_client.h"
#include "simple_dec/esp_audio_simple_dec.h"
#include <cstddef>
#include <cstdint>

// All HTTP ownership remains in one session; the reader is joined before close.
class RadioSource {
public:
    // Kept only across reconnects to the same live station. The reader owns
    // the cursor until it is joined, including when a session is cancelled.
    struct LiveCursor { uint64_t next{}; uint32_t path_hash{}; };
    void set_live_cursor(LiveCursor *cursor) { live_cursor_ = cursor; }
    int64_t buffer_wait_us() const;
    using Cancelled = bool (*)(void *);
    static constexpr size_t kHlsWorkspaceBytes = 6000;
    // Body reads wait in short slices so a station change can abandon a
    // stalled connection within one slice; only kStallLimitMs of continuous
    // silence counts as a broken stream (same tolerance as the 6 s connect).
    static constexpr int kReadSliceMs = 500;
    static constexpr int kStallLimitMs = 6000;
    static constexpr int kHlsResumeStallMs = 1000;
    static constexpr int kHlsConnectTimeoutMs = 1500;
    static constexpr int kHlsRetryTimeoutMs = 2500;
    static constexpr uint8_t kMaxMediaRetries = 2;
    // Healthy delivery after a reconnect refills the budget: a long song or
    // episode may survive any number of well-separated network blips.
    static constexpr uint32_t kRetryRefillBytes = 64 * 1024;
    RadioSource(Cancelled cancelled, void *context, void *workspace = nullptr, size_t workspace_bytes = 0)
        : cancelled_(cancelled), context_(context), workspace_(workspace), workspace_bytes_(workspace_bytes) {}
    ~RadioSource();
    // Optional client identity and request buffer for long signed URLs (the
    // NetEase CDN); call before open(). Radio keeps the 512 B default.
    void set_client(const char *agent, const char *referer, int tx_bytes, uint16_t range_bytes = 0) {
        agent_ = agent; referer_ = referer; tx_bytes_ = tx_bytes; range_bytes_ = range_bytes;
    }
    // offset > 0 asks for "Range: bytes=offset-"; check status() for 206.
    bool open(const char *url, uint32_t offset = 0);
    // Direct MP3 episodes can reconnect at the next unread byte. The caller
    // keeps url alive until all reads finish or the source is opened again.
    bool open_episode(const char *url, uint32_t offset = 0);
    // After open_episode, position the next decoder byte at the requested bookmark.
    bool resume_episode(uint32_t offset, uint8_t *scratch, size_t scratch_bytes);
    uint32_t episode_total() const { return hls_ ? 0 : media_total_; }
    int read(uint8_t *data, size_t size);
    bool complete() const { return finished_; }
    bool hls() const { return hls_ != nullptr; }
    bool oom() const { return oom_; }
    uint32_t icy_interval() const { return icy_interval_; }
    esp_audio_simple_dec_type_t type() const { return type_; }
    // Body length of the final response (after redirects); 0 when unknown.
    uint32_t content_length() const { return content_length_; }
    int status() const { return status_; }
private:
    struct Hls;
    Hls *hls_{};
    LiveCursor *live_cursor_{};
    esp_http_client_handle_t client_{};
    Cancelled cancelled_;
    void *context_;
    void *workspace_{};
    size_t workspace_bytes_{};
    bool finished_{}, oom_{}, redirected_{}, sliced_{};
    uint32_t icy_interval_{};
    const char *media_url_{};
    uint32_t media_offset_{}, media_total_{};
    uint32_t range_first_{}, range_end_{}, range_total_{};
    uint8_t media_retries_{};
    uint32_t retry_mark_{};  // media offset at the last costed reconnect
    uint16_t range_bytes_{};
    const char *agent_ = "AI-Passport-Radio/0.2.0-rc.54";
    const char *referer_ = nullptr;
    int tx_bytes_ = 512;
    uint32_t content_length_{};
    int status_{};
    char mime_[80]{};
    uint8_t prefix_[564]{};
    size_t prefix_size_{}, prefix_pos_{};
    esp_audio_simple_dec_type_t type_{ESP_AUDIO_SIMPLE_DEC_TYPE_MP3};
    bool cancelled() const { return cancelled_(context_); }
    static esp_err_t event(esp_http_client_event_t *event);
    bool open_impl(const char *url, uint32_t offset, bool episode);
    bool request(const char *url, uint32_t range_offset = 0, int timeout_ms = 6000,
                 bool reuse = false);
    bool begin_media(const char *url, uint32_t offset, bool allow_restart);
    bool accept_media_response(bool allow_restart);
    bool reopen_media(bool continuation, bool allow_restart);
    int read_body(uint8_t *data, size_t size, bool *restart_prefix = nullptr);
    void close_http();
    bool playlist(bool initial, bool already_open = false, int timeout_ms = 0);
    bool next_segment();
};
