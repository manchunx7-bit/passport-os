#include "apps/radio/radio_catalog.h"
#include "apps/radio/radio_national.h"
#include "apps/radio/radio_library.h"
#include "apps/radio/radio_recent.h"
#include "apps/radio/radio_hls.h"
#include "apps/radio/radio_json_stream.h"
#include "esp_http_client.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <netdb.h>
#include <string>
#include <vector>

struct TestHttp { std::string url, body; std::size_t offset = 0; bool fail = false; };
std::vector<std::string> queries;
std::string city_fixture, province_fixture, state_fixture, station_search_fixture, ip_city;
bool fail_dns = false, fail_first = false, fail_all = false, stopped = false, stop_on_read = false, fake_dns = false;
unsigned ip_requests = 0, live_http = 0;
uint32_t esp_random() { return 0; }
extern "C" esp_err_t esp_crt_bundle_attach(void *) { return ESP_OK; }

std::string decode(const std::string &s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i+2 < s.size()) {
            char hex[3] = {s[i+1],s[i+2],0};out += char(std::strtoul(hex,nullptr,16));i+=2;
        } else out += s[i];
    }
    return out;
}
extern "C" esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config) {
    auto *client = new TestHttp;
    ++live_http;
    client->url = decode(config->url);
    client->fail = fail_all || (fail_first && client->url.find("de1.") != std::string::npos);
    if (client->url.find("ip-api") != std::string::npos || client->url.find("ipwho") != std::string::npos) {
        ++ip_requests;
        client->body = "{\"status\":\"success\",\"countryCode\":\"CN\",\"regionName\":\"Guangdong\",\"city\":\""+ip_city+"\"}";
    } else {
        queries.push_back(client->url);
        if (client->url.find("name=广东") != std::string::npos) client->body = province_fixture;
        else if (client->url.find("name=中国之声") != std::string::npos ||
                 client->url.find("name=经济之声") != std::string::npos) client->body = station_search_fixture;
        else if (client->url.find("state=") != std::string::npos) client->body = state_fixture;
        else client->body = city_fixture;
    }
    return client;
}
extern "C" esp_err_t esp_http_client_set_header(esp_http_client_handle_t,const char *,const char *) { return ESP_OK; }
extern "C" esp_err_t esp_http_client_open(esp_http_client_handle_t c,int) { return c->fail ? ESP_FAIL : ESP_OK; }
extern "C" int esp_http_client_fetch_headers(esp_http_client_handle_t) { return 0; }
extern "C" int esp_http_client_get_status_code(esp_http_client_handle_t) { return 200; }
extern "C" int esp_http_client_read(esp_http_client_handle_t c,char *out,int capacity) {
    if (stop_on_read) stopped = true;
    auto n = std::min({std::size_t(capacity),std::size_t(7),c->body.size()-c->offset});
    std::memcpy(out,c->body.data()+c->offset,n);c->offset+=n;return int(n);
}
extern "C" bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { return c->offset==c->body.size(); }
extern "C" esp_err_t esp_http_client_close(esp_http_client_handle_t) { return ESP_OK; }
extern "C" esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { --live_http;delete c;return ESP_OK; }
extern "C" int getaddrinfo(const char *,const char *,const addrinfo *,addrinfo **out) {
    if(fail_dns)return EAI_FAIL;
    static sockaddr_in address;static addrinfo entry;
    address.sin_family=AF_INET;inet_pton(AF_INET,fake_dns?"198.18.1.101":"192.0.2.1",&address.sin_addr);
    entry={};entry.ai_family=AF_INET;entry.ai_addr=reinterpret_cast<sockaddr *>(&address);*out=&entry;
    return 0;
}
extern "C" void freeaddrinfo(addrinfo *) {}
bool cancel() { return stopped; }
RadioStation radio_player_local_station(std::size_t) { return {"本地台","","http://local",0}; }
RadioDirectoryPage recent_page;
std::unique_ptr<RadioDirectoryPage> radio_player_recent() {
    return recent_page.count ? std::make_unique<RadioDirectoryPage>(recent_page) : nullptr;
}
std::size_t radio_player_station_index() { return 0; }
RadioStation radio_player_station(std::size_t) { return {"正在听的台","","http://now",0}; }
std::string station(const std::string &name,const std::string &url,const std::string &extra="") {
    return "{\"name\":\""+name+"\",\"url\":\""+url+"\",\"codec\":\"MP3\""+extra+"}";
}
void reset() {
    assert(live_http==0);queries.clear();ip_requests=0;fail_dns=fail_first=fail_all=stopped=stop_on_read=fake_dns=false;
    ip_city="Zhuhai";city_fixture="[]";province_fixture="[]";state_fixture="[]";station_search_fixture="[]";
}
void unique(const RadioStation *s,std::size_t n) {
    for(std::size_t i=0;i<n;++i)for(std::size_t j=i+1;j<n;++j)assert(std::strcmp(s[i].url,s[j].url));
}
void test_directory_pages() {
    RadioDirectoryPage page{};
    const std::size_t hongkong = 31, guangdong = 18;
    reset();
    city_fixture = "[" + station("苏州", "https://lhttp-hw.qtfm.cn/live/2808/64k.mp3?from=test") +
        "," + station("同台", "http://lhttp.qingting.fm/live/2808/64k.mp3") +
        "," + station("失效", "http://bad", ",\"lastcheckok\":false") +
        "," + station("过长" + std::string(8500,'x'), "http://too-long");
    for (unsigned i=4;i<13;++i)
        city_fixture += "," + station("电台"+std::to_string(i),"http://play/"+std::to_string(i));
    city_fixture += "]";
    // Dead and duplicate rows do not shorten the page. The next page starts
    // right after the last row used, and the most played stations come first.
    assert(radio_catalog_page({RadioFilter::Region,hongkong},page,cancel));
    assert(page.count==8 && page.more && page.next==11 && !strcmp(page.rows[7].name,"电台10"));
    assert(!strcmp(page.rows[0].url,"http://lhttp.qingting.fm/live/2808/64k.mp3"));
    assert(queries.size()==1 && !ip_requests && queries[0].find("countrycode=HK&codec=MP3")!=std::string::npos);
    assert(queries[0].find("order=clickcount&reverse=true&limit=40&offset=0")!=std::string::npos);
    city_fixture="["+station("电台11","http://play/11")+"]";
    assert(radio_catalog_page({RadioFilter::Genre,1,1,11},page,cancel));
    assert(page.count==1 && !page.more && page.next==12 && !strcmp(page.rows[0].name,"电台11"));
    assert(queries.back().find("name=音乐")!=std::string::npos && queries.back().find("offset=11")!=std::string::npos);
    // A page of exactly eight with nothing behind it is the last one.
    city_fixture="[";
    for (unsigned i=0;i<8;++i) city_fixture+=(i?",":"")+station("台","http://last/"+std::to_string(i));
    city_fixture+="]";
    assert(radio_catalog_page({RadioFilter::Region,hongkong},page,cancel) && page.count==8 && !page.more);
    // Rows run out of the request before the page is full: more may follow.
    city_fixture="[";
    for (unsigned i=0;i<40;++i) city_fixture+=(i?",":"")+station("台","http://same");
    city_fixture+="]";
    assert(radio_catalog_page({RadioFilter::Region,hongkong},page,cancel) && page.count==1 && page.more && page.next==40);
    // News lists its built-in channels itself; other categories keep them.
    city_fixture="["+station("北京新闻","http://lhttp.qtfm.cn/live/339/64k.mp3")+","+station("县台新闻","http://county")+"]";
    assert(radio_catalog_page({RadioFilter::Genre,0},page,cancel) && page.count==1 && !strcmp(page.rows[0].name,"县台新闻"));
    assert(radio_catalog_page({RadioFilter::Genre,1},page,cancel) && page.count==2);
    assert(radio_catalog_page({RadioFilter::Genre,4},page,cancel) && queries.back().find("name=经济")!=std::string::npos);
    const auto asked=queries.size();
    assert(!radio_catalog_page({RadioFilter::Genre,5},page,cancel) && queries.size()==asked);  // built-in only
    reset();
    fail_first=true;
    assert(radio_catalog_page({RadioFilter::Region,guangdong},page,cancel));
    assert(!page.count && !page.more && queries.size()==2 && queries.back().find("state=Guangdong")!=std::string::npos);
    assert(radio_catalog_page({RadioFilter::Region,33},page,cancel));
    assert(queries.back().find("countrycode=TW&codec=")!=std::string::npos);
    assert(!radio_catalog_page({RadioFilter::Region,34},page,cancel));
    reset();
    city_fixture="["+station("未完成","http://partial")+",";
    assert(!radio_catalog_page({RadioFilter::Region,hongkong},page,cancel) && !page.count && !page.more && !live_http);
    reset();
    stop_on_read=true;
    assert(!radio_catalog_page({RadioFilter::Region,hongkong},page,cancel) && !page.count && !live_http && queries.size()==1);
    assert(radio_region_index("广东","")==guangdong && radio_region_index("Guangdong","珠海")==guangdong);
    assert(radio_region_index("","珠海")==guangdong && radio_region_index("","")==radio_filter_count(RadioFilter::Region));
}

