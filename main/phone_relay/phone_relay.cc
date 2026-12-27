#include "phone_relay/phone_relay.h"
#include "phone_relay/audio_frames.h"
#include "phone_relay/phone_page.h"

#include "bsp_audio.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>

#ifndef PHONE_RELAY_PORT
#define PHONE_RELAY_PORT 8080  // Home's upload page and Wi-Fi setup own port 80
#endif

namespace {
using phone_relay::End;
using phone_relay::FrameFilter;

constexpr char kTag[] = "phone_relay";
constexpr unsigned kServerStack = 4096;
constexpr int kSliceMs = 100;
constexpr int kStallLimitMs = 5000;    // a phone that accepts nothing for this long is gone
constexpr int kAttachLimitMs = 10000;  // page asked to play but never fetched the stream
constexpr int kPcmWaitMs = 1500;       // a sound waits this long for the phone to join
// Files are sent this far ahead of the phone's playback. Browsers start after
// collecting about 37 KB, and the rest rides out Wi-Fi gaps.
constexpr uint32_t kLeadMs = 6000;
constexpr uint32_t kPcmRate = 24000;
constexpr int64_t kPcmIdleUs = INT64_C(60000000);
constexpr uint32_t kActiveMagic = 0x50484f4e;  // "PHON"

enum class Codec : uint8_t { None, Mp3, Aac, Pcm };
constexpr const char *kCodecNames[] = {"", "MP3", "AAC", "PCM"};
constexpr const char *kCodecTypes[] = {"", "audio/mpeg", "audio/aac", "application/octet-stream"};

std::atomic<bool> s_active{false}, s_connected{false};
std::atomic<bool> s_track{false};  // a compressed stream owns the phone
std::atomic<uint32_t> s_sent{0}, s_stalls{0};
SemaphoreHandle_t s_stopped, s_lock, s_pcm_lock;
StaticSemaphore_t s_stopped_storage, s_lock_storage, s_pcm_storage;
int s_listen = -1;

// s_lock: what the phone should play, and its connections.
struct Session {
    uint32_t number;   // changes with every stream, and when one ends
    Codec codec;
    bool live;
    int pending;       // accepted /live request for `number`, or -1
    int events;        // the page's control connection, or -1
    // Last playback report for `number`.
    enum : uint8_t { Silent, Playing, Ended } report;
    uint32_t report_ms;
    int64_t report_at;
    char title[112];
} s_session{0, Codec::None, false, -1, -1, Session::Silent, 0, 0, ""};

// s_pcm_lock: live PCM connection and resampler.
int s_pcm_fd = -1;
int64_t s_pcm_retry_at;
uint8_t s_pcm_out[128];
std::atomic<uint32_t> s_pcm_at{0};  // seconds
std::atomic<bool> s_pcm_wanted{false};  // asks the server task to open a PCM session
std::atomic<uint32_t> s_pcm_stack{UINT32_MAX};  // least free stack seen in a task playing sound
uint32_t s_pcm_hz, s_pcm_phase;
int16_t s_pcm_previous;

// Survive a restart: whether to come back, and what went wrong before (read at /log;
// a phone's media errors are invisible from the device otherwise).
RTC_NOINIT_ATTR uint32_t s_was_active;
constexpr unsigned kNotes = 8;
RTC_NOINIT_ATTR char s_notes[kNotes][80];
RTC_NOINIT_ATTR uint32_t s_note_count;

struct Lock {
    explicit Lock(SemaphoreHandle_t handle) : handle(handle) { xSemaphoreTake(handle, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(handle); }
    SemaphoreHandle_t handle;
};

__attribute__((format(printf, 1, 2))) void note(const char *format, ...) {
    char text[80];
    const unsigned tenths = unsigned(esp_timer_get_time() / 100000);
    const int at = std::snprintf(text, sizeof(text), "%u.%u ", tenths / 10, tenths % 10);
    va_list args;
    va_start(args, format);
    std::vsnprintf(text + at, sizeof(text) - at, format, args);
    va_end(args);
    ESP_LOGI(kTag, "%s", text);
    Lock lock(s_lock);
    std::memcpy(s_notes[s_note_count++ % kNotes], text, sizeof(text));
}

// Waits up to timeout_ms for fd to become readable or writable.
bool ready(int fd, bool write, int timeout_ms) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    timeval wait{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    return select(fd + 1, write ? nullptr : &set, write ? &set : nullptr, nullptr, &wait) > 0;
}

// False when the peer is gone or stalled, the relay stops or the caller gives up.
bool send_all(int fd, const void *data, std::size_t bytes, int limit_ms = kStallLimitMs,
              const phone_relay::Stream *stream = nullptr) {
    auto *next = static_cast<const char *>(data);
    int waited = 0;
    while (bytes) {
        const int n = ::send(fd, next, bytes, MSG_DONTWAIT);
        if (n > 0) {
            next += n;
            bytes -= n;
            waited = 0;
            continue;
        }
        if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOMEM)) return false;
        if (!s_active.load() || waited >= limit_ms || (stream && stream->cancelled(stream->context))) return false;
        if (!ready(fd, true, kSliceMs)) {
            waited += kSliceMs;
            if (waited == kSliceMs) s_stalls.fetch_add(1);
        } else {
            // Writable yet refused (short on buffers): yield instead of spinning.
            vTaskDelay(pdMS_TO_TICKS(10));
            waited += 10;
        }
    }
    return true;
}

