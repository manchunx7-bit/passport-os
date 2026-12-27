// Runs the production relay over real sockets, acting as the phone page: control
// connection, files with pause/loss/resume, endless stations, live PCM and shutdown.
#undef NDEBUG
#include "phone_relay/phone_relay.h"
#include "bsp_audio.h"
#include "esp_system.h"
#include "lwip/sockets.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstring>
#include <future>
#include <string>
#include <thread>
#include <vector>

using namespace phone_relay;
using Clock = std::chrono::steady_clock;
static int ms_since(Clock::time_point t) {
    return int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t).count());
}
static void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
template <class F> static void until(F done, int limit = 3000) {
    for (const auto t = Clock::now(); !done(); nap(5)) assert(ms_since(t) < limit);
}
static int dial(int receive_buffer = 0) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (receive_buffer) setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &receive_buffer, sizeof(receive_buffer));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(PHONE_RELAY_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(connect(fd, reinterpret_cast<sockaddr *>(&a), sizeof(a)) == 0);
    timeval limit{8, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    return fd;
}
static void ask(int fd, const std::string &path, const char *method = "GET", const char *extra = "Range: bytes=0-\r\n") {
    const std::string r = std::string(method) + " " + path + " HTTP/1.1\r\nHost: x\r\nCookie: " +
                          std::string(900, 'u') + "\r\n" + extra + "\r\n";
    assert(::send(fd, r.data(), r.size(), 0) == ssize_t(r.size()));
}
static std::string rest(int fd) {
    std::string out;
    char b[4096];
    for (ssize_t n; (n = recv(fd, b, sizeof(b), 0)) > 0;) out.append(b, n);
    return out;
}
static std::string get(const std::string &path, const char *method = "GET", const char *extra = "Range: bytes=0-\r\n") {
    const int fd = dial();
    ask(fd, path, method, extra);
    const auto r = rest(fd);
    close(fd);
    return r;
}
static std::string header(int fd) {
    std::string h;
    char c;
    while (h.find("\r\n\r\n") == std::string::npos) { assert(recv(fd, &c, 1, 0) == 1); h += c; }
    return h;
}
static std::string take(int fd, size_t bytes) {
    std::string b(bytes, 0);
    assert(recv(fd, &b[0], bytes, MSG_WAITALL) == ssize_t(bytes));
    return b;
}
static std::string line(int fd) {
    std::string l;
    char c;
    while (recv(fd, &c, 1, 0) == 1 && c != '\n') l += c;
    return l;
}
struct Page {
    int fd;
    explicit Page(const char *id = "1") : fd(dial()) {
        ask(fd, std::string("/events?id=") + id);
        assert(header(fd).find("text/event-stream") != std::string::npos);
    }
    std::string event() {  // next message, skipping keep-alives
        for (;;) {
            const auto l = line(fd);
            if (!l.compare(0, 6, "data: ") || !l.compare(0, 7, "event: ")) return l;
            assert(l.empty() || l[0] == ':' || !l.compare(0, 6, "retry:"));
        }
    }
    // Waits for a stream with this codec ("" = nothing to play) and returns its number.
    std::string expect(const char *codec) {
        for (;;) {
            const auto e = event();
            if (e.find(std::string("\"c\":\"") + codec + "\"") != std::string::npos)
                return e.substr(e.find("\"g\":") + 4, e.find(',') - e.find("\"g\":") - 4);
        }
    }
    void leave() { close(fd); }
};
static int fetch(const std::string &number, const char *type, int receive_buffer = 0) {
    const int fd = dial(receive_buffer);
    ask(fd, "/live?g=" + number + "&t=5");
    const auto h = header(fd);
    assert(h.find("200 OK") != std::string::npos && h.find(type) != std::string::npos);
    assert(h.find("Content-Length") == std::string::npos);
    return fd;
}
static void report(const std::string &number, unsigned ms, int state) {
    assert(get("/at?g=" + number + "&t=" + std::to_string(ms) + "&p=" + std::to_string(state)).find("204") != std::string::npos);
}

// 128 kbps, 44.1 kHz: 417-byte frames of 26.12 ms.
static std::string song(unsigned frames, unsigned first = 0) {
    std::string s;
    for (unsigned f = first; f < first + frames; ++f) {
        std::string frame(417, char('a' + f % 26));
        frame.replace(0, 4, std::string("\xff\xfb\x90\x00", 4));
        s += frame;
    }
    return s;
}
struct File {
    std::string bytes;
    size_t at = 0;
    bool endless = false, broken = false;
    std::atomic<bool> cancel{false};
    std::atomic<uint32_t> ms{0}, offset{0}, playing{0}, read{0};
    Stream stream(bool finite = true) {
        return {[](void *c, uint8_t *data, std::size_t n) {
                    auto &f = *static_cast<File *>(c);
                    if (f.at == f.bytes.size() && f.endless) f.at = 0;
                    n = std::min(n, f.bytes.size() - f.at);
                    std::memcpy(data, f.bytes.data() + f.at, n);
                    f.at += n;
                    f.read += n;
                    if (f.endless) nap(1);
                    return n ? int(n) : f.broken ? -1 : 0;
                },
                [](void *c) { auto &f = *static_cast<File *>(c); return !f.broken && f.at == f.bytes.size(); },
                [](void *c) { return static_cast<File *>(c)->cancel.load(); },
                [](void *c, uint32_t ms, uint32_t bytes, bool playing) {
                    auto &f = *static_cast<File *>(c);
                    f.ms = ms; f.offset = bytes; f.playing = playing;
                },
                this, finite};
    }
};
static std::future<Played> begin(File &file, bool finite = true) {
    return std::async(std::launch::async, [&file, finite] {
        std::vector<uint8_t> scratch(kScratchBytes);  // exact size: ASan sees overruns
        return play(file.stream(finite), scratch.data());
    });
}
static bool never(void *) { return false; }

int main() {
    signal(SIGPIPE, SIG_IGN);
    set_title("ignored while off");
    assert(!active() && !connected() && !wait_phone(never, nullptr));
    assert(start() && start() && active() && audio_sink.load());

    const auto page = get("/");
    const auto split = page.find("\r\n\r\n");
    assert(page.find("Content-Length: " + std::to_string(page.size() - split - 4)) != std::string::npos);
    assert(page.find("</html>") != std::string::npos);
    assert(get("/", "HEAD").find("<html") == std::string::npos);
    assert(get("/etc").find("404") != std::string::npos && get("/", "POST").find("404") != std::string::npos);
    assert(get("/live?g=0").find("410") != std::string::npos && get("/live").find("410") != std::string::npos);
    assert(get("/log?err4%20x").find("page err4%20x") != std::string::npos);

    // A browser's idle speculative connection only delays the next request.
    const int idle = dial();
    auto began = Clock::now();
    assert(get("/info").find("\"connected\":false") != std::string::npos && ms_since(began) < 1500);
    close(idle);

    // A page is told the state at once, volume changes follow, a second page takes over for good.
    Page first("1");
    first.expect("");
    assert(wait_phone(never, nullptr));
    master_volume = 30;
    assert(first.event().find("\"v\":30") != std::string::npos);
    Page phone("2");
    assert(first.event() == "event: bye" && first.event() == "data: 0" && line(first.fd).empty());
    first.leave();
    phone.expect("");
    assert(connected());

    // A whole file: exact bytes without its tag, sent ahead of the phone but not all at once.
    std::string tag("ID3\x03\0\0\0\0\x07\x68", 10);
    tag += std::string(1000, '\xff');
    File file;
    file.bytes = tag + song(600);  // 15.7 s
    set_title("歌\"名", "歌手\\");
    auto job = begin(file);
    std::string message;
    do message = phone.event(); while (message.find("MP3") == std::string::npos);
    assert(message.find("\"l\":0") != std::string::npos && message.find("\"n\":\"歌\\\"名 - 歌手\\\\\"") != std::string::npos);
    std::string number = message.substr(message.find("\"g\":") + 4, message.find(',') - message.find("\"g\":") - 4);
    int live = fetch(number, "audio/mpeg");
    nap(400);
    assert(file.read > 90000 && file.read < 102000 && !file.playing && !file.ms);  // 6 s ahead, then waits
    report(number, 0, 1);
    nap(300);
    assert(file.playing && file.ms > 200 && file.ms < 800 && file.offset >= tag.size() && file.offset < 15000);
    report(number, 12000, 1);  // the phone's own clock counts
    until([&] { return file.at == file.bytes.size(); });
    assert(file.ms >= 12000 && file.ms < 13000);
    const auto heard = rest(live);
    assert(heard == song(600));
    close(live);
    assert(job.wait_for(std::chrono::milliseconds(200)) == std::future_status::timeout);  // tail still plays
    report(number, 15673, 2);
    auto played = job.get();
    assert(played.end == End::Finished && played.heard && played.ms == 15673 && played.bytes == file.bytes.size());
    phone.expect("");

    // Pausing on the device silences the page at once, and the bookmark is what was heard.
    File paused;
    paused.bytes = song(2000);
    job = begin(paused);
    number = phone.expect("MP3");
    live = fetch(number, "audio/mpeg");
    report(number, 4000, 1);
    until([&] { return paused.ms > 4000; });
    began = Clock::now();
    paused.cancel = true;
    phone.expect("");
    assert(ms_since(began) < 150);
    played = job.get();
    close(live);
    assert(played.end == End::Cancelled && played.ms > 4000 && played.ms < 4400);
    assert(played.bytes % 417 == 0 && played.bytes >= 61000 && played.bytes <= 70500);
    // An old report or request has no effect on what comes next.
    report(number, 9999, 1);
    assert(get("/live?g=" + number).find("410") != std::string::npos);

    // The page leaves mid-song (call, headset button, lost Wi-Fi): hold the position.
    File left;
    left.bytes = song(2000);
    job = begin(left);
    number = phone.expect("MP3");
    live = fetch(number, "audio/mpeg");
    report(number, 2000, 1);
    until([&] { return left.playing != 0; });
    phone.leave();
    played = job.get();
    close(live);
    assert(played.end == End::Left && !connected() && played.bytes >= 30000 && played.bytes < 45000);
    std::atomic<bool> cancel{false};
    auto waiting = std::async(std::launch::async, [&] {
        return wait_phone([](void *c) { return static_cast<std::atomic<bool> *>(c)->load(); }, &cancel);
    });
    nap(100);
    Page back("2");
    assert(waiting.get());
    // The page may also restart a file by itself after a playback error: same rule.
    left.at = played.bytes;
    job = begin(left);
    number = back.expect("MP3");
    live = fetch(number, "audio/mpeg");
    take(live, 417);
    const int again = fetch(number, "audio/mpeg");
    assert(job.get().end == End::Left && connected());
    close(live);
    close(again);

    // Broken source and a file without audio.
    File cut;
    cut.bytes = song(20);
    cut.broken = true;
    job = begin(cut);
    live = fetch(back.expect("MP3"), "audio/mpeg");
    assert(job.get().end == End::Broken && rest(live) == song(20));
    close(live);
    File text;
    text.bytes = std::string(5000, 'x');
    assert(begin(text).get().end == End::NotAudio);

    // iPhone: the two-byte probe is answered with a 206 and takes nothing; the range request is the stream.
    File radio;
    radio.bytes = song(26);
    radio.endless = true;
    job = begin(radio, false);
    do message = back.event(); while (message.find("MP3") == std::string::npos);
    assert(message.find("\"l\":1") != std::string::npos);
    number = message.substr(message.find("\"g\":") + 4, message.find(',') - message.find("\"g\":") - 4);
    const auto probe = get("/live?g=" + number, "GET",
        "User-Agent: Mozilla/5.0 (iPhone; CPU iPhone OS 19_1)\r\nRange: bytes=0-1\r\n");
    assert(probe.find("206 Partial Content") != std::string::npos && probe.find("Content-Length: 2\r\n") != std::string::npos);
    assert(probe.find("Content-Range: bytes 0-1/2147483647") != std::string::npos);
    assert(probe.substr(probe.find("\r\n\r\n") + 4) == "\xff\xfb");
    live = dial();
    ask(live, "/live?g=" + number, "GET", "User-Agent: AppleCoreMedia/1.0.0 (iPhone)\r\nRange: bytes=0-\r\n");
    assert(header(live).find("bytes 0-2147483646/2147483647\r\nContent-Length: 2147483647") != std::string::npos);
    assert(take(live, 417 * 26) == song(26));
    // A station goes on where it is when the page reconnects, also after a stall.
    int second = fetch(number, "audio/mpeg", 2048);
    rest(live);
    close(live);
    take(second, 1000);
    began = Clock::now();
    until([&] { return get("/log").find("stream lost") != std::string::npos; }, 9000);
    assert(ms_since(began) > 4500);
    close(second);
    second = fetch(number, "audio/mpeg");
    take(second, 5000);
    // Stop while the station plays to a phone that no longer reads.
    nap(300);
    radio.cancel = true;
    assert(job.get().end == End::Cancelled);
    close(second);
    back.expect("");

    // Every other sound: joins on demand, resampled to 24 kHz, in order and without gaps.
    std::vector<int16_t> tone(16000);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = int16_t(12000 * std::sin(i * 2 * M_PI * 440 / 16000));
    auto beep = std::async(std::launch::async, [&] {
        for (size_t i = 0; i < tone.size(); i += 128) audio_sink.load()(tone.data() + i, 128, 16000);
    });
    number = back.expect("PCM");
    live = fetch(number, "application/octet-stream");
    const auto sound = take(live, 23900);
    beep.get();
    for (size_t i = 100; i < sound.size(); ++i) {
        const uint8_t u = ~uint8_t(sound[i]);
        const int magnitude = ((((u & 15) << 3) + 132) << (u >> 4 & 7)) - 132, value = u & 0x80 ? -magnitude : magnitude;
        assert(std::abs(value - 12000 * std::sin((i / 1.5 - 1) * 2 * M_PI * 440 / 16000)) < 450);
    }
    // Music takes the phone from a sound, and sounds never disturb music.
    File music;
    music.bytes = song(1000);
    job = begin(music);
    number = back.expect("MP3");
    rest(live);
    close(live);
    live = fetch(number, "audio/mpeg");
    audio_sink.load()(tone.data(), 128, 16000);
    assert(take(live, 417 * 5) == song(5));
    music.cancel = true;
    job.get();
    close(live);
    // Nobody fetches: a sound is late once, then not held up again.
    began = Clock::now();
    audio_sink.load()(tone.data(), 128, 16000);
    assert(ms_since(began) >= 1400 && ms_since(began) < 1900);
    began = Clock::now();
    audio_sink.load()(tone.data(), 128, 16000);
    assert(ms_since(began) < 100);
    back.leave();
    until([] { return !connected(); });
    began = Clock::now();
    audio_sink.load()(tone.data(), 128, 16000);
    assert(ms_since(began) < 50);

    // Switching off releases a player blocked on a phone that does not read.
    Page last("3");
    File hung;
    hung.bytes = song(26);
    hung.endless = true;
    job = begin(hung, false);
    live = fetch(last.expect("MP3"), "audio/mpeg", 2048);
    nap(500);
    began = Clock::now();
    stop();
    assert(job.get().end == End::Left && ms_since(began) < 700 && !active() && !connected() && !audio_sink.load());
    close(live);
    last.leave();
    stop();

    // Only a restart made while listening brings it back.
    reset_reason = ESP_RST_SW;
    restore();
    assert(!active());
    assert(start());
    // As if the restart had happened here: the flag is set, the reason is not a restart.
    stop();
    puts("Phone relay: control link, files, pause, loss, stations, live PCM, takeover and stop PASS");
}