std::unique_ptr<RadioDirectoryPage> answer(std::size_t count, bool more, std::size_t next=0) {
    auto page=std::make_unique<RadioDirectoryPage>();
    page->count=count; page->more=more; page->next=next;
    return page;
}

void test_library() {
    using namespace radio_library;
    static Menu menu;
    View view{};
    const auto enter=[&](std::size_t row) { menu.open(6); menu.cursor=row; return menu.select(); };
    const auto shown=[&] { view={}; menu.render(view); return view.rows[view.focus]; };
    // Pausing offers "resume" first, so OK twice pauses and plays.
    menu.open(6);
    assert(menu.count()==View::kRows && !strcmp(shown(),"继续 · 正在听的台"));
    assert(menu.select()==Action::Resume);
    assert(enter(kPhone)==Action::Phone && menu.screen==Screen::Root);
    assert(enter(kLocal)==Action::Render && menu.screen==Screen::Local && menu.count()==6);
    assert(!strcmp(shown(),"本地台") && menu.select()==Action::Play);
    menu.back();
    assert(menu.screen==Screen::Root && menu.cursor==kLocal);

    // Recent: nothing yet, then the station before the paused one is preselected.
    assert(enter(kRecent)==Action::Render && menu.count()==1 && menu.select()==Action::Render);
    recent_page.count=2;
    std::strcpy(recent_page.rows[0].name,"正在听的台"); std::strcpy(recent_page.rows[1].name,"上一个台");
    assert(enter(kRecent)==Action::Render && !strcmp(shown(),"上一个台") && menu.select()==Action::Play);
    std::strcpy(recent_page.rows[0].name,"更早的台");
    enter(kRecent);
    assert(!menu.cursor);

    // Every built-in channel sits in one category; online ones follow it.
    enter(kCategory);
    std::size_t total=0;
    for (std::size_t c=0; c<radio_national::kCategoryCount; ++c) {
        assert(menu.screen==Screen::Categories && menu.cursor==c);
        const auto &category=radio_national::kCategories[c];
        const auto action=menu.select();
        if (!category.group) {
            assert(action==Action::Load && menu.query.filter==RadioFilter::Genre && menu.query.option==c);
        } else {
            assert(action==Action::Render && menu.screen==Screen::Featured);
            const auto stations=Menu::featured_count(c);
            for (std::size_t i=0;i<stations;++i) {
                assert(menu.featured(menu.cursor)==total++ && menu.select()==Action::Play);
                if (i+1<menu.count()) menu.move(1);
            }
            if (category.keyword) {
                assert(!strcmp(shown(),"更多在线电台") && menu.select()==Action::Load && menu.query.option==c);
                menu.back();
                assert(menu.screen==Screen::Featured && menu.cursor==stations);
            } else assert(menu.count()==stations);
        }
        menu.back();
        menu.move(1);
    }
    assert(total==100 && total==radio_national::kCount);
    // Back to the category last opened.
    menu.back();
    assert(menu.screen==Screen::Root && menu.cursor==kCategory);
    menu.select();
    assert(menu.cursor==radio_national::kCategoryCount-1);

    // Regions: the listener's province first, every province once.
    menu.home_region=18;
    enter(kRegion);
    assert(!strcmp(shown(),"广东 · 本地") && menu.region(0)==18 && menu.region(1)==0 && menu.region(18)==17 && menu.region(19)==19);
    bool seen[34]={};
    for (std::size_t i=0;i<34;++i) { assert(!seen[menu.region(i)]); seen[menu.region(i)]=true; }
    assert(menu.select()==Action::Load && menu.loading && menu.query.option==18 && !menu.query.offset);
    menu.move(1);
    assert(menu.select()==Action::Render && !menu.cursor);  // nothing to choose while loading
    menu.finish(nullptr);
    assert(menu.count()==1 && !strcmp(shown(),"加载失败 · 重试") && menu.select()==Action::Load);
    menu.finish(answer(8,true,11));
    assert(menu.count()==9 && menu.select()==Action::Play);
    menu.move(-1);
    assert(!strcmp(shown(),"下一页") && menu.select()==Action::Load && menu.query.page==1 && menu.query.offset==11 && !menu.result);
    menu.finish(answer(3,true,40));
    menu.move(3);
    assert(!strcmp(shown(),"下一页"));
    menu.move(1);
    assert(!strcmp(shown(),"上一页") && menu.select()==Action::Load && !menu.query.page && !menu.query.offset);
    menu.finish(answer(0,false));
    assert(!strcmp(shown(),"本页无台 · 重试"));
    menu.back();
    assert(menu.screen==Screen::Regions && !menu.cursor && !menu.loading);
    menu.move(-1);
    assert(menu.cursor==33);
    menu.move(-6);
    assert(menu.cursor==27);
    menu.home_region=SIZE_MAX;
    assert(menu.region(0)==0 && menu.region(33)==33);
    menu.back(); menu.back();
    assert(!menu.visible());
}