std::size_t escape_json(const char *text, char *out) {  // out: twice the text plus NUL
    std::size_t size = 0;
    for (const char *p = text; *p; ++p) {
        if (static_cast<unsigned char>(*p) < 0x20) continue;
        if (*p == '"' || *p == '\\') out[size++] = '\\';
        out[size++] = *p;
    }
    out[size] = 0;
    return size;
}

void drop_events_locked() {
    if (s_session.events < 0) return;
    close(s_session.events);
    s_session.events = -1;
    s_connected.store(false);
}

// Tells the page what to play. Its socket is idle otherwise: refusing these few
// bytes means the phone has not answered for a long time.
void publish_locked() {
    if (s_session.events < 0) return;
    char title[sizeof(s_session.title) * 2]{}, text[sizeof(title) + 80];
    if (s_track.load()) escape_json(s_session.title, title);
    const int size = std::snprintf(text, sizeof(text), "data: {\"g\":%u,\"c\":\"%s\",\"l\":%d,\"v\":%u,\"n\":\"%s\"}\n\n",
        unsigned(s_session.number), kCodecNames[unsigned(s_session.codec)], s_session.live,
        unsigned(bsp_audio_get_master_volume()), title);
    if (::send(s_session.events, text, size, MSG_DONTWAIT) != size) drop_events_locked();
}

void open_session(Codec codec, bool live) {
    Lock lock(s_lock);
    if (codec == Codec::Pcm && s_track.load()) return;  // a compressed stream came first
    ++s_session.number;
    s_session.codec = codec;
    s_session.live = live;
    s_session.report = Session::Silent;
    s_session.report_ms = 0;
    if (s_session.pending >= 0) close(s_session.pending);
    s_session.pending = -1;
    publish_locked();
}

int take_pending(bool pcm = false) {
    Lock lock(s_lock);
    if (pcm != (s_session.codec == Codec::Pcm)) return -1;
    const int fd = s_session.pending;
    s_session.pending = -1;
    return fd;
}

void send_text(int fd, const char *status, const char *type, const char *body, bool head) {
    char header[160];
    const std::size_t size = std::strlen(body);
    const int n = std::snprintf(header, sizeof(header),
        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
        status, type, unsigned(size));
    if (send_all(fd, header, n) && !head) send_all(fd, body, size);
}

void send_log(int fd) {
    static const char header[] = "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nConnection: close\r\n\r\n";
    if (!send_all(fd, header, sizeof(header) - 1)) return;
    for (unsigned i = 0; i < kNotes; ++i) {
        char text[sizeof(s_notes[0]) + 1];
        {
            Lock lock(s_lock);
            std::snprintf(text, sizeof(text), "%.*s", int(sizeof(s_notes[0]) - 1), s_notes[(s_note_count + i) % kNotes]);
        }
        if (!text[0]) continue;
        std::strcat(text, "\n");
        if (!send_all(fd, text, std::strlen(text))) return;
    }
}

