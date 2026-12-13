// AIHOT reply formatting and gzip framing on real public responses (tests/fixtures/aihot).
#include "apps/aihot/aihot_format.h"
#include "apps/aihot/aihot_gzip.h"

#ifdef AIHOT_TEST_ZLIB
#include <zlib.h>
#endif

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <string>
#include <utility>

using namespace aihot;

namespace {

std::string read(const char *name) {
    std::string path = std::string("tests/fixtures/aihot/") + name, body;
    FILE *f = std::fopen(path.c_str(), "rb");
    assert(f);
    char chunk[333];
    for (size_t got; (got = std::fread(chunk, 1, sizeof(chunk), f)) > 0;) body.append(chunk, got);
    std::fclose(f);
    return body;
}

const uint8_t *bytes(const std::string &s) { return reinterpret_cast<const uint8_t *>(s.data()); }

template <typename Collector>
std::string run(const char *fixture, Collector &collector, size_t step = 97) {
    JsonScanner scanner(Collector::sink, &collector);
    const std::string body = read(fixture);
    for (size_t i = 0; i < body.size(); i += step) assert(scanner.feed(body.data() + i, std::min(step, body.size() - i)));
    assert(scanner.complete());
    return collector.out.text;
}

bool valid_utf8(const std::string &s) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = s[i];
        const size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        if (!n || i + n > s.size()) return false;
        for (size_t k = 1; k < n; ++k) if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        i += n;
    }
    return true;
}

}  // namespace

