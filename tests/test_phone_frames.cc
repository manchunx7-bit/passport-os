// Frame filter against synthetic MP3/AAC/TS streams, cut at every kind of boundary.
#undef NDEBUG
#include "phone_relay/audio_frames.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using phone_relay::FrameFilter;
using Bytes = std::vector<uint8_t>;
static uint32_t seed = 1;
static uint8_t noise() { seed = seed * 1103515245 + 12345; return uint8_t(seed >> 16) & 0x7f; }  // never a sync byte
static Bytes mp3(unsigned frames, uint8_t b2 = 0x90) {  // 128 kbps, 44.1 kHz stereo
    Bytes b;
    for (unsigned f = 0; f < frames; ++f) {
        const uint8_t pad = f % 2 ? 2 : 0;
        const size_t size = (b2 == 0x90 ? 417 : 384) + (pad ? 1 : 0);
        const size_t at = b.size();
        for (size_t i = 0; i < size; ++i) b.push_back(noise());
        b[at] = 0xff; b[at + 1] = 0xfb; b[at + 2] = b2 | pad; b[at + 3] = 0;
    }
    return b;
}
static Bytes aac(unsigned frames) {  // 24 kHz stereo
    Bytes b;
    for (unsigned f = 0; f < frames; ++f) {
        const uint32_t size = 150 + f % 90;
        const size_t at = b.size();
        for (size_t i = 0; i < size; ++i) b.push_back(noise());
        const uint8_t h[] = {0xff, 0xf1, 6 << 2, uint8_t(0x80 | size >> 11), uint8_t(size >> 3), uint8_t(size << 5 | 0x1f), 0xfc};
        std::copy(h, h + 7, b.begin() + at);
    }
    return b;
}
static Bytes id3(uint32_t body) {
    Bytes b{'I', 'D', '3', 3, 0, 0, uint8_t(body >> 21 & 127), uint8_t(body >> 14 & 127), uint8_t(body >> 7 & 127), uint8_t(body & 127)};
    for (uint32_t i = 0; i < body; ++i) b.push_back(i % 7 ? 0xff : 0xfb);  // cover art full of fake sync words
    return b;
}
static Bytes ts(const Bytes &audio) {
    Bytes b;
    auto packet = [&](uint16_t pid, bool start, Bytes payload) {
        const size_t stuffing = 184 - payload.size();
        b.insert(b.end(), {0x47, uint8_t((start ? 0x40 : 0) | pid >> 8), uint8_t(pid), uint8_t(stuffing ? 0x30 : 0x10)});
        if (stuffing) {
            b.push_back(uint8_t(stuffing - 1));
            if (stuffing > 1) b.push_back(0);
            for (size_t i = 2; i < stuffing; ++i) b.push_back(0xff);
        }
        b.insert(b.end(), payload.begin(), payload.end());
    };
    for (size_t at = 0; at < audio.size();) {
        packet(0, true, Bytes{0, 0, 0xb0, 0x0d, 0, 1});  // PAT
        packet(0x101, true, Bytes{0, 0, 1, 0xe0, 0, 0, 0x80, 0, 0, 9});  // video
        Bytes pes{0, 0, 1, 0xc0, 0, 0, 0x80, 0x80, 5, 1, 2, 3, 4, 5};
        for (unsigned part = 0; part < 7 && at < audio.size(); ++part) {
            const size_t room = 184 - pes.size(), n = std::min(room, audio.size() - at);
            pes.insert(pes.end(), audio.begin() + at, audio.begin() + at + n);
            at += n;
            packet(0x100, !part, pes);
            pes.clear();
        }
    }
    return b;
}
static Bytes run(FrameFilter &f, const Bytes &in, size_t step) {
    Bytes out;
    for (size_t at = 0; at < in.size(); at += step) {
        const size_t n = std::min(step, in.size() - at);
        const Bytes piece(in.begin() + at, in.begin() + at + n);  // exact size: ASan sees overreads
        Bytes room(n + FrameFilter::kSlack);
        const size_t made = f.feed(piece.data(), n, room.data());
        out.insert(out.end(), room.begin(), room.begin() + made);
    }
    return out;
}
static Bytes join(std::initializer_list<Bytes> parts) {
    Bytes b;
    for (const auto &p : parts) b.insert(b.end(), p.begin(), p.end());
    return b;
}

int main() {
    const auto song = mp3(200), radio = aac(200);
    for (size_t step : {1u, 7u, 188u, 1000u, 1024u, 8192u}) {
        { FrameFilter f; assert(run(f, song, step) == song && f.kind() == FrameFilter::Kind::Mp3);
          assert(f.ms() == 5224 && f.frame_offset() == song.size() - 418); }
        { FrameFilter f; assert(run(f, radio, step) == radio && f.kind() == FrameFilter::Kind::Aac && f.ms() == 8533); }
        // Cover art is skipped by its size, a trailing tag is dropped; time is unaffected.
        { FrameFilter f; Bytes tag{'T', 'A', 'G'}; tag.resize(128, 'x');
          assert(run(f, join({id3(300000), song, tag}), step) == song && f.ms() == 5224); }
        // HLS: ID3 timestamps between segments, and TS with tables and video around the audio.
        { FrameFilter f; assert(run(f, join({id3(63), radio, id3(63), radio}), step) == join({radio, radio})); }
        { FrameFilter f; assert(run(f, ts(radio), step) == radio && f.kind() == FrameFilter::Kind::Aac && f.ms() == 8533); }
        // Damage costs the damaged part only, and playback goes on.
        { FrameFilter f; Bytes hurt = song; hurt.erase(hurt.begin() + 5000, hurt.begin() + 5100);
          const auto out = run(f, hurt, step); assert(out.size() > song.size() - 1300 && f.ms() > 5130 && f.ms() <= 5224); }
        // Any format change is picked up after the old one is gone.
        { FrameFilter f; const auto other = mp3(300, 0x94); const auto out = run(f, join({song, other}), step);
          assert(out.size() > song.size() + other.size() - 9500); }
    }
    // Joining in the middle of a frame starts at the next whole one.
    for (size_t from : {1u, 100u, 416u}) {
        FrameFilter f; const Bytes cut(song.begin() + from, song.end());
        assert(run(f, cut, 1024) == Bytes(song.begin() + 417, song.end()) && f.ms() == 5198);
    }
    { FrameFilter f; Bytes junk; for (int i = 0; i < 50000; ++i) junk.push_back(noise());
      assert(run(f, junk, 1024).empty() && f.kind() == FrameFilter::Kind::Unknown); }
    puts("Phone frames: MP3/AAC/TS timing, tags, cover art, damage, format change and mid-frame join PASS");
}