void send_info(int fd, bool head) {
    char title[sizeof(s_session.title) * 2], body[sizeof(title) + 176];
    int size;
    {
        Lock lock(s_lock);
        escape_json(s_session.title, title);
        size = std::snprintf(body, sizeof(body), "{\"title\":\"%s\",\"codec\":\"%s\",\"session\":%u,\"at\":%u,", title,
            kCodecNames[unsigned(s_session.codec)], unsigned(s_session.number), unsigned(s_session.report_ms));
    }
    std::snprintf(body + size, sizeof(body) - size,
        "\"connected\":%s,\"sent\":%u,\"stalls\":%u,\"heap\":%u,\"heap_min\":%u,\"stack\":%d}", s_connected.load() ? "true" : "false",
        unsigned(s_sent.load()), unsigned(s_stalls.load()), unsigned(esp_get_free_heap_size()),
        unsigned(esp_get_minimum_free_heap_size()), int(s_pcm_stack.load()));
    send_text(fd, "200 OK", "application/json; charset=utf-8", body, head);
}

// Declared size of a stream for clients that insist on byte ranges.
constexpr uint32_t kTotal = 0x7fffffff;

struct Request {
    char path[96]{};
    char agent[16]{};
    bool head = false, get = false, apple = false;
    bool ranged = false;
    uint32_t first = 0, last = kTotal - 1;
};

void parse_line(Request &r, const char *line, bool first) {
    if (first) {
        r.head = !std::strncmp(line, "HEAD ", 5);
        r.get = !std::strncmp(line, "GET ", 4);
        const char *path = line + (r.head ? 5 : r.get ? 4 : std::strlen(line));
        const std::size_t size = std::min(std::strcspn(path, " "), sizeof(r.path) - 1);
        std::memcpy(r.path, path, size);  // zero-filled
    } else if (!strncasecmp(line, "Range: bytes=", 13)) {
        char *end = nullptr;
        const unsigned long from = std::strtoul(line + 13, &end, 10);
        if (end == line + 13 || *end != '-') return;  // suffix or malformed: plain 200
        const unsigned long to = std::strtoul(end + 1, nullptr, 10);
        if (from >= kTotal || (to && to < from)) return;
        r.ranged = true;
        r.first = from;
        if (end[1] >= '0' && end[1] <= '9' && to < kTotal) r.last = to;
    } else if (!strncasecmp(line, "User-Agent: ", 12)) {
        const char *agent = line + 12;
        const bool chrome = std::strstr(agent, "Chrome/") || std::strstr(agent, "Firefox/");
        const char *known = nullptr;
        for (const char *name : {"AppleCoreMedia", "iPhone", "iPad", "Macintosh", "Android", "Windows"})
            if (!known && std::strstr(agent, name)) known = name;
        r.apple = known && (*known == 'A' ? known[1] == 'p' : *known == 'i' || (*known == 'M' && !chrome));
        if (!known) known = agent;
        std::memcpy(r.agent, known, std::min(std::strcspn(known, "/ ;"), sizeof(r.agent) - 1));  // zero-filled
    }
}

uint32_t query(const char *path, const char *name) {  // name includes '='
    const char *at = std::strchr(path, '?');
    for (; at; at = std::strchr(at + 1, '&'))
        if (!std::strncmp(at + 1, name, std::strlen(name))) return std::strtoul(at + 1 + std::strlen(name), nullptr, 10);
    return 0;
}

// These return true when ownership of fd moved on.
bool serve_events(int fd, bool head) {
    static const char header[] = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n\r\nretry: 1000\n\n";
    if (!send_all(fd, header, sizeof(header) - 1) || head) return false;
    Lock lock(s_lock);
    if (s_session.events >= 0) {
        // Only the newest page listens. The old one must not reconnect and fight.
        static const char bye[] = "event: bye\ndata: 0\n\n";
        ::send(s_session.events, bye, sizeof(bye) - 1, MSG_DONTWAIT);
        drop_events_locked();
    }
    s_session.events = fd;
    s_connected.store(true);
    publish_locked();
    return s_session.events == fd;
}