void test_recent() {
    using namespace radio_recent;
    static RadioDirectoryPage page, back;
    uint8_t data[kBytes];
    const auto make=[](unsigned i) {
        RadioStation s{};
        std::snprintf(s.name,sizeof(s.name),"苏州新闻综合广播%u",i);
        std::snprintf(s.description,sizeof(s.description),"当地电台 · 网络直播");
        std::snprintf(s.url,sizeof(s.url),"http://lhttp.qtfm.cn/live/%u/64k.mp3",5000000+i);
        s.frequency_decihz=static_cast<uint16_t>(900+i);
        return s;
    };
    for (unsigned i=0;i<10;++i) insert_first(page,make(i));
    assert(page.count==8 && same(page.rows[0],make(9)) && same(page.rows[7],make(2)));
    insert_first(page,make(5));  // heard again: moves up, no duplicate
    assert(page.count==8 && same(page.rows[0],make(5)) && same(page.rows[7],make(2)));
    std::size_t size=pack(page,data,sizeof(data));
    assert(unpack(data,size,back.rows,8)==8);
    for (std::size_t i=0;i<8;++i)
        assert(same(page.rows[i],back.rows[i]) && !strcmp(page.rows[i].name,back.rows[i].name) &&
               !strcmp(page.rows[i].description,back.rows[i].description) && page.rows[i].frequency_decihz==back.rows[i].frequency_decihz);
    assert(!strcmp(back.rows[0].url,"http://lhttp.qingting.fm/live/5000005/64k.mp3"));
    // Any single station fits its record; too many long ones drop the oldest.
    RadioStation longest{};
    std::memset(longest.name,'n',sizeof(longest.name)-1); std::memset(longest.description,'d',sizeof(longest.description)-1);
    std::memset(longest.url,'u',sizeof(longest.url)-1); std::memcpy(longest.url,"http://",7);
    uint8_t one[kOneBytes];
    assert(pack(longest,one,sizeof(one)-1));
    for (unsigned i=0;i<4;++i) { longest.url[20]=static_cast<char>('a'+i); insert_first(page,longest); }
    size=pack(page,data,sizeof(data));
    assert(size<=sizeof(data) && unpack(data,size,back.rows,8)==2 && back.rows[0].url[20]=='d');
    // Damaged or foreign data never yields a bad station.
    size=pack(page,data,sizeof(data));
    for (std::size_t cut=0;cut<size;++cut) assert(unpack(data,cut,back.rows,8)<=2);
    data[0]=9;
    assert(!unpack(data,size,back.rows,8));
}

