#pragma once
#include "radio_catalog.h"
#include "radio_national.h"

#if defined(PASSPORT_LOCALE_ZH_TW) && PASSPORT_LOCALE_ZH_TW
#define RADIO_LABEL(cn, tw) tw
#else
#define RADIO_LABEL(cn, tw) cn
#endif

namespace radio_library {

enum class Screen { Player, Root, Local, Groups, Featured, Regions, Genres, Results };
enum class Action { Render, Load, Play };
struct View {
    static constexpr std::size_t kRows = 5;
    char title[64];
    const char *hint;
    char counter[24];
    char rows[kRows][sizeof(RadioStation::name)];
    std::size_t focus;
};

inline constexpr const char *kRoot[] = {
    RADIO_LABEL("本地与预置", "本地與預置"), RADIO_LABEL("内置精选", "內建精選"),
    RADIO_LABEL("全国在线", "全國線上"), RADIO_LABEL("按地区找台", "依地區找台"),
    RADIO_LABEL("按类型找台", "依類型找台"),
};
inline constexpr const char *kGroups[] = {
    radio_national::kNews, radio_national::kMusic, radio_national::kTraffic,
    radio_national::kArts, radio_national::kFinance, radio_national::kRegional,
};

struct Menu {
    Screen screen = Screen::Player;
    std::size_t root = 0, option = 0, cursor = 0;
    std::size_t local_count = 0;
    RadioQuery query{};
    RadioQuery last_played{};
    bool loading = false;
    std::unique_ptr<RadioDirectoryPage> result;

    bool visible() const { return screen != Screen::Player; }

    void open(std::size_t locals) {
        local_count = locals;
        screen = Screen::Root;
        cursor = root;
    }

    // The groups use the same flash descriptors as normal tuning.
    std::size_t featured(std::size_t ordinal) const {
        for (std::size_t i = 0; i < radio_national::kCount; ++i)
            if (radio_national::kChannels[i].description == kGroups[option]) {
                if (!ordinal) return i;
                --ordinal;
            }
        return radio_national::kCount;
    }

    std::size_t count() const {
        switch (screen) {
            case Screen::Root: return sizeof(kRoot) / sizeof(kRoot[0]);
            case Screen::Local: return local_count;
            case Screen::Groups: return sizeof(kGroups) / sizeof(kGroups[0]);
            case Screen::Regions: return radio_filter_count(RadioFilter::Region);
            case Screen::Genres: return radio_filter_count(RadioFilter::Genre);
            case Screen::Featured: {
                std::size_t n = 0;
                for (const auto &c : radio_national::kChannels) n += c.description == kGroups[option];
                return n;
            }
            case Screen::Results:
                if (loading) return 1;
                return (result && result->count ? result->count : 1) +
                       (result && result->more ? 1 : 0) + (query.page ? 1 : 0);
            default: return 0;
        }
    }

    void move(int delta) {
        const int n = static_cast<int>(count());
        if (!n || loading) return;
        if (delta > 1 && cursor + delta >= static_cast<std::size_t>(n)) cursor = n - 1;
        else if (delta < -1 && static_cast<int>(cursor) + delta < 0) cursor = 0;
        else cursor = (static_cast<int>(cursor) + n + delta) % n;
    }

    void back() {
        loading = false;
        result.reset();
        if (screen == Screen::Root) screen = Screen::Player;
        else if (screen == Screen::Featured) { screen = Screen::Groups; cursor = option; }
        else if (screen == Screen::Results && query.filter != RadioFilter::All) {
            screen = query.filter == RadioFilter::Region ? Screen::Regions : Screen::Genres;
            cursor = query.option;
        } else {
            screen = Screen::Root;
            cursor = root;
        }
    }

    Action load(RadioQuery next) {
        screen = Screen::Results;
        query = next;
        result.reset();
        loading = true;
        cursor = 0;
        return Action::Load;
    }

    Action browse(RadioFilter filter, std::size_t index) {
        const bool resume = last_played.filter == filter && last_played.option == index;
        return load({filter, index, resume ? last_played.page : 0});
    }