bool serve_live(int fd, const Request &r) {
    const uint32_t number = query(r.path, "g=");
    Codec codec;
    {
        Lock lock(s_lock);
        codec = number == s_session.number ? s_session.codec : Codec::None;
    }
    if (codec == Codec::None) {
        send_text(fd, "410 Gone", "text/plain", "No such stream", r.head);
        return false;
    }
    const char *type = kCodecTypes[unsigned(codec)];
    char header[256];
    int n;
    // iOS first asks for two bytes and gives up unless the answer is a 206. The
    // probe gets a frame sync word and must not take the stream from anyone.
    const bool probe = r.ranged && r.last - r.first < 1024;
    if (probe || (r.ranged && r.apple)) {
        n = std::snprintf(header, sizeof(header),
            "HTTP/1.1 206 Partial Content\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\n"
            "Content-Range: bytes %u-%u/%u\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
            type, unsigned(r.first), unsigned(r.last), unsigned(kTotal), unsigned(r.last - r.first + 1));
    } else {
        // Body without a length or ranges, like an Icecast station.
        n = std::snprintf(header, sizeof(header),
            "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", type);
    }
    if (!send_all(fd, header, n) || r.head) return false;
    if (probe) {
        const char sync[2] = {'\xff', codec == Codec::Mp3 ? '\xfb' : '\xf1'};
        for (uint32_t at = r.first; at <= r.last; ++at)
            if (!send_all(fd, at < 2 ? &sync[at] : "", 1)) break;
        return false;
    }
    Lock lock(s_lock);
    if (s_session.number != number) return false;
    if (s_session.pending >= 0) close(s_session.pending);
    s_session.pending = fd;
    return true;
}

void accept_report(const char *path) {
    Lock lock(s_lock);
    if (query(path, "g=") != s_session.number) return;
    const uint32_t state = query(path, "p=");
    s_session.report = state == 2 ? Session::Ended : state == 1 ? Session::Playing : Session::Silent;
    s_session.report_ms = query(path, "t=");
    s_session.report_at = esp_timer_get_time();
}

void serve(int fd) {
    Request r;
    char line[160];
    std::size_t size = 0;
    int waited = 0;
    bool first = true, end = false;
    while (!end && waited < 1000 && s_active.load()) {
        if (!ready(fd, false, kSliceMs)) { waited += kSliceMs; continue; }
        char chunk[96];
        const int n = recv(fd, chunk, sizeof(chunk), MSG_DONTWAIT);
        if (n <= 0) break;
        for (int i = 0; i < n && !end; ++i) {
            if (chunk[i] == '\r') continue;
            if (chunk[i] != '\n') {
                if (size < sizeof(line) - 1) line[size++] = chunk[i];  // the rest of a long line is not needed
                continue;
            }
            line[size] = 0;
            end = !size;
            if (size) parse_line(r, line, first);
            first = false;
            size = 0;
        }
        waited += 5;
    }
    bool handed_over = false;
    if (end) {
        const std::size_t length = std::strcspn(r.path, "?");
        auto is = [&](const char *want) {
            return (r.get || r.head) && length == std::strlen(want) && !std::strncmp(r.path, want, length);
        };
        if (is("/info")) send_info(fd, r.head);
        else if (is("/at")) {
            accept_report(r.path);
            static const char done[] = "HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n";
            send_all(fd, done, sizeof(done) - 1);
        } else if (is("/log")) {
            if (r.path[length]) note("page %.60s", r.path + length + 1);
            send_log(fd);
        } else {
            note("%s %.28s%s", r.agent, r.path, r.head ? " HEAD" : r.ranged && r.first ? " range" : "");
            if (is("/")) send_text(fd, "200 OK", "text/html; charset=utf-8", kPhonePage, r.head);
            else if (is("/events")) handed_over = serve_events(fd, r.head);
            else if (is("/live")) handed_over = serve_live(fd, r);
            else send_text(fd, "404 Not Found", "text/plain", "Not found", r.head);
        }
    }
    if (!handed_over) {
        shutdown(fd, SHUT_WR);
        close(fd);
    }
}

void close_idle_pcm() {
    if (s_track.load() || esp_timer_get_time() / 1000000 - s_pcm_at.load() < kPcmIdleUs / 1000000) return;
    Lock pcm(s_pcm_lock);
    if (s_pcm_fd < 0) return;
    close(s_pcm_fd);
    s_pcm_fd = -1;
    open_session(Codec::None, false);
}

void server_task(void *) {
    unsigned ticks = 0;
    uint8_t volume = bsp_audio_get_master_volume();
    while (s_active.load()) {
        if (ready(s_listen, false, kSliceMs)) {
            const int fd = accept(s_listen, nullptr, nullptr);
            if (fd >= 0) serve(fd);
        }
        if (s_pcm_wanted.exchange(false)) open_session(Codec::Pcm, true);
        close_idle_pcm();
        Lock lock(s_lock);
        if (s_session.events < 0) continue;
        char byte;
        const int n = recv(s_session.events, &byte, 1, MSG_DONTWAIT);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
            drop_events_locked();
            continue;
        }
        const uint8_t now = bsp_audio_get_master_volume();
        if (now != volume) { volume = now; publish_locked(); }
        else if (++ticks % 50 == 0 && ::send(s_session.events, ":\n\n", 3, MSG_DONTWAIT) != 3) drop_events_locked();
    }
    ESP_LOGI(kTag, "Server stopped. stack_free=%u", unsigned(uxTaskGetStackHighWaterMark(nullptr)));
    xSemaphoreGive(s_stopped);
    vTaskDelete(nullptr);
}

