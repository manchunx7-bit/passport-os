"""A free episode without an address says so in the list; only paid ones ask for payment."""
from pathlib import Path
import subprocess
import tempfile

from test_episode_bookmark import ROOT, PRELUDE, function

podcast = (ROOT / 'main/apps/podcast/app_podcast.cc').read_text(encoding='utf-8')
book = (ROOT / 'main/apps/audiobook/app_audiobook.cc').read_text(encoding='utf-8')
code = PRELUDE + 'namespace podcast {\n' + function(
    podcast, 'void format_episode_meta(const Episode &ep, bool resume, bool finished, char *out, std::size_t capacity)')
code += '''}
namespace audiobook {
using namespace podcast;
constexpr uint32_t kFinished = 0x7fffffff;
constexpr unsigned kMaxSkippedPages = 3;
enum class View { Chapters, Player };
struct Book { uint32_t episode, offset; };
struct Session {
    Page page_data{}; Book book{}; View view = View::Chapters; WaitingForWifi waiting{};
    unsigned page = 1, selected = 0, skipped_pages = kMaxSkippedPages;
    bool advancing = false, started = false; const char *message = nullptr;
};
bool more;
bool has_more_pages(const Session &) { return more; }
bool fetch(Session &, bool, unsigned) { return false; }
void enter_player(Session &v) { v.view = View::Player; }
void play(Session &v) { v.started = true; }
uint32_t chapter_number(const Session &, unsigned index) { return index + 1; }
'''
code += function(book, 'void format_chapter_meta(const Session &v, unsigned index, char *out, std::size_t capacity)')
code += function(book, 'bool start_from(Session &v, unsigned index)')
code += r'''}
int main() {
    char out[64];
    podcast::Episode ep{};
    ep.duration = 754;
    const auto episode = [&](bool resume, bool finished) {
        podcast::format_episode_meta(ep, resume, finished, out, sizeof(out));
        return std::string(out);
    };
    assert(episode(false, false) == "12:34 · 暂无音频" && episode(true, false) == "12:34 · 暂无音频");
    ep.paid = true;
    assert(episode(false, false) == "12:34 · 需付费");
    ep.duration = 0;
    assert(episode(false, false) == "付费单集");
    ep.paid = false;
    ep.duration = 754;
    ep.backup_url.reset(new char[2]{"b"});  // the 32K file alone is enough
    assert(episode(false, false) == "12:34" && episode(true, false) == "12:34 · 继续收听");
    assert(episode(false, true) == "12:34 · 已听完");

    audiobook::Session v;
    v.page_data.count = 2;
    v.book = {7, 1000};
    v.page_data.episodes[0].id = 7;
    const auto chapter = [&](unsigned i) {
        audiobook::format_chapter_meta(v, i, out, sizeof(out));
        return std::string(out);
    };
    assert(chapter(0) == "第1集 · 暂无音频");
    v.page_data.episodes[0].url.reset(new char[2]{"a"});
    v.page_data.episodes[1].paid = true;
    assert(chapter(0) == "第1集 · 继续收听" && chapter(1) == "第2集 · 需付费");

    const auto stopped = [&](unsigned from, bool more, const char *message) {
        audiobook::more = more;
        v.skipped_pages = audiobook::kMaxSkippedPages;
        return !audiobook::start_from(v, from) && !std::strcmp(v.message, message);
    };
    assert(stopped(1, true, "后续章节需付费"));
    assert(stopped(2, false, "全书已听完"));
    v.page_data.episodes[1].paid = false;  // no address, but not a paid chapter
    assert(stopped(1, true, "暂无可播放章节") && stopped(1, false, "暂无可播放章节"));
    assert(audiobook::start_from(v, 0) && v.view == audiobook::View::Player);
    puts("No-audio labels in both lists, paid wording only for paid chapters PASS");
}
'''
with tempfile.TemporaryDirectory(prefix='no-audio-label-') as folder:
    test = Path(folder) / 'test.cc'
    test.write_text(code, encoding='utf-8')
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-Wno-missing-field-initializers',
                    '-Wno-unused-function', '-fsanitize=address,undefined',
                    f'-I{ROOT / "main"}', str(test), '-o', str(Path(folder) / 'test')], check=True)
    subprocess.run([str(Path(folder) / 'test')], check=True)