    Action select() {
        if (loading || cursor >= count()) return Action::Render;
        switch (screen) {
            case Screen::Root:
                root = cursor;
                cursor = 0;
                if (root == 2) return browse(RadioFilter::All, 0);
                screen = root == 0 ? Screen::Local : root == 1 ? Screen::Groups :
                         root == 3 ? Screen::Regions : Screen::Genres;
                if ((root == 3 && last_played.filter == RadioFilter::Region) ||
                    (root == 4 && last_played.filter == RadioFilter::Genre))
                    cursor = last_played.option;
                break;
            case Screen::Groups:
                option = cursor;
                cursor = 0;
                screen = Screen::Featured;
                break;
            case Screen::Regions: return browse(RadioFilter::Region, cursor);
            case Screen::Genres: return browse(RadioFilter::Genre, cursor);
            case Screen::Results:
                if (result && cursor < result->count) return Action::Play;
                if (cursor == 0) return load(query); // retry empty/failed page
                if (result && result->more && cursor == (result->count ? result->count : 1)) ++query.page;
                else if (query.page) --query.page;
                return load(query);
            case Screen::Local:
            case Screen::Featured: return Action::Play;
            default: break;
        }
        return Action::Render;
    }

    const char *label(std::size_t index) const {
        switch (screen) {
            case Screen::Root: return kRoot[index];
            case Screen::Groups: return kGroups[index];
            case Screen::Regions: return radio_filter_name(RadioFilter::Region, index);
            case Screen::Genres: return radio_filter_name(RadioFilter::Genre, index);
            case Screen::Featured: return radio_national::kChannels[featured(index)].name;
            case Screen::Results:
                if (loading) return RADIO_LABEL("正在读取目录", "正在讀取目錄");
                if (result && index < result->count) return result->rows[index].name;
                if (!index) return result ? RADIO_LABEL("本页无台 · 重试", "本頁無台 · 重試")
                                          : RADIO_LABEL("加载失败 · 重试", "載入失敗 · 重試");
                if (result && result->more && index == (result->count ? result->count : 1))
                    return RADIO_LABEL("下一页", "下一頁");
                return RADIO_LABEL("上一页", "上一頁");
            default: return "";
        }
    }

    void render(View &view) const {
        const std::size_t n = count();
        if (screen == Screen::Results) {
            std::snprintf(view.title, sizeof(view.title), RADIO_LABEL("%s · 第%u页", "%s · 第%u頁"),
                          radio_filter_name(query.filter, query.option), unsigned(query.page + 1));
        } else {
            const char *name = screen == Screen::Root ? RADIO_LABEL("电台目录", "電台目錄") :
                               screen == Screen::Featured ? kGroups[option] : kRoot[root];
            std::snprintf(view.title, sizeof(view.title), "%s", name);
        }
        if (!loading)
            std::snprintf(view.counter, sizeof(view.counter), "%02u/%02u", unsigned(cursor + 1), unsigned(n));
        const std::size_t first = cursor / View::kRows * View::kRows;
        view.focus = cursor - first;
        for (std::size_t i = first; i < n && i < first + View::kRows; ++i) {
            auto &row = view.rows[i - first];
            if (screen == Screen::Local) {
                const auto station = radio_player_local_station(i);
                std::snprintf(row, sizeof(row), "%s", station.name);
            } else if (screen == Screen::Root && i == 1) {
                std::snprintf(row, sizeof(row), "%s · %u台", kRoot[i], unsigned(radio_national::kCount));
            } else if (screen == Screen::Groups) {
                unsigned stations = 0;
                for (const auto &c : radio_national::kChannels) stations += c.description == kGroups[i];
                const char *name = std::strrchr(kGroups[i], ' ');
                std::snprintf(row, sizeof(row), "%s · %u台", name ? name + 1 : kGroups[i], stations);
            } else std::snprintf(row, sizeof(row), "%s", label(i));
        }
        const bool tune = screen == Screen::Featured || screen == Screen::Local ||
                          (screen == Screen::Results && result && cursor < result->count);
        view.hint = loading ? RADIO_LABEL("正在连接在线电台", "正在連線至線上電台") :
                    screen == Screen::Results && !tune ? RADIO_LABEL("按确定继续", "按確定繼續") :
                    tune ? RADIO_LABEL("上下选择 · 确定收听", "上下選擇 · 確定收聽") :
                           RADIO_LABEL("上下选择 · 确定进入", "上下選擇 · 確定進入");
    }
};
} // namespace radio_library
#undef RADIO_LABEL