int main(int argc,char **argv) {
    test_directory_pages();
    test_library();
    test_recent();
    RadioStation stations[8] = {};RadioLocation preferred={},location={};
    std::strcpy(preferred.city,"珠海");std::strcpy(preferred.region,"广东");
    reset();
    for (const auto &channel : radio_national::kChannels) {
        assert(radio_catalog_search_station(channel.name,stations,1,&location,cancel)==1);
        assert(queries.empty() && !std::strcmp(stations[0].name,channel.name));
        assert(radio_national::featured_description(stations[0].description));
        assert(radio_national::channel_id(stations[0].url)==channel.id);
        char hls[64];
        assert(radio_hls::qingting_hls(stations[0].url,hls,sizeof(hls)));
        for (const auto &other : radio_national::kChannels)
            assert(&channel==&other || (channel.id!=other.id && std::strcmp(channel.name,other.name)));
    }
    assert(!radio_national::channel_id("https://example.org/live/339/64k.mp3"));
    assert(!radio_national::channel_id("http://lhttp.qtfm.cn/live/339"));
    city_fixture="["+station("本地一","https://lhttp.qtfm.cn/live/339/64k.mp3")+","+
                     station("本地二","http://lhttp-hw.qtfm.cn/live/339/64k.mp3?src=2")+"]";
    assert(radio_catalog_discover_location(preferred,stations,8,&location,cancel)==7);
    assert(!std::strcmp(stations[0].name,"本地一"));
    reset();
    city_fixture="["+station("珠海交通875","http://local/stream",",\"hls\":false,\"lastcheckok\":true")+","+
                      station("珠海先锋951","http://local/2.mp3")+"]";
    province_fixture="[";
    for(int i=0;i<8;++i)province_fixture+=(i?",":"")+station("广东省内"+std::to_string(i),"http://province/"+std::to_string(i));
    province_fixture+="]";
    auto n=radio_catalog_discover_location(preferred,stations,8,&location,cancel);
    assert(n==8&&ip_requests==0&&queries.size()==2);
    assert(!std::strcmp(stations[0].name,"珠海交通875")&&stations[0].frequency_decihz==875);
    assert(std::strstr(stations[0].description,"当地")&&std::strstr(stations[2].description,"省内"));unique(stations,n);

    // Voice handover stops after finding its target; browsing still tops up.
    // A missing named station must keep looking in the province directory.
    queries.clear();
    n=radio_catalog_discover_location(preferred,stations,8,&location,cancel,"");
    assert(n==8&&queries.size()==1&&!std::strcmp(stations[0].name,"珠海交通875"));
    queries.clear();
    n=radio_catalog_discover_location(preferred,stations,8,&location,cancel,"交通");
    assert(n==8&&queries.size()==1);
    queries.clear();
    n=radio_catalog_discover_location(preferred,stations,8,&location,cancel,"广东省内");
    assert(n==8&&queries.size()==2);

    reset();
    station_search_fixture="[]";
    n=radio_catalog_search_station("中国之声",stations,8,&location,cancel);
    assert(n==1&&!std::strcmp(stations[0].name,"中国之声")&&std::strstr(stations[0].url,"wxzgzs"));
    reset();
    station_search_fixture="["+station("经济之声北京","http://search/economy")+"]";
    n=radio_catalog_search_station("经济之声",stations,8,&location,cancel);
    assert(n==1&&!std::strcmp(stations[0].name,"经济之声北京")&&std::strstr(stations[0].description,"名称搜索"));

    reset();
    city_fixture="["+station("一台","http://unique/live")+"]";
    province_fixture="["+station("重复","http://unique/live")+","+station("省台","http://province/live")+"]";
    n=radio_catalog_discover_location(preferred,stations,8,&location,cancel);
    assert(n==8&&queries.size()==3&&!std::strcmp(stations[2].name,"中国之声") && std::strstr(stations[2].url,"/wxzgzs/"));unique(stations,n);

    reset();ip_city="Jiangmen";city_fixture="["+station("江门电台","http://jm/live")+"]";
    n=radio_catalog_discover(stations,8,&location,cancel);
    assert(n==7&&ip_requests==1&&!std::strcmp(location.city,"江门"));
    assert(queries[0].find("name=江门")!=std::string::npos);

    reset();fail_dns=true;fail_first=true;city_fixture="["+station("恢复","http://ok/live")+"]";
    n=radio_catalog_discover_location(preferred,stations,8,&location,cancel);
    assert(n==7&&queries[0].find("de1.")!=std::string::npos&&queries[1].find("fi1.")!=std::string::npos);

    reset();fake_dns=true;city_fixture="["+station("代理网络","http://proxy/live")+"]";
    n=radio_catalog_discover_location(preferred,stations,8,&location,cancel);
    assert(n==7&&queries[0].find("de1.")!=std::string::npos);

    reset();fail_all=true;
    n=radio_catalog_discover_location(preferred,stations,8,&location,cancel);assert(n==6);unique(stations,n);
    reset();stop_on_read=true;city_fixture="["+station("取消","http://cancel/live")+"]";
    assert(radio_catalog_discover_location(preferred,stations,8,&location,cancel)==0&&live_http==0);
    auto old_queries=queries.size();assert(radio_catalog_discover_location(preferred,stations,8,&location,cancel)==0&&queries.size()==old_queries);

    reset();
    city_fixture="["+station(std::string(9000,'X'),"http://oversize/live")+","+
        station("坏台","http://bad/live",",\"lastcheckok\":false")+","+
        station("HLS台","http://hls/live",",\"hls\":true")+","+
        "{\"name\":\"AAC台\",\"url\":\"http://aac/live.mp3\",\"codec\":\"AAC\"},"+
        station("长URL",std::string("http://url/")+std::string(300,'X'))+","+
        station("有效无后缀","http://valid/live")+"]";
    n=radio_catalog_discover_location(preferred,stations,8,&location,cancel);
    assert(n==7&&!std::strcmp(stations[0].name,"有效无后缀")&&live_http==0);

    char object[32];RadioJsonStream parser(object,sizeof(object));std::vector<std::string> objects;
    std::string body="[{\"a\":\"}\\\"{\",\"b\":{}},{\"large\":\""+std::string(100,'x')+"\"},{\"last\":1}]";
    for(char c:body)parser.Feed(&c,1,[&](const char *json){objects.emplace_back(json);});
    assert(parser.Complete()&&objects.size()==2&&objects[1]=="{\"last\":1}");
    RadioJsonStream truncated(object,sizeof(object));truncated.Feed("[{",2,[](const char *){});assert(!truncated.Complete());
    RadioJsonStream invalid(object,sizeof(object));invalid.Feed("[{},]",5,[](const char *){});assert(!invalid.Complete());
    if(argc==3) {
        reset();
        std::ifstream local(argv[1]),province(argv[2]);assert(local&&province);
        city_fixture.assign(std::istreambuf_iterator<char>(local),{});
        province_fixture.assign(std::istreambuf_iterator<char>(province),{});
        n=radio_catalog_discover_location(preferred,stations,8,&location,cancel);
        assert(n==8&&std::strstr(stations[0].name,"珠海")&&std::strstr(stations[1].name,"珠海"));
        unique(stations,n);
        std::puts("Live directory fixtures through production parser: 2 Zhuhai + 6 province stations");
        for(std::size_t i=0;i<n;++i)std::printf("%zu: %s | %s\n",i+1,stations[i].name,stations[i].description);
    }
    std::puts("Radio: shared city, IP translation, sparse top-up/dedup, mirror failover, cancellation, MP3 metadata and bounded streamed JSON: PASS");
}