uint8_t mu_law(int16_t sample) {
    int value = sample;
    const uint8_t sign = value < 0 ? 0x80 : 0;
    value = std::min(value < 0 ? -value : value, 32635) + 132;
    unsigned segment = 7;
    while (segment && !(value & (0x80 << segment))) --segment;
    return static_cast<uint8_t>(~(sign | segment << 4 | (value >> (segment + 3) & 15)));
}

// Speaker hook: runs in whichever task plays the sound, before it reaches the codec,
// whose own pace keeps this in real time. Some of those tasks have 2 KB of stack:
// no formatting, logging or sizeable locals here.
void pcm(const int16_t *samples, std::size_t count, uint32_t hz) {
    if (!s_active.load() || !s_connected.load() || s_track.load() || !hz) return;
    Lock guard(s_pcm_lock);
    const int64_t now = esp_timer_get_time();
    s_pcm_at.store(static_cast<uint32_t>(now / 1000000));
    bool open;
    {
        Lock lock(s_lock);
        open = s_session.codec == Codec::Pcm;
    }
    if (!open) {
        if (s_pcm_fd >= 0) close(s_pcm_fd);
        s_pcm_fd = -1;
    }
    int fresh = take_pending(true);
    if (s_pcm_fd < 0 && fresh < 0) {
        if (now < s_pcm_retry_at) return;
        if (!open) s_pcm_wanted.store(true);
        for (int waited = 0; fresh < 0 && waited < kPcmWaitMs && s_connected.load() && s_active.load() && !s_track.load();
             waited += 20) {
            vTaskDelay(pdMS_TO_TICKS(20));
            fresh = take_pending(true);
        }
        if (fresh < 0) {
            s_pcm_retry_at = now + INT64_C(5000000);
            return;
        }
    }
    if (fresh >= 0) {
        if (s_pcm_fd >= 0) close(s_pcm_fd);
        s_pcm_fd = fresh;
    }
    if (hz != s_pcm_hz) {
        s_pcm_hz = hz;
        s_pcm_phase = 0;
        s_pcm_previous = 0;
    }
    std::size_t size = 0;
    for (std::size_t i = 0; i < count; ++i) {
        for (; s_pcm_phase < kPcmRate; s_pcm_phase += hz) {
            s_pcm_out[size++] = mu_law(static_cast<int16_t>(s_pcm_previous +
                (int32_t(samples[i] - s_pcm_previous) * int32_t(s_pcm_phase) / int32_t(kPcmRate))));
            if (size < sizeof(s_pcm_out)) continue;
            if (!send_all(s_pcm_fd, s_pcm_out, size, 1000)) { size = SIZE_MAX; break; }
            s_sent.fetch_add(size);
            size = 0;
        }
        if (size == SIZE_MAX) break;
        s_pcm_phase -= kPcmRate;
        s_pcm_previous = samples[i];
    }
    if (size == SIZE_MAX || (size && !send_all(s_pcm_fd, s_pcm_out, size, 1000))) {
        close(s_pcm_fd);
        s_pcm_fd = -1;
    }
    if (fresh >= 0) s_pcm_stack.store(std::min<uint32_t>(s_pcm_stack.load(), uxTaskGetStackHighWaterMark(nullptr)));
}

// Byte offsets of recently sent frames, to turn the phone's position into a bookmark.
class Bookmarks {
public:
    void add(uint32_t ms, uint32_t bytes) {
        if (count_ && ms - marks_[(count_ - 1) % kMarks].ms < 250) return;
        marks_[count_++ % kMarks] = {ms, bytes};
    }
    uint32_t bytes_at(uint32_t ms) const {
        uint32_t bytes = 0;
        for (unsigned i = count_ > kMarks ? count_ - kMarks : 0; i < count_; ++i)
            if (marks_[i % kMarks].ms <= ms) bytes = marks_[i % kMarks].bytes;
        return bytes;
    }
private:
    static constexpr unsigned kMarks = 32;  // 8 s, more than kLeadMs
    static_assert(kMarks * 250 > kLeadMs + 1000);
    struct { uint32_t ms, bytes; } marks_[kMarks];
    unsigned count_ = 0;
};
}  // namespace