int main() {
    char text[kTextBytes];
    char t[16];
    beijing_time("2026-11-07T09:16:42.957Z", t, sizeof(t)); assert(!std::strcmp(t, "11-07 17:16"));
    beijing_time("2026-12-31T20:05:00Z", t, sizeof(t)); assert(!std::strcmp(t, "01-01 04:05"));
    beijing_time("2028-02-28T16:00:00Z", t, sizeof(t)); assert(!std::strcmp(t, "02-29 00:00"));
    beijing_time("garbage", t, sizeof(t)); assert(!t[0]);
    char c[10];
    clip(c, sizeof(c), "孤勇者孤勇者"); assert(!std::strcmp(c, "孤勇…"));  // 9 bytes: 2 chars + ellipsis
    clip(c, sizeof(c), "abc"); assert(!std::strcmp(c, "abc"));

    {
        Writer out{text, sizeof(text)};
        HotCollector hot{out, kMaxHot};
        const std::string s = run("hot_topics.json", hot);
        assert(out.entries == 10 && valid_utf8(s) && s.size() < kTextBytes);
        assert(s.rfind("1. Google 发布 Omni 1.2 Flash，视频生成提至 15 秒（11 个信源，11-06 10:29）\n", 0) == 0);
        assert(s.find("\n10. ") != std::string::npos);
    }
    {
        Writer out{text, sizeof(text)};
        HotCollector hot{out, 3};
        const std::string s = run("hot_topics.json", hot, 7);  // tiny chunks: values split across feeds
        assert(out.entries == 3 && s.find("\n3. ") != std::string::npos && s.find("\n4. ") == std::string::npos);
    }
    {
        Writer out{text, sizeof(text)};
        NewsCollector news{out, kMaxNews};
        const std::string s = run("items.json", news);
        assert(out.entries >= 6 && valid_utf8(s) && s.size() < kTextBytes);
        // 463-byte summary: clipped at a character boundary with an ellipsis.
        assert(s.rfind("1. 美国家长起诉谷歌 Gemini 被指协助 13 岁女孩制定轻生计划（IT之家·人工智能，11-07 17:16）：美国北卡罗来纳州", 0) == 0);
        assert(s.find("…\n2. ") != std::string::npos);
    }
    {
        Writer out{text, sizeof(text)};
        NewsCollector news{out, 2};
        const std::string s = run("search.json", news);
        assert(out.entries == 2 && s.find("1. 法官裁定 Anthropic") == 0 && s.find("\n3. ") == std::string::npos);
    }
    {
        // A small reply buffer keeps whole lines only.
        char small[300];
        Writer out{small, sizeof(small)};
        NewsCollector news{out, kMaxNews};
        const std::string s = run("items.json", news);
        assert(out.full && out.entries >= 1 && s.size() < sizeof(small) && s.back() == '\n' && valid_utf8(s));
    }
    auto report = [&](const std::string &md, char *buffer, size_t capacity) {
        Writer out{buffer, capacity};
        buffer[0] = 0;
        report_markdown(md.data(), md.size(), out);
        return std::make_pair(std::string(buffer), out.entries);
    };
    std::string weekly_text;
    {
        const std::string md = read("weekly.md");
        const auto [s, entries] = report(md, text, sizeof(text));
        weekly_text = s;
        assert(valid_utf8(s) && s.size() < kTextBytes && s.back() == '\n');
        assert(s.rfind("AIHOT 周报 2026-W49（2026-11-30 至 2026-12-06）\n"
                       "头条：Anthropic 与 OpenAI 联合声明：测试中模型发现互联网密码学弱点\n"
                       "总述：本周千问与 MiniMax 相继发布旗舰开源模型", 0) == 0);
        assert(s.find("\n【模型发布/更新】千问 Qwen4-35B-A3B 登陆 Hugging Face：多模态 MoE 架构与 1M 上下文\n") != std::string::npos);
        // Every section is reached within the reply budget, at most three titles each; no links or summaries.
        for (const char *label : {"【模型发布/更新】", "【产品发布/更新】", "【行业动态】", "【论文研究】", "【技巧与观点】"})
            assert(s.find(label) != std::string::npos);
        size_t industry = 0;
        for (size_t at = 0; (at = s.find("【行业动态】", at)) != std::string::npos; ++at) ++industry;
        assert(industry == 3 && entries == 12);
        assert(s.find("https://") == std::string::npos && s.find("导读") == std::string::npos &&
               s.find("回答提示") == std::string::npos && s.find("阿里千问团队发布") == std::string::npos);
    }
    {
        const std::string md = read("daily.md");
        const auto [s, entries] = report(md, text, sizeof(text));
        assert(valid_utf8(s) && s.size() < kTextBytes && s.back() == '\n');
        assert(s.rfind("AIHOT 日报 2026-12-12（星期六）\n头条：OpenAI 发布旗舰模型 GPT-6.3 Astra\n"
                       "【模型发布/更新】OpenAI 发布旗舰模型 GPT-6.3 Astra\n", 0) == 0);
        assert(s.find("\n【快讯】Thinking Machines Lab 开源 Inkling 2 Mini Base 基础模型\n") != std::string::npos);
        size_t flashes = 0;
        for (size_t at = 0; (at = s.find("【快讯】", at)) != std::string::npos; ++at) ++flashes;
        assert(flashes == 3 && entries == 13 && s.find("相关") == std::string::npos && s.find("https://") == std::string::npos);
    }
    {
        // CRLF line ends give the same reply; a cut-off reply keeps whole lines only.
        std::string crlf;
        for (char c : read("weekly.md")) crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
        char other[kTextBytes];
        assert(report(crlf, other, sizeof(other)).first == weekly_text);
        const std::string md = read("weekly.md");
        for (size_t cut : {size_t(0), size_t(1), size_t(40), size_t(700), md.size() / 2, md.size() - 3}) {
            const auto [s, entries] = report(md.substr(0, cut), other, sizeof(other));
            assert(valid_utf8(s) && s.size() < sizeof(other) && entries <= 12);
        }
        // Odd items are skipped; a long title is clipped at a character boundary.
        const std::string odd = "# AIHOT 日报 · X\n［AIHOT 不可信外部资料开始］\n【栏目】\n1. 没有链接\n2. [](https://a)\n3. [缺右括号\n- [" +
                                std::string(200, 'x') + "长](u)\n4. [正常](u)\n［AIHOT 不可信外部资料结束］\n【不该读】\n1. [结束后](u)\n";
        const auto [s, entries] = report(odd, other, sizeof(other));
        assert(entries == 2 && s.find("AIHOT 日报 X\n") == 0 && s.find("【栏目】正常\n") != std::string::npos);
        assert(s.find("…") != std::string::npos && valid_utf8(s) && s.find("结束后") == std::string::npos);
        // No begin marker: only the title; a tiny reply buffer keeps whole lines.
        assert(report("# AIHOT 周报 · 2026-W01\n头条：不在分隔区内\n", other, sizeof(other)).first == "AIHOT 周报 2026-W01\n");
        char small[80];
        const auto tiny = report(read("weekly.md"), small, sizeof(small));
        assert(tiny.first.size() < sizeof(small) && (tiny.first.empty() || tiny.first.back() == '\n') && valid_utf8(tiny.first));
    }
    {
        // Real gzip replies: weekly.md is exactly the inflated weekly.md.gz.
        const std::string gz = read("weekly.md.gz"), plain = read("weekly.md");
        GzipMember m;
        assert(is_gzip(bytes(gz), gz.size()) && gzip_member(bytes(gz), gz.size(), &m));
        assert(m.offset == 10 && m.offset + m.length + 8 == gz.size());
        assert(m.size == plain.size() && m.crc == crc32(bytes(plain), plain.size()));
        assert(crc32(bytes("123456789"), 9) == 0xCBF43926u);  // CRC-32 check value
        // The device parses the header from its first 1 KB piece and the trailer from the last 8 bytes.
        size_t offset = 0;
        uint32_t crc = 0, isize = 0;
        assert(gzip_header(bytes(gz), 1024, &offset) && offset == m.offset);
        gzip_trailer(bytes(gz) + gz.size() - 8, &crc, &isize);
        assert(crc == m.crc && isize == m.size);
        assert(!gzip_header(bytes(gz), 9, &offset));
        const std::string daily = read("daily.md.gz");
        assert(gzip_member(bytes(daily), daily.size(), &m) && m.size == read("daily.md").size());
        assert(!is_gzip(bytes(plain), plain.size()) && !gzip_member(bytes(plain), plain.size(), &m));
        // Optional header fields are skipped; broken or truncated headers are refused.
        std::string named = gz.substr(0, 10) + "reply.md" + std::string(1, '\0') + gz.substr(10);
        named[3] = 8;  // FNAME
        assert(gzip_member(bytes(named), named.size(), &m) && m.offset == 19 && m.size == plain.size());
        std::string extra = gz.substr(0, 10) + std::string("\x03\x00" "abc", 5) + gz.substr(10);
        extra[3] = 4;  // FEXTRA
        assert(gzip_member(bytes(extra), extra.size(), &m) && m.offset == 15);
        std::string bad = gz;
        bad[2] = 7;
        assert(!gzip_member(bytes(bad), bad.size(), &m));
        bad = gz;
        bad[3] = static_cast<char>(0x20);  // reserved flag
        assert(!gzip_member(bytes(bad), bad.size(), &m));
        std::string unterminated = gz.substr(0, 10) + std::string(20, 'x');
        unterminated[3] = 8;
        assert(!gzip_member(bytes(unterminated), unterminated.size(), &m));
        assert(!gzip_member(bytes(gz), 17, &m));
#ifdef AIHOT_TEST_ZLIB
        // The device inflates this exact deflate stream with the ROM tinfl, piece by piece.
        for (const char *name : {"weekly.md.gz", "daily.md.gz"}) {
            const std::string body = read(name);
            assert(gzip_member(bytes(body), body.size(), &m));
            std::string raw(m.size, '\0');
            z_stream z{};
            assert(inflateInit2(&z, -15) == Z_OK);
            z.next_out = reinterpret_cast<Bytef *>(&raw[0]);
            z.avail_out = static_cast<uInt>(raw.size());
            int status = Z_OK;
            for (size_t at = 0; at < m.length && status == Z_OK; at += 1024) {
                z.next_in = const_cast<Bytef *>(bytes(body) + m.offset + at);
                z.avail_in = static_cast<uInt>(std::min<size_t>(1024, m.length - at));
                status = inflate(&z, Z_NO_FLUSH);
            }
            assert(status == Z_STREAM_END && z.total_out == m.size);
            inflateEnd(&z);
            assert(crc32(bytes(raw), raw.size()) == m.crc);
            char out[kTextBytes];
            const auto [s, entries] = report(raw, out, sizeof(out));
            if (name[0] == 'w') assert(s == weekly_text);
            else assert(entries == 13 && s.rfind("AIHOT 日报 ", 0) == 0);
        }
        std::puts("AIHOT: zlib inflate of real gzip replies in 1 KB pieces PASS");
#endif
    }
    std::puts("AIHOT: hot topics, news/search, daily/weekly Markdown, gzip framing/CRC, Beijing time, UTF-8 clipping, whole-line budget PASS");
}
