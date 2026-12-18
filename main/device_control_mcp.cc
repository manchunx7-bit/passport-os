#include "device_control.h"
#include "apps/audiobook/audiobook_shelf.h"
#include "apps/home/home_profile.h"
#include "apps/home/home_weather.h"
#include "apps/netease/netease_voice_search.h"
#include "apps/radio/radio_catalog.h"
#include "launcher/app_registry.h"
#include "ui/ui_palette.h"
#include <apps/xiaozhi/xiaozhi_ui.h>
#include <cJSON.h>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <new>

namespace device_control {
namespace {
// Music tools come in two descriptions: the default music app (most recently
// used, see default_music_app) takes unnamed requests.
const char kMusicSearch[] = R"({"name":"self.music.search","description":"Search the user's own NetEase Cloud Music (网易云音乐) library on THIS device while staying in this conversation. Call it FIRST for any request naming a song or an artist, and NEVER use search_music or any built-in cloud music tool instead. Returns up to 5 results (song_id, name, artist) in relevance order. If the first result matches the request (title, and singer when given), immediately call self.music.play with source=search, the same query and its song_id, and tell the user which song and singer will play. Only if several versions are equally plausible (original/live/cover) and the user gave no hint, briefly ask which one. NetEase lacks some artists' originals (e.g. 周杰伦): then say only a cover is available and play it if the user agrees.","inputSchema":{"type":"object","properties":{"query":{"type":"string","maxLength":20}},"required":["query"]}})";
const char kMusicSearchQqDefault[] = R"({"name":"self.music.search","description":"Search the user's own NetEase Cloud Music (网易云音乐) library on THIS device while staying in this conversation. Use it ONLY when the user names 网易云; QQ音乐 is the default music app, so other requests go to self.qq_music.play. For a 网易云 request naming a song or an artist call it FIRST, and NEVER use search_music or any built-in cloud music tool instead. Returns up to 5 results (song_id, name, artist) in relevance order. If the first result matches the request (title, and singer when given), immediately call self.music.play with source=search, the same query and its song_id, and tell the user which song and singer will play. Only if several versions are equally plausible (original/live/cover) and the user gave no hint, briefly ask which one. NetEase lacks some artists' originals (e.g. 周杰伦): then say only a cover is available and play it if the user agrees.","inputSchema":{"type":"object","properties":{"query":{"type":"string","maxLength":20}},"required":["query"]}})";
const char kMusicPlay[] = R"({"name":"self.music.play","description":"Play music on THIS device from the user's own logged-in NetEase Cloud Music (网易云音乐) account, which has the user's full library and membership. For EVERY request to play a song, an artist or music use this tool (after self.music.search for a song or artist) and NEVER search_music, play_music or any built-in cloud music tool. source=search: the searched query plus song_id of the chosen result; the other results follow. source=favorites: 我喜欢的音乐; daily: 每日推荐; playlist: the user's own or saved playlist, or a chart 热歌榜/新歌榜/飙升榜/原创榜, given as name. shuffle=true for 随机播放. stop_after_minutes pauses playback later, e.g. 半小时后停 = 30. Exits this Xiaozhi conversation after the reply; open Xiaozhi again for more voice control. Except for a chosen search result the playing song is unknown: do not name one. Favorites, daily and personal playlists need the device logged in.","inputSchema":{"type":"object","properties":{"source":{"type":"string","enum":["search","favorites","daily","playlist"]},"query":{"type":"string","maxLength":20},"song_id":{"type":"integer","minimum":1},"name":{"type":"string","maxLength":20},"shuffle":{"type":"boolean"},"stop_after_minutes":{"type":"integer","minimum":1,"maximum":180}},"required":["source"]}})";
const char kMusicPlayQqDefault[] = R"({"name":"self.music.play","description":"Play music on THIS device from the user's own logged-in NetEase Cloud Music (网易云音乐) account, which has the user's full library and membership. Use it ONLY when the user names 网易云 or asks for 每日推荐; QQ音乐 is the default music app, so other music requests go to self.qq_music.play. For a 网易云 song or artist call self.music.search first, and NEVER use search_music, play_music or any built-in cloud music tool. source=search: the searched query plus song_id of the chosen result; the other results follow. source=favorites: 我喜欢的音乐; daily: 每日推荐; playlist: the user's own or saved playlist, or a chart 热歌榜/新歌榜/飙升榜/原创榜, given as name. shuffle=true for 随机播放. stop_after_minutes pauses playback later, e.g. 半小时后停 = 30. Exits this Xiaozhi conversation after the reply; open Xiaozhi again for more voice control. Except for a chosen search result the playing song is unknown: do not name one. Favorites, daily and personal playlists need the device logged in.","inputSchema":{"type":"object","properties":{"source":{"type":"string","enum":["search","favorites","daily","playlist"]},"query":{"type":"string","maxLength":20},"song_id":{"type":"integer","minimum":1},"name":{"type":"string","maxLength":20},"shuffle":{"type":"boolean"},"stop_after_minutes":{"type":"integer","minimum":1,"maximum":180}},"required":["source"]}})";
const char kQqMusicPlay[] = R"({"name":"self.qq_music.play","description":"Play music on THIS device from the user's logged-in QQ音乐 (QQ Music). Use it ONLY when the user names QQ音乐 or QQ; other music requests go to self.music.search / self.music.play (网易云音乐, the default). NEVER use search_music, play_music or any built-in cloud music tool. source=search: query=song title and/or singer, e.g. 晴天 周杰伦; plays the best match, then the other matches, then 热歌榜. hot=热歌榜/热门歌曲; pop=流行榜; new=新歌首发/最新歌曲; favorites=我喜欢的音乐; guess=猜你喜欢/个性推荐; playlist=the user's own QQ playlist given as name. shuffle=true for 随机播放 of a list. Playback continues automatically with other songs of the list. stop_after_minutes pauses playback later, e.g. 半小时后停 = 30. Exits this Xiaozhi conversation after the reply; open Xiaozhi again for more voice control. Except for search the playing song is unknown: do not name one. Needs the device logged in to QQ音乐, otherwise the app shows its WeChat login code.","inputSchema":{"type":"object","properties":{"source":{"type":"string","enum":["search","hot","pop","new","favorites","guess","playlist"]},"query":{"type":"string","maxLength":20},"name":{"type":"string","maxLength":20},"shuffle":{"type":"boolean"},"stop_after_minutes":{"type":"integer","minimum":1,"maximum":180}},"required":["source"],"additionalProperties":false}})";
const char kQqMusicPlayDefault[] = R"({"name":"self.qq_music.play","description":"Play music on THIS device from the user's logged-in QQ音乐 (QQ Music), the device's default music app. Use it for EVERY request to play a song, an artist or music unless the user names 网易云, and NEVER use search_music, play_music or any built-in cloud music tool. source=search: query=song title and/or singer, e.g. 晴天 周杰伦; plays the best match, then the other matches, then 热歌榜. hot=热歌榜/热门歌曲; pop=流行榜; new=新歌首发/最新歌曲; favorites=我喜欢的音乐; guess=猜你喜欢/个性推荐; playlist=the user's own QQ playlist given as name. shuffle=true for 随机播放 of a list. Playback continues automatically with other songs of the list. stop_after_minutes pauses playback later, e.g. 半小时后停 = 30. Exits this Xiaozhi conversation after the reply; open Xiaozhi again for more voice control. Except for search the playing song is unknown: do not name one. Needs the device logged in to QQ音乐, otherwise the app shows its WeChat login code.","inputSchema":{"type":"object","properties":{"source":{"type":"string","enum":["search","hot","pop","new","favorites","guess","playlist"]},"query":{"type":"string","maxLength":20},"name":{"type":"string","maxLength":20},"shuffle":{"type":"boolean"},"stop_after_minutes":{"type":"integer","minimum":1,"maximum":180}},"required":["source"],"additionalProperties":false}})";
const char *const schemas[] = {
R"({"name":"self.pomodoro.control","description":"Control or query the device's actual pomodoro timer (番茄钟). action: status/start/pause/resume/reset. start defaults to focus=25 minutes; short_break=5 and long_break=15 are the only other durations. Do not claim unsupported custom durations. phase is allowed only with start. Starting an already running same phase does not restart it; use resume for a paused timer. Reset only on explicit user request; never automatically reset to resolve a conflict. Starting stays in Xiaozhi and continues counting after leaving it or screen sleep. Open the pomodoro app separately only if asked. Read actual returned status and remaining_seconds. Timer is not saved across power-off. Completion shows on screen; sound waits while another audio app owns the speaker.","inputSchema":{"type":"object","properties":{"action":{"type":"string","enum":["status","start","pause","resume","reset"]},"phase":{"type":"string","enum":["focus","short_break","long_break"]}},"required":["action"],"additionalProperties":false}})",
R"({"name":"self.device.get_status","description":"Read this device's saved volume, brightness, battery_percent, theme, screen_timeout_seconds, key_sound, current_app, default_music (netease or qq_music), Home profile (name, signature, city), and cached local weather/PM2.5. Use the actual tool result; do not guess device state.","inputSchema":{"type":"object","properties":{}}})",
R"({"name":"self.audio.set_volume","description":"Persist speaker volume. target master (default) for speech/media, pomodoro for 番茄钟铃声, reminder for 提醒铃声. Exactly one of percent or delta. For louder/quieter use delta +10/-10. Zero mutes only that target. Report its returned percentage only on saved=true.","inputSchema":{"type":"object","properties":{"percent":{"type":"integer","minimum":0,"maximum":100},"delta":{"type":"integer","minimum":-100,"maximum":100},"target":{"type":"string","enum":["master","pomodoro","reminder"]}}}})",
R"({"name":"self.screen.set_brightness","description":"Change AND persist this device's screen brightness. Use exactly one of percent (absolute 10..100) or delta (signed percentage points -100..100). For brighter/dimmer without an amount use delta +10/-10. Values clamp to 10..100 to keep the display readable. Only claim saved on saved=true; report brightness_percent. Survives reboot and screen sleep/wake.","inputSchema":{"type":"object","properties":{"percent":{"type":"integer","minimum":10,"maximum":100},"delta":{"type":"integer","minimum":-100,"maximum":100}}}})",
R"({"name":"self.settings.update","description":"Change AND persist device UI settings. theme: classic=经典绿, travel=旅行仪器, playful=像素白, neon=霓虹黑, studio=曜石工坊. screen_timeout_seconds: 0 (常亮), 15, 30, 60, 120 or 300. key_sound: enable/disable touch key clicks. Specify at least one field; only report saved on saved=true.","inputSchema":{"type":"object","properties":{"theme":{"type":"string","enum":["classic","travel","playful","neon","studio"]},"screen_timeout_seconds":{"type":"integer","enum":[0,15,30,60,120,300]},"key_sound":{"type":"boolean"}},"additionalProperties":false}})",
R"({"name":"self.profile.update","description":"Edit AND persist the owner name and/or signature displayed on this device's Home screen (首页名片名字与个性签名). name: <=31 UTF-8 bytes (~9 Chinese chars). signature: <=95 UTF-8 bytes (~31 Chinese chars). Empty string clears the field. Keeps city, weather coordinates, portrait and share cards unchanged. Specify at least one field; clarify if ambiguous and only report saved on saved=true.","inputSchema":{"type":"object","properties":{"name":{"type":"string"},"signature":{"type":"string"}},"additionalProperties":false}})",
nullptr, // Generated from enabled, openable apps.
R"({"name":"self.application.set_enabled","description":"设置设备应用菜单开关，保存到设备并同步 Studio。仅当用户明确要求禁用、从菜单隐藏、重新启用或恢复到菜单时调用。打开应用或返回首页用 self.application.open。如果只说关闭而不清楚是退出还是禁用，先询问。启用后留在小智，游戏成绩保留。sound_jump=声音跳一跳/声控跳跃，game=像素游戏，tetris=俄罗斯方块，voice=随身语音，music 或 netease=网易云音乐，qq_music=QQ音乐，radio=收音机。仅 saved=true 时报告成功。","inputSchema":{"type":"object","properties":{"app":{"type":"string","enum":["music","netease","qq_music","radio","podcast","audiobook","reminders","lists","pomodoro","stopwatch","tetris","sound_jump","game","muse","voice"]},"enabled":{"type":"boolean"}},"required":["app","enabled"],"additionalProperties":false}})",
kMusicSearch,
kMusicPlay,kQqMusicPlay,
R"({"name":"self.radio.play","description":"Play live internet radio in this device's 城市收音机 app. You may give city=中国城市或省份 and optional station=电台名称关键词, for example city 北京 + station 交通. You may also give station alone to search by station name without a city, for example 播放一下中国之声的电台 or 播放经济之声. For a national station such as 中国之声, use station=中国之声 and omit city. If several stations match, prefer the first clear result or ask for a city. If city is omitted, station is required. stop_after_minutes pauses the radio later, e.g. 半小时后停 = 30. Exits this Xiaozhi conversation after the reply. Stations come from a public directory or verified presets, and the result shows on screen.","inputSchema":{"type":"object","properties":{"city":{"type":"string","maxLength":16},"station":{"type":"string","maxLength":20},"stop_after_minutes":{"type":"integer","minimum":1,"maximum":180}},"anyOf":[{"required":["city"]},{"required":["station"]}]}})",
R"({"name":"self.podcast.play","description":"Play a podcast on this device. Use for podcast requests instead of music or radio tools. source=search and query=the show name for 播放声动早咖啡; hot for 播一个热门播客; recommended for 播个推荐播客 or 想听播客. latest=true only when the user asks for the latest episode. stop_after_minutes pauses playback later, e.g. 半小时后停 = 30. The device searches and plays after exiting Xiaozhi. Say you will look for it, without promising playback, a particular result or an episode title before the app resolves it.","inputSchema":{"type":"object","properties":{"source":{"type":"string","enum":["search","hot","recommended"]},"query":{"type":"string","maxLength":20},"latest":{"type":"boolean"},"stop_after_minutes":{"type":"integer","minimum":1,"maximum":180}},"required":["source"],"additionalProperties":false}})",
R"({"name":"self.audiobook.play","description":"Play an audiobook (听书/有声书/有声小说/评书) in this device's 听书 app. Use for audiobook or storytelling requests instead of podcast, music or radio tools. source=search and query=the book title for 听书三体 or 播放有声书盗墓笔记; resume for 继续听书; hot for 听一本热门有声书 or 推荐有声书. stop_after_minutes stops playback and powers off later, e.g. 半小时后停 = 30. The device searches or resumes after exiting Xiaozhi; do not promise a particular book or chapter before the app resolves it.","inputSchema":{"type":"object","properties":{"source":{"type":"string","enum":["search","resume","hot"]},"query":{"type":"string","maxLength":20},"stop_after_minutes":{"type":"integer","minimum":1,"maximum":180}},"required":["source"],"additionalProperties":false}})",
R"({"name":"self.audiobook.shelf","description":"List up to 5 books saved on this device's audiobook shelf (听书书架) with current chapter and track count while staying in this conversation. Call before answering what is on the shelf or picking a book to resume via self.audiobook.play (source=search, query=title).","inputSchema":{"type":"object","properties":{},"additionalProperties":false}})"
};
constexpr size_t kToolCount = sizeof(schemas) / sizeof(schemas[0]);
constexpr const char *tool_names[] = {
    "self.pomodoro.control",
    "self.device.get_status",
    "self.audio.set_volume",
    "self.screen.set_brightness",
    "self.settings.update",
    "self.profile.update",
    "self.application.open",
    "self.application.set_enabled",
    "self.music.search",
    "self.music.play",
    "self.qq_music.play",
    "self.radio.play",
    "self.podcast.play",
    "self.audiobook.play",
    "self.audiobook.shelf",
};
constexpr passport_app_id_t tool_owners[] = {
    APP_ID_POMODORO,
    APP_ID_COUNT, APP_ID_COUNT, APP_ID_COUNT, APP_ID_COUNT, APP_ID_COUNT,
    APP_ID_COUNT,
    APP_ID_COUNT, APP_ID_NETEASE, APP_ID_NETEASE, APP_ID_QQ_MUSIC, APP_ID_RADIO,
    APP_ID_PODCAST, APP_ID_AUDIOBOOK, APP_ID_AUDIOBOOK,
};
static_assert(sizeof(tool_names) / sizeof(tool_names[0]) == kToolCount, "tool name table out of sync");
static_assert(sizeof(tool_owners) / sizeof(tool_owners[0]) == kToolCount, "tool owner table out of sync");
constexpr size_t kApplicationOpenIndex = 6;
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
std::string print(cJSON *value) {
    char *raw=cJSON_PrintUnformatted(value);
    std::string text=raw?raw:"{}";cJSON_free(raw);return text;
}
std::string reply(cJSON *value, bool error) {
    Json result(cJSON_CreateObject(),cJSON_Delete);
    cJSON *content=cJSON_AddArrayToObject(result.get(),"content");
    cJSON *item=cJSON_CreateObject();cJSON_AddItemToArray(content,item);
    cJSON_AddStringToObject(item,"type","text");
    cJSON_AddStringToObject(item,"text",print(value).c_str());
    cJSON_AddBoolToObject(result.get(),"isError",error);return print(result.get());
}
std::string fail(const char *reason) {
    Json value(cJSON_CreateObject(),cJSON_Delete);
    cJSON_AddBoolToObject(value.get(),"saved",false);
    cJSON_AddStringToObject(value.get(),"error",reason);return reply(value.get(),true);
}
bool integer(const cJSON *value,int low,int high) {
    return cJSON_IsNumber(value) && value->valuedouble>=low && value->valuedouble<=high &&
        value->valuedouble==value->valueint;
}
const char *const timer_actions[] = {"status","start","pause","resume","reset"};
const char *const timer_phases[] = {"focus","short_break","long_break"};
const char *const timer_states[] = {"ready","running","paused","finished"};
const char *const theme_keys[] = {"classic","travel","playful","neon","studio"};
const uint16_t timeout_choices[] = {0,15,30,60,120,300};
const char *theme_key(uint8_t theme) {
    return theme < UI_THEME_COUNT ? theme_keys[theme] : "unknown";
}
bool parse_theme(const char *name, uint8_t *out) {
    for (uint8_t i = 0; i < UI_THEME_COUNT; ++i) {
        if (!std::strcmp(name, theme_keys[i])) { *out = i; return true; }
    }
    return false;
}
bool valid_timeout(int seconds) {
    for (uint16_t candidate : timeout_choices) if (static_cast<int>(candidate) == seconds) return true;
    return false;
}
bool allowed_fields(const cJSON *args, std::initializer_list<const char *> allowed) {
    for (const cJSON *p = args->child; p; p = p->next) {
        bool ok = false;
        for (const char *key : allowed) if (p->string && !std::strcmp(p->string, key)) ok = true;
        if (!ok) return false;
        for (const cJSON *q = args->child; q != p; q = q->next)
            if (q->string && p->string && !std::strcmp(q->string, p->string)) return false;
    }
    return true;
}
bool has_control_chars(const char *s) {
    for (; *s; ++s) {
        const unsigned char c = static_cast<unsigned char>(*s);
        if (c < 0x20 || c == 0x7F) return true;
    }
    return false;
}
// Copies a text argument; error names what is missing in words the user hears.
bool text_field(const cJSON *args,const char *key,bool required,char *out,size_t capacity,const char **error) {
    const cJSON *value=cJSON_GetObjectItemCaseSensitive(args,key);
    const bool city=!std::strcmp(key,"city"),list=!std::strcmp(key,"name"),station=!std::strcmp(key,"station");
    if (!value && !required) return true;
    if (!cJSON_IsString(value) || !value->valuestring[0]) {
        *error=city?"请说出要播放的城市或省份":list?"请说出要播放的歌单名称":station?"电台名称必须是文字":"请说出要播放的歌名或歌手";
        return false;
    }
    if (std::strlen(value->valuestring)>=capacity) {
        *error=city?"城市名称太长":list?"歌单名称太长":station?"电台名称太长":"歌名或歌手太长";
        return false;
    }
    std::strcpy(out,value->valuestring);
    return true;
}
// Runs on the Xiaozhi control task and returns results to the conversation;
// the search itself uses its own short-lived task.
std::string search(const cJSON *args) {
    char query[voice_intent::kNameBytes];
    const char *error=nullptr;
    if (!text_field(args,"query",true,query,sizeof(query),&error)) return fail(error);
    std::unique_ptr<netease::Song[]> songs(new (std::nothrow) netease::Song[netease::kVoiceSearchResults]);
    if (!songs) return fail("设备内存暂时不足，可直接用 self.music.play 的 source=search 播放");
    size_t count=0;
    switch (netease::voice_search(query,songs.get(),&count,8000)) {
        case netease::Result::Ok:case netease::Result::Api:break;  // Api: nothing matched
        case netease::Result::NoMemory:return fail("设备内存暂时不足，可直接用 self.music.play 的 source=search 播放");
        case netease::Result::Cancelled:return fail("搜索超时，可直接用 self.music.play 的 source=search 播放");
        default:return fail("网络错误，搜索失败，请稍后再试");
    }
    Json value(cJSON_CreateObject(),cJSON_Delete);
    cJSON_AddStringToObject(value.get(),"query",query);
    cJSON_AddNumberToObject(value.get(),"found",static_cast<double>(count));
    cJSON *results=cJSON_AddArrayToObject(value.get(),"results");
    for (size_t i=0;i<count;++i) {
        cJSON *item=cJSON_CreateObject();cJSON_AddItemToArray(results,item);
        cJSON_AddNumberToObject(item,"song_id",static_cast<double>(songs[i].id));
        cJSON_AddStringToObject(item,"name",songs[i].name);
        cJSON_AddStringToObject(item,"artist",songs[i].artist);
    }
    return reply(value.get(),false);
}
std::string shelf_query(const cJSON *args) {
    if (!allowed_fields(args, {})) return fail("书架查询不接受额外参数");
    std::unique_ptr<audiobook::ShelfItem[]> items(new (std::nothrow) audiobook::ShelfItem[audiobook::kShelfCapacity]);
    if (!items) return fail("设备内存暂时不足，请稍后再试");
    const size_t count = audiobook::read_shelf_summary(items.get(), audiobook::kShelfCapacity);
    Json value(cJSON_CreateObject(), cJSON_Delete);
    cJSON_AddNumberToObject(value.get(), "count", static_cast<double>(count));
    cJSON *books = cJSON_AddArrayToObject(value.get(), "books");
    for (size_t i = 0; i < count; ++i) {
        cJSON *row = cJSON_CreateObject();
        cJSON_AddItemToArray(books, row);
        cJSON_AddNumberToObject(row, "index", static_cast<double>(i + 1));
        cJSON_AddStringToObject(row, "title", items[i].title);
        cJSON_AddNumberToObject(row, "chapter", static_cast<double>(items[i].chapter));
        cJSON_AddNumberToObject(row, "tracks", static_cast<double>(items[i].tracks));
        cJSON_AddBoolToObject(row, "finished", items[i].finished);
    }
    return reply(value.get(), false);
}
}
static passport_app_id_t available_music_app() {
    const auto preferred = default_music_app();
    if (app_registry_enabled(preferred)) return preferred;
    const auto other = preferred == APP_ID_QQ_MUSIC ? APP_ID_NETEASE : APP_ID_QQ_MUSIC;
    return app_registry_enabled(other) ? other : APP_ID_COUNT;
}
bool tool_enabled(size_t index) {
    return tool_owners[index] == APP_ID_COUNT || app_registry_enabled(tool_owners[index]);
}
std::string application_schema() {
    std::string enum_values = "\"launcher\"";
    std::string labels = "launcher=应用列表";
    if (available_music_app() != APP_ID_COUNT) {
        enum_values += ",\"music\"";
        labels += "; music=默认音乐";
    }
    for (size_t i = 0; i < app_registry_openable_count(); ++i) {
        const passport_app_t *app = app_registry_get_openable(i);
        if (!app || !app->key) continue;
        enum_values += ",\"";
        enum_values += app->key;
        enum_values += '"';
        labels += "; ";
        labels += app->key;
        labels += '=';
        labels += app->name ? app->name : app->key;
    }
    return R"({"name":"self.application.open","description":"Open an enabled built-in device app on explicit request. Available: )" +
        labels +
        R"(. Ask which app if ambiguous. Opens its screen only. Switching exits this Xiaozhi conversation after the tool reply; do not promise continued background voice control.","inputSchema":{"type":"object","properties":{"app":{"type":"string","enum":[)" +
        enum_values + R"(]}},"required":["app"]}})";
}
std::string s_application_schema;
size_t tool_count() {
    size_t count = 0;
    for (size_t i = 0; i < kToolCount; ++i) if (tool_enabled(i)) ++count;
    return count;
}
const char *tool_schema(size_t index) {
    for (size_t i = 0; i < kToolCount; ++i) {
        if (!tool_enabled(i)) continue;
        if (index == 0) {
            if (i == kApplicationOpenIndex) {
                s_application_schema = application_schema();
                return s_application_schema.c_str();
            }
            const char *schema = schemas[i];
            if (available_music_app() != APP_ID_QQ_MUSIC) return schema;
            return schema == kMusicSearch ? kMusicSearchQqDefault : schema == kMusicPlay ? kMusicPlayQqDefault :
                   schema == kQqMusicPlay ? kQqMusicPlayDefault : schema;
        }
        --index;
    }
    return nullptr;
}
passport_app_id_t tool_owner(const char *name) {
    for (size_t i = 0; i < kToolCount; ++i)
        if (!std::strcmp(name, tool_names[i])) return tool_owners[i];
    return APP_ID_COUNT;
}
std::string call(const char *name,const cJSON *args,uint64_t token) {
    Request request;
    const passport_app_id_t owner = tool_owner(name);
    if (owner != APP_ID_COUNT && !app_registry_enabled(owner))
        return fail("该应用已在设置中关闭，请先在设置里开启");
    if (!std::strcmp(name,"self.device.get_status")) request.action=Action::Status;
    else if (!std::strcmp(name,"self.audio.set_volume")) request.action=Action::Volume;
    else if (!std::strcmp(name,"self.screen.set_brightness")) request.action=Action::Brightness;
    else if (!std::strcmp(name,"self.settings.update")) request.action=Action::Settings;
    else if (!std::strcmp(name,"self.profile.update")) request.action=Action::Profile;
    else if (!std::strcmp(name,"self.application.set_enabled")) request.action=Action::AppEnabled;
    else if (!std::strcmp(name,"self.application.open")) request.action=Action::Open;
    else if (!std::strcmp(name,"self.pomodoro.control")) request.action=Action::Pomodoro;
    else if (!std::strcmp(name,"self.music.play") || !std::strcmp(name,"self.qq_music.play") || !std::strcmp(name,"self.radio.play") ||
             !std::strcmp(name,"self.podcast.play") || !std::strcmp(name,"self.audiobook.play")) request.action=Action::Handover;
    else if (!std::strcmp(name,"self.music.search")) return cJSON_IsObject(args)?search(args):fail("请说出要搜索的歌名或歌手");
    else if (!std::strcmp(name,"self.audiobook.shelf")) return cJSON_IsObject(args)?shelf_query(args):fail("请提供有效的书架查询参数");
    else return {};
    if (!cJSON_IsObject(args)) return fail("请提供有效的设备控制参数");
    request.token=token;
    if (request.action==Action::Volume || request.action==Action::Brightness) {
        if (request.action == Action::Volume) {
            const cJSON *target = cJSON_GetObjectItemCaseSensitive(args, "target");
            if (target) {
                const char *kind = cJSON_GetStringValue(target);
                if (!kind) return fail("请选择音量类型");
                if (!std::strcmp(kind, "pomodoro")) request.action = Action::PomodoroVolume;
                else if (!std::strcmp(kind, "reminder")) request.action = Action::ReminderVolume;
                else if (std::strcmp(kind, "master")) return fail("请选择音量类型");
            }
        }
        const cJSON *percent=cJSON_GetObjectItemCaseSensitive(args,"percent");
        const cJSON *delta=cJSON_GetObjectItemCaseSensitive(args,"delta");
        if (bool(percent)==bool(delta)) return fail("请只指定一个绝对百分比或增减幅度");
        const cJSON *value=percent?percent:delta;
        if (!integer(value,delta?-100:request.action==Action::Brightness?10:0,100))
            return fail("音量范围0到100，亮度范围10到100；增减幅度为整数百分比");
        request.value=value->valueint;request.relative=delta!=nullptr;
    } else if (request.action==Action::Settings) {
        if (!allowed_fields(args, {"theme", "screen_timeout_seconds", "key_sound"}))
            return fail("存在不支持或重复的设置参数");
        const cJSON *theme = cJSON_GetObjectItemCaseSensitive(args, "theme");
        const cJSON *timeout = cJSON_GetObjectItemCaseSensitive(args, "screen_timeout_seconds");
        const cJSON *key_sound = cJSON_GetObjectItemCaseSensitive(args, "key_sound");
        if (!theme && !timeout && !key_sound) return fail("请指定要修改的主题、熄屏时间或按键音效");
        if (theme) {
            if (!cJSON_IsString(theme) || !parse_theme(theme->valuestring, &request.theme))
                return fail("不支持的主题，可选：经典绿、旅行仪器、像素白、霓虹黑、曜石工坊");
            request.has_theme = true;
        }
        if (timeout) {
            if (!integer(timeout, 0, 300) || !valid_timeout(timeout->valueint))
                return fail("熄屏时间仅支持 0（常亮）、15、30、60、120 或 300 秒");
            request.timeout = static_cast<uint16_t>(timeout->valueint);
            request.has_timeout = true;
        }
        if (key_sound) {
            if (!cJSON_IsBool(key_sound)) return fail("按键音效参数必须是 true 或 false");
            request.key_sound = cJSON_IsTrue(key_sound);
            request.has_key_sound = true;
        }
    } else if (request.action==Action::Profile) {
        if (!allowed_fields(args, {"name", "signature"})) return fail("存在不支持或重复的资料参数");
        const cJSON *pname = cJSON_GetObjectItemCaseSensitive(args, "name");
        const cJSON *sig = cJSON_GetObjectItemCaseSensitive(args, "signature");
        if (!pname && !sig) return fail("请说明要修改的名字或个性签名");
        if (pname) {
            if (!cJSON_IsString(pname)) return fail("名字必须是文字");
            if (has_control_chars(pname->valuestring)) return fail("名字不能包含换行或控制字符");
            if (std::strlen(pname->valuestring) >= sizeof(request.profile_name))
                return fail("名字太长，最多约 9 个汉字或 31 个字母");
            std::strcpy(request.profile_name, pname->valuestring);
            request.has_name = true;
        }
        if (sig) {
            if (!cJSON_IsString(sig)) return fail("个性签名必须是文字");
            if (has_control_chars(sig->valuestring)) return fail("个性签名不能包含换行或控制字符");
            if (std::strlen(sig->valuestring) >= sizeof(request.profile_signature))
                return fail("个性签名太长，最多约 31 个汉字或 95 个字母");
            std::strcpy(request.profile_signature, sig->valuestring);
            request.has_signature = true;
        }
    } else if (request.action==Action::Pomodoro) {
        unsigned fields=0;
        for (const cJSON *field=args->child;field;field=field->next) {
            const unsigned bit=field->string&&!std::strcmp(field->string,"action")?1:
                field->string&&!std::strcmp(field->string,"phase")?2:0;
            if (!bit || (fields&bit)) return fail("番茄钟只接受 action 和 phase，暂不支持自定义时长");
            fields|=bit;
        }
        const auto *action=cJSON_GetObjectItemCaseSensitive(args,"action");
        const auto *phase=cJSON_GetObjectItemCaseSensitive(args,"phase");
        if (!cJSON_IsString(action)) return fail("请指定查询、开始、暂停、继续或重置番茄钟");
        unsigned index=0;
        while (index<5 && std::strcmp(action->valuestring,timer_actions[index])) ++index;
        if (index==5) return fail("不支持的番茄钟操作");
        request.timer_action=static_cast<pomodoro_action_t>(index);
        if (phase) {
            if (request.timer_action!=POMODORO_START || !cJSON_IsString(phase))
                return fail("仅开始计时时可以指定专注或休息类型");
            index=0;
            while (index<3 && std::strcmp(phase->valuestring,timer_phases[index])) ++index;
            if (index==3) return fail("仅支持25分钟专注、5分钟短休息、15分钟长休息");
            request.timer_phase=static_cast<uint8_t>(index);
        }
    } else if (request.action==Action::Open || request.action==Action::AppEnabled) {
        const auto *app=cJSON_GetObjectItemCaseSensitive(args,"app");
        if (!cJSON_IsString(app)) return fail("请明确应用名称");
        if (!std::strcmp(app->valuestring, "launcher")) request.app = APP_ID_LAUNCHER;
        if (!std::strcmp(app->valuestring, "music"))
            request.app = request.action == Action::Open ? available_music_app() : APP_ID_NETEASE;
        const bool opening = request.action == Action::Open;
        const size_t count = opening ? app_registry_openable_count() : app_registry_toggle_count();
        for (size_t i = 0; i < count && request.app == APP_ID_COUNT; ++i) {
            const auto *candidate = opening ? app_registry_get_openable(i) : app_registry_get_toggleable(i);
            if (candidate && candidate->key && !std::strcmp(app->valuestring, candidate->key))
                request.app = candidate->id;
        }
        if (opening && request.app == APP_ID_COUNT) {
            for (size_t i = 0; i < app_registry_toggle_count(); ++i) {
                const auto *item = app_registry_get_toggleable(i);
                if (item && !std::strcmp(app->valuestring, item->key) && !app_registry_enabled(item->id))
                    return fail("该应用已禁用，请先在设置中开启");
            }
        }
        if (request.app == APP_ID_COUNT) return fail("设备没有这个应用");
        if (request.action==Action::AppEnabled) {
            const auto *enabled=cJSON_GetObjectItemCaseSensitive(args,"enabled");
            if (!cJSON_IsBool(enabled)) return fail("请明确要启用还是禁用");
            if (request.app==APP_ID_XIAOZHI) return fail("请在 Studio 中设置小智自己的开关");
            request.enabled=cJSON_IsTrue(enabled);
        }
    } else if (request.action==Action::Handover) {
        using voice_intent::Source;
        auto &media=request.handover;
        const char *error=nullptr;
        const auto *stop=cJSON_GetObjectItemCaseSensitive(args,"stop_after_minutes");
        if (stop) {
            if (!integer(stop,1,voice_intent::kMaxStopMinutes)) return fail("定时停止请用1到180分钟的整数");
            media.stop_minutes=static_cast<uint16_t>(stop->valueint);
        }
        if (!std::strcmp(name,"self.radio.play")) {
            media.app=APP_ID_RADIO;media.source=Source::Radio;
            const auto *city = cJSON_GetObjectItemCaseSensitive(args, "city");
            const auto *station = cJSON_GetObjectItemCaseSensitive(args, "station");
            if (!city && !station) return fail("请说出城市、省份或电台名称");
            if (city && !text_field(args,"city",true,media.name,sizeof(RadioLocation::city),&error)) return fail(error);
            if (!text_field(args,"station",!city,media.detail,sizeof(media.detail),&error)) return fail(error);
            if (city && !radio_catalog_known_place(media.name))
                return fail("没有这个城市或省份的电台目录，请说中国的城市或省份名");
            media.radio_station_only = !city;
        } else if (!std::strcmp(name,"self.podcast.play")) {
            const auto *source = cJSON_GetObjectItemCaseSensitive(args, "source");
            const auto *latest = cJSON_GetObjectItemCaseSensitive(args, "latest");
            const auto *query = cJSON_GetObjectItemCaseSensitive(args, "query");
            if (!cJSON_IsString(source) || (latest && !cJSON_IsBool(latest)))
                return fail("请指定播客名称、热门或推荐");
            media.app = APP_ID_PODCAST;
            if (!std::strcmp(source->valuestring, "search")) media.source = Source::PodcastSearch;
            else if (!std::strcmp(source->valuestring, "hot")) media.source = Source::PodcastHot;
            else if (!std::strcmp(source->valuestring, "recommended")) media.source = Source::PodcastRecommended;
            else return fail("不支持的播客来源");
            if (media.source == Source::PodcastSearch) {
                if (!text_field(args, "query", true, media.name, sizeof(media.name), &error)) return fail(error);
            } else if (query) return fail("只有按名称搜索时需要播客名称");
            media.podcast_latest = cJSON_IsTrue(latest);
        } else if (!std::strcmp(name,"self.audiobook.play")) {
            const auto *source = cJSON_GetObjectItemCaseSensitive(args, "source");
            const auto *query = cJSON_GetObjectItemCaseSensitive(args, "query");
            if (!cJSON_IsString(source)) return fail("请指定有声书书名、继续听书或热门有声书");
            media.app = APP_ID_AUDIOBOOK;
            if (!std::strcmp(source->valuestring, "search")) media.source = Source::AudiobookSearch;
            else if (!std::strcmp(source->valuestring, "resume")) media.source = Source::AudiobookResume;
            else if (!std::strcmp(source->valuestring, "hot")) media.source = Source::AudiobookHot;
            else return fail("不支持的听书来源");
            if (media.source == Source::AudiobookSearch) {
                if (!text_field(args, "query", true, media.name, sizeof(media.name), &error)) return fail(error);
            } else if (query) return fail("只有按书名搜索时需要有声书名称");
        } else if (!std::strcmp(name,"self.qq_music.play")) {
            if (!allowed_fields(args,{"source","query","name","shuffle","stop_after_minutes"}))
                return fail("存在不支持或重复的 QQ 音乐参数");
            media.app=APP_ID_QQ_MUSIC;
            const auto *source=cJSON_GetObjectItemCaseSensitive(args,"source");
            const auto *shuffle=cJSON_GetObjectItemCaseSensitive(args,"shuffle");
            const char *kind=cJSON_GetStringValue(source);
            if (!kind) return fail("请指定搜索歌曲，或播放热歌榜、流行榜、新歌、我喜欢、猜你喜欢、某个歌单");
            if (!std::strcmp(kind,"search")) media.source=Source::Search;
            else if (!std::strcmp(kind,"hot")) media.source=Source::QqHot;
            else if (!std::strcmp(kind,"pop")) media.source=Source::QqPop;
            else if (!std::strcmp(kind,"new")) media.source=Source::QqNewSongs;
            else if (!std::strcmp(kind,"favorites")) media.source=Source::Favorites;
            else if (!std::strcmp(kind,"guess")) media.source=Source::QqGuess;
            else if (!std::strcmp(kind,"playlist")) media.source=Source::Playlist;
            else return fail("不支持的 QQ 音乐来源");
            if (shuffle && !cJSON_IsBool(shuffle)) return fail("随机播放参数必须是 true 或 false");
            media.shuffle=cJSON_IsTrue(shuffle);
            if ((media.source==Source::Search && !text_field(args,"query",true,media.name,sizeof(media.name),&error)) ||
                (media.source==Source::Playlist && !text_field(args,"name",true,media.name,sizeof(media.name),&error)))
                return fail(error);
            if (media.source==Source::Search && has_control_chars(media.name)) return fail("歌名或歌手不能包含控制字符");
        } else {
            media.app=APP_ID_NETEASE;
            const auto *source=cJSON_GetObjectItemCaseSensitive(args,"source");
            const auto *shuffle=cJSON_GetObjectItemCaseSensitive(args,"shuffle");
            const auto *song=cJSON_GetObjectItemCaseSensitive(args,"song_id");
            if (!cJSON_IsString(source)) return fail("请指定搜索歌曲，或播放我喜欢的音乐、每日推荐、某个歌单");
            if (!std::strcmp(source->valuestring,"search")) media.source=Source::Search;
            else if (!std::strcmp(source->valuestring,"favorites")) media.source=Source::Favorites;
            else if (!std::strcmp(source->valuestring,"daily")) media.source=Source::Daily;
            else if (!std::strcmp(source->valuestring,"playlist")) media.source=Source::Playlist;
            else return fail("不支持的音乐来源");
            if (shuffle && !cJSON_IsBool(shuffle)) return fail("随机播放参数必须是 true 或 false");
            media.shuffle=cJSON_IsTrue(shuffle);
            const bool search=media.source==Source::Search;
            if ((search && !text_field(args,"query",true,media.name,sizeof(media.name),&error)) ||
                (media.source==Source::Playlist && !text_field(args,"name",true,media.name,sizeof(media.name),&error)))
                return fail(error);
            if (song) {
                // NetEase ids exceed int; JSON numbers stay exact below 2^53.
                if (!search || !cJSON_IsNumber(song) || song->valuedouble<1 || song->valuedouble>9007199254740991.0 ||
                    song->valuedouble!=static_cast<double>(static_cast<uint64_t>(song->valuedouble)))
                    return fail("song_id 只能配合搜索结果使用，且必须是搜索返回的编号");
                media.song_id=static_cast<uint64_t>(song->valuedouble);
            }
        }
    }
    const Result result=execute(request);
    switch(result.error) {
        case Error::Busy:return fail("设备正在处理其他请求，请稍后再试");
        case Error::Inactive:return fail("小智已退出，未执行设备控制");
        case Error::Storage:return fail("设置保存失败，未应用新值，请稍后重试");
        case Error::Timeout:return fail("执行结果尚未确认，请查询设备状态后再决定是否重试");
        case Error::Invalid:return fail("参数长度或格式不符合要求，请确认后重试");
        case Error::Alarm:return fail("请先处理当前提醒，再打开其他应用");
        case Error::UnknownApp:return fail("该应用不支持此操作");
        case Error::AppDisabled:return fail("应用已禁用。请询问是否重新启用，再尝试打开");
        case Error::AlreadyOpen:return fail("小智已经在运行，无需再次打开");
        case Error::TimerConflict:return fail("番茄钟状态不支持此操作，请先查询状态；已暂停请继续，未开始或已结束请开始。不要自行重置已有计时");
        case Error::TimerInvalid:return fail("无效的番茄钟操作");
        case Error::None:break;
    }
    Json value(cJSON_CreateObject(),cJSON_Delete);
    if (request.action==Action::AppEnabled) {
        cJSON_AddStringToObject(value.get(),"app",app_registry_key(request.app));
        cJSON_AddBoolToObject(value.get(),"enabled",request.enabled);
        cJSON_AddBoolToObject(value.get(),"saved",true);
        return reply(value.get(),false);
    }
    if (request.action==Action::Pomodoro) {
        cJSON_AddBoolToObject(value.get(),"success",true);
        cJSON_AddStringToObject(value.get(),"phase",timer_phases[result.timer.phase]);
        cJSON_AddStringToObject(value.get(),"status",timer_states[result.timer.status]);
        cJSON_AddNumberToObject(value.get(),"remaining_seconds",result.timer.remaining_seconds);
        cJSON_AddNumberToObject(value.get(),"duration_seconds",pomodoro_duration_us(result.timer.phase)/1000000ULL);
        cJSON_AddNumberToObject(value.get(),"completed_focus_sessions",result.timer.completed);
        cJSON_AddBoolToObject(value.get(),"continues_in_background",true);
        cJSON_AddBoolToObject(value.get(),"persisted",false);
        return reply(value.get(),false);
    }
    cJSON_AddNumberToObject(value.get(),"volume_percent",result.volume);
    cJSON_AddNumberToObject(value.get(),"pomodoro_volume_percent",result.pomodoro_volume);
    cJSON_AddNumberToObject(value.get(),"reminder_volume_percent",result.reminder_volume);
    cJSON_AddNumberToObject(value.get(),"brightness_percent",result.brightness);
    if (result.applied_brightness<result.brightness) {
        // Saved as asked, shown dimmer until the battery is charged.
        cJSON_AddNumberToObject(value.get(),"applied_brightness_percent",result.applied_brightness);
        cJSON_AddBoolToObject(value.get(),"limited_by_low_battery",true);
    }
    cJSON_AddStringToObject(value.get(),"current_app",app_registry_key(result.app));
    cJSON_AddStringToObject(value.get(),"default_music",app_registry_key(available_music_app()));
    if (request.action==Action::Open || request.action==Action::Handover) {
        const bool handover=request.action==Action::Handover;
        cJSON_AddBoolToObject(value.get(),"accepted",true);
        cJSON_AddStringToObject(value.get(),"target_app",app_registry_key(handover?request.handover.app:request.app));
        cJSON_AddStringToObject(value.get(),"state","switch_after_tool_response");
        if (handover) {
            // The app resolves the request after login or directory lookup; nothing plays yet.
            cJSON_AddBoolToObject(value.get(),"playback_confirmed",false);
            if (request.handover.shuffle) cJSON_AddBoolToObject(value.get(),"shuffle",true);
            if (request.handover.stop_minutes) cJSON_AddNumberToObject(value.get(),"stop_after_minutes",request.handover.stop_minutes);
        }
    } else if (request.action==Action::Settings) {
        cJSON_AddBoolToObject(value.get(),"saved",true);
        cJSON_AddStringToObject(value.get(),"theme",theme_key(result.theme));
        cJSON_AddStringToObject(value.get(),"theme_name",ui_theme_name(static_cast<ui_theme_t>(result.theme)));
        cJSON_AddNumberToObject(value.get(),"screen_timeout_seconds",result.timeout);
        cJSON_AddBoolToObject(value.get(),"key_sound",result.key_sound);
        if (request.has_theme) xiaozhi::ui_refresh_theme();
    } else if (request.action==Action::Profile) {
        cJSON_AddBoolToObject(value.get(),"saved",true);
        std::unique_ptr<home_profile_t> prof(new (std::nothrow) home_profile_t{});
        if (prof) {
            home_profile_get(prof.get());
            cJSON_AddStringToObject(value.get(),"name",prof->name);
            cJSON_AddStringToObject(value.get(),"signature",prof->signature);
            cJSON_AddStringToObject(value.get(),"city",prof->city);
        }
    } else if (request.action==Action::Status) {
        if (result.battery>=0) cJSON_AddNumberToObject(value.get(),"battery_percent",result.battery);
        cJSON_AddStringToObject(value.get(),"theme",theme_key(result.theme));
        cJSON_AddStringToObject(value.get(),"theme_name",ui_theme_name(static_cast<ui_theme_t>(result.theme)));
        cJSON_AddNumberToObject(value.get(),"screen_timeout_seconds",result.timeout);
        cJSON_AddBoolToObject(value.get(),"key_sound",result.key_sound);
        std::unique_ptr<home_profile_t> prof(new (std::nothrow) home_profile_t{});
        if (prof) {
            home_profile_get(prof.get());
            cJSON *p=cJSON_AddObjectToObject(value.get(),"profile");
            cJSON_AddStringToObject(p,"name",prof->name);
            cJSON_AddStringToObject(p,"signature",prof->signature);
            cJSON_AddStringToObject(p,"city",prof->city);
        }
        home_weather_t w{};
        if (home_weather_get(&w)) {
            cJSON *weather=cJSON_AddObjectToObject(value.get(),"weather");
            cJSON_AddNumberToObject(weather,"temp_c",w.temp_c);
            cJSON_AddStringToObject(weather,"condition",home_weather_code_text(w.code));
            cJSON_AddNumberToObject(weather,"humidity_percent",w.humidity);
            cJSON_AddNumberToObject(weather,"wind_kmh",w.wind_kmh);
            home_air_quality_t aq{};
            if (home_air_quality_get(&aq)) {
                cJSON_AddNumberToObject(weather,"pm25",static_cast<double>(aq.pm25_x10)/10.0);
            }
        } else {
            cJSON_AddBoolToObject(value.get(),"weather_cached",false);
        }
    } else {
        cJSON_AddBoolToObject(value.get(),"saved",true);
        if (request.action==Action::Volume) xiaozhi::ui_set_volume(result.volume);
    }
    return reply(value.get(),false);
}
}
