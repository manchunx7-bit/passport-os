"""Cold Wi-Fi after media app launch: execute both apps' real resume and fetch paths."""
from pathlib import Path
import subprocess
import tempfile

from test_episode_bookmark import ROOT, PRELUDE, function


def program(app):
    source = (ROOT / f'main/apps/{app}/app_{app}.cc').read_text(encoding='utf-8')
    prefix = PRELUDE + '''
unsigned podcast::match_program(const ProgramList &p,const char*) { return p.count; }
unsigned podcast::match_book(const ProgramList &p,const char*) { return p.count; }
'''
    code = prefix + source[source.index(f'namespace {app} {{'):source.index('Session *session;')]
    code += 'Request *request{}; void fetch_task(void*) {} unsigned meter_value[18]{};\n'
    if app == 'podcast':
        code += 'Bookmark load_bookmark(uint32_t) { return {99, 3, 64000}; }\n'
        code += 'void save_recent(Session &v, const Recent &r) { v.recent=r; }\n'
        fetch = 'bool fetch(Session &v, unsigned page = 1, uint32_t retry_episode = 0, Landing landing = Landing::Bookmark)'
        funcs = ['void open_program(Session &v)', 'void open_resume(Session &v)']
        select = 'v.recent.program = 10; open_resume(v);'
    else:
        code += 'void shelf_put(Session &v, const Book &b) { v.shelf.books[0]=b; }\n'
        code += function(source, 'Discovery feed_discovery(Feed feed)')
        code += function(source, 'uint32_t chapter_number(const Session &v, unsigned index)')
        fetch = 'bool fetch(Session &v, bool chapters, unsigned page = 1, uint32_t retry_episode = 0)'
        funcs = ['bool has_more_pages(const Session &v)',
                 'void open_book(Session &v, const Book &book, View origin)',
                 'void resume_book(Session &v, unsigned index, View origin)',
                 'unsigned shelf_find(const Shelf &shelf, uint32_t album)',
                 'Book book_from_listing(const Session &v, const Listing &item)',
                 'void enter_player(Session &v)', 'bool start_from(Session &v, unsigned index)']
        select = 'v.shelf.count=1; v.shelf.books[0]={10,99,3,64000,0,1,"book"}; resume_book(v,0,View::Menu);'
    code += function(source, fetch)
    code += function(source, 'void play(Session &v)')
    for sig in funcs:
        code += function(source, sig)
    code += function(source, 'bool finish_fetch(Session &v)')
    code += function(source, 'bool resume_after_wifi(Session &v)')
    code += 'Session *session{}; bool bsp_lvgl_lock(int) {return true;} void bsp_lvgl_unlock() {} void refresh() {}\n'
    if app == 'podcast':
        code += function(source, 'unsigned menu_count(const Session &v)')
    code += function(source, 'bool back()')
    code += f'void select_resume(Session &v) {{ {select} }}\n'
    return code + f'}} }}\nint main() {{ using namespace {app}; Session v{{}};\n' + r'''
    wifi_connected = false;
    select_resume(v);
    assert(v.autoplay && !request && !v.player_ready && v.waiting.page == 3);
    for (int i=0; i<5; ++i) assert(!resume_after_wifi(v));
    wifi_connected = true;
    assert(resume_after_wifi(v) && request && request->page == 3);
    assert(!resume_after_wifi(v));
    request->result.count=2;
    request->result.episodes[0].id=88;
    auto &selected=request->result.episodes[1];
    selected.id=99;
    selected.url.reset(new char[8]);
    std::strcpy(selected.url.get(),"chosen");
    request->done=request->ok=true;
    assert(finish_fetch(v) && !request && v.selected==1 && v.started);
    assert(url=="chosen" && requested==48000);
    // A cached chapter selected offline only starts after network recovery.
    wifi_connected=false; v.started=false; url.clear(); play(v);
    assert(!v.started && v.waiting.action==podcast::WifiAction::Play);
    wifi_connected=true; assert(resume_after_wifi(v) && v.started && url=="chosen");
    wifi_connected=false; v.started=false; url.clear(); play(v);
    v.selected=0; wifi_connected=true;
    assert(resume_after_wifi(v) && !v.started && url.empty());
    // An actual failed response does not become a new deferred request.
    wifi_connected=false; select_resume(v); wifi_connected=true; assert(resume_after_wifi(v));
    request->done=true; request->ok=false;
    assert(finish_fetch(v) && !request && !v.autoplay && !resume_after_wifi(v));
    wifi_connected=false; select_resume(v); session=&v;
    assert(back() && v.view==View::Menu);
    wifi_connected=true;
    assert(!resume_after_wifi(v) && !request);
}
'''


with tempfile.TemporaryDirectory(prefix='episode-wifi-') as directory:
    for app in ('podcast', 'audiobook'):
        test = Path(directory) / (app + '.cc')
        binary = Path(directory) / app
        test.write_text(program(app))
        subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-I' + str(ROOT/'main'),
                        str(test), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
        print(f'{app}: offline resume, exact episode/offset, cached play, changed selection and failure bound PASS')