namespace phone_relay {
bool active() { return s_active.load(std::memory_order_acquire); }
bool connected() { return s_connected.load(std::memory_order_acquire); }

bool start() {
    if (active()) return true;
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutexStatic(&s_lock_storage);
        s_pcm_lock = xSemaphoreCreateMutexStatic(&s_pcm_storage);
        s_stopped = xSemaphoreCreateBinaryStatic(&s_stopped_storage);
        if (s_was_active != kActiveMagic) {
            std::memset(s_notes, 0, sizeof(s_notes));
            s_note_count = 0;
        }
    }
    s_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (s_listen < 0) return false;
    const int on = 1;
    setsockopt(s_listen, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(PHONE_RELAY_PORT);
    s_sent.store(0);
    s_stalls.store(0);
    s_pcm_wanted.store(false);
    if (bind(s_listen, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0 && listen(s_listen, 3) == 0) {
        s_active.store(true, std::memory_order_release);
        if (xTaskCreate(server_task, "phone_relay", kServerStack, nullptr, 4, nullptr) == pdPASS) {
            ESP_LOGI(kTag, "Listening on port %d. free=%u", PHONE_RELAY_PORT, unsigned(esp_get_free_heap_size()));
            s_was_active = kActiveMagic;
            bsp_audio_set_sink(pcm);
            return true;
        }
        s_active.store(false);
    }
    ESP_LOGE(kTag, "Start failed: errno=%d free=%u", errno, unsigned(esp_get_free_heap_size()));
    close(s_listen);
    s_listen = -1;
    return false;
}

void stop() {
    s_was_active = 0;
    if (!s_active.exchange(false)) return;
    bsp_audio_set_sink(nullptr);
    xSemaphoreTake(s_stopped, portMAX_DELAY);
    close(s_listen);
    s_listen = -1;
    {
        // A sound inside send_all() sees s_active within one slice and lets go.
        Lock pcm(s_pcm_lock);
        if (s_pcm_fd >= 0) close(s_pcm_fd);
        s_pcm_fd = -1;
    }
    open_session(Codec::None, false);
    Lock lock(s_lock);
    drop_events_locked();
}

void restore() {
    const bool again = esp_reset_reason() == ESP_RST_SW && s_was_active == kActiveMagic;
    if (again && start()) return;
    s_was_active = 0;
}

void set_title(const char *title, const char *artist) {
    if (!active()) return;
    Lock lock(s_lock);
    const int size = std::snprintf(s_session.title, sizeof(s_session.title), "%s%s%s", title ? title : "",
                                   artist && artist[0] ? " - " : "", artist ? artist : "");
    // Do not leave half a UTF-8 character behind.
    if (size < int(sizeof(s_session.title))) return;
    std::size_t end = sizeof(s_session.title) - 1, first = end;
    while (first && (s_session.title[first - 1] & 0xc0) == 0x80) --first;
    if (!first) return;
    const uint8_t lead = static_cast<uint8_t>(s_session.title[first - 1]);
    const std::size_t want = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
    if (end - (first - 1) < want) s_session.title[first - 1] = 0;
}

bool wait_phone(bool (*cancelled)(void *), void *context) {
    while (active() && !cancelled(context)) {
        if (connected()) return true;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return false;
}

Played play(const Stream &stream, uint8_t *scratch) {
    constexpr std::size_t kRead = 1024;
    static_assert(2 * kRead + FrameFilter::kSlack <= kScratchBytes);
    uint8_t *const output = scratch + kRead;
    FrameFilter filter;
    Bookmarks marks;
    Played played{End::Finished, 0, 0, false};
    int fd = -1;
    bool opened = false, complete = false;
    unsigned empty = 0;
    uint32_t read_bytes = 0;
    int64_t attached_at = 0;

    // PCM still being played would otherwise reach a page that switches streams.
    s_track.store(true);
    {
        Lock pcm(s_pcm_lock);
        if (s_pcm_fd >= 0) close(s_pcm_fd);
        s_pcm_fd = -1;
    }
    enum class Step { Go, Quit };
    const auto quit = [&](End end) { played.end = end; return Step::Quit; };
    const auto check = [&] {
        if (stream.cancelled(stream.context)) return quit(End::Cancelled);
        return active() && connected() ? Step::Go : quit(End::Left);
    };
    // Follows the phone: where it is, and whether it has all it will get.
    bool ended = false;
    const auto follow = [&] {
        bool playing;
        uint32_t ms;
        {
            Lock lock(s_lock);
            playing = s_session.report == Session::Playing;
            ended = s_session.report == Session::Ended;
            ms = s_session.report_ms;
            if (playing) ms += static_cast<uint32_t>((esp_timer_get_time() - s_session.report_at) / 1000);
        }
        if (playing) played.heard = true;
        if (!played.heard) return;
        played.ms = ended ? filter.ms() : std::max(played.ms, std::min(ms, filter.ms()));
        played.bytes = marks.bytes_at(played.ms);
        stream.progress(stream.context, played.ms, played.bytes, playing);
    };
    const auto attach = [&] {
        for (int waited = 0;; waited += 20) {
            const int fresh = take_pending();
            if (fresh >= 0) {
                // The page dropped what it had buffered. A file resumes from its position.
                if (stream.finite && attached_at) { close(fresh); return quit(End::Left); }
                if (fd >= 0) close(fd);
                fd = fresh;
                attached_at = esp_timer_get_time();
                note("stream %s free=%u", filter.kind() == FrameFilter::Kind::Mp3 ? "MP3" : "AAC",
                     unsigned(esp_get_free_heap_size()));
            }
            if (fd >= 0) return Step::Go;
            if (check() == Step::Quit) return Step::Quit;
            if (waited >= kAttachLimitMs) {
                Lock lock(s_lock);
                drop_events_locked();  // dead page: wait for it to come back
                return quit(End::Left);
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    };

    while (check() == Step::Go) {
        follow();
        if (opened && attached_at && !played.heard &&
            esp_timer_get_time() - attached_at > (stream.finite ? INT64_C(15000000) : INT64_C(30000000))) {
            note("no sound reported");
            quit(End::Left);
            break;
        }
        if (stream.finite && filter.ms() > played.ms + kLeadMs) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        const int n = stream.read(stream.context, scratch, kRead);
        if (n < 0) { quit(stream.cancelled(stream.context) ? End::Cancelled : End::Broken); break; }
        if (!n) {
            if (stream.complete(stream.context)) { complete = true; break; }
            if (++empty > 3) { quit(End::Broken); break; }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        empty = 0;
        read_bytes += n;
        const std::size_t size = filter.feed(scratch, n, output);
        if (filter.kind() == FrameFilter::Kind::Unknown) {
            if (read_bytes > 4 * 1024 * 1024) { quit(End::NotAudio); break; }  // cover art may be large
            continue;
        }
        marks.add(filter.ms(), filter.frame_offset());
        if (!size) continue;
        if (!opened) {
            opened = true;
            open_session(filter.kind() == FrameFilter::Kind::Mp3 ? Codec::Mp3 : Codec::Aac, !stream.finite);
        }
        bool sent = false;
        while (!sent && attach() == Step::Go) {
            sent = send_all(fd, output, size, kStallLimitMs, &stream);
            if (sent) break;
            close(fd);
            fd = -1;
            if (check() == Step::Quit) break;
            note("stream lost at %u ms", unsigned(played.ms));
            if (stream.finite) { quit(End::Left); break; }
        }
        if (!sent) break;
        s_sent.fetch_add(size);
    }
    if (complete && !opened) quit(End::NotAudio);
    else if (complete) {
        // End of file: the page plays out what it has buffered.
        if (fd >= 0) { shutdown(fd, SHUT_WR); close(fd); fd = -1; }
        const int64_t deadline = esp_timer_get_time() + int64_t(filter.ms() - played.ms + 5000) * 1000;
        while (check() == Step::Go && !ended && played.ms < filter.ms() && esp_timer_get_time() < deadline) {
            vTaskDelay(pdMS_TO_TICKS(20));
            follow();
        }
        if (played.end == End::Finished) { played.ms = filter.ms(); played.bytes = read_bytes; }
    }
    if (fd >= 0) close(fd);
    open_session(Codec::None, false);
    s_track.store(false);
    return played;
}
}  // namespace phone_relay
