#pragma once

#include "apps/netease/qq_catalog.h"
#include <cstring>

namespace netease {

struct QqCategory {
    const char *label;
    qq_catalog::Kind kind;
};

inline constexpr QqCategory kQqCategories[] = {
    {"热门歌曲", qq_catalog::Kind::Hot}, {"流行榜", qq_catalog::Kind::Pop},
    {"我喜欢", qq_catalog::Kind::Favorites}, {"我的歌单", qq_catalog::Kind::Playlists},
    {"新歌首发", qq_catalog::Kind::NewSongs}, {"精选歌单", qq_catalog::Kind::Featured},
    {"猜你喜欢", qq_catalog::Kind::Guess}
};
inline constexpr unsigned kQqCategoryCount = sizeof(kQqCategories) / sizeof(kQqCategories[0]);
// Lists that need the WeChat login.
inline bool qq_personal(qq_catalog::Kind kind) {
    return kind == qq_catalog::Kind::Favorites || kind == qq_catalog::Kind::Playlists ||
           kind == qq_catalog::Kind::Guess;
}

struct QqRegion { const char *label; const char *id; };
inline constexpr QqRegion kQqRegions[] = {
    {"最新", "5"}, {"内地", "1"}, {"港台", "6"}, {"欧美", "2"}, {"日本", "3"}, {"韩国", "4"}
};
inline constexpr const char *kQqLibraries[] = {"我创建的", "我收藏的"};
enum class QqAction { Stay, Fetch, Play, Login };

// Continuous play: index of a random row whose bit in played is clear, or -1
// when every row has played.
inline int qq_pick_unplayed(unsigned played, unsigned count, unsigned random) {
    unsigned left = 0;
    for (unsigned i = 0; i < count; ++i) left += !(played >> i & 1u);
    if (!left) return -1;
    random %= left;
    for (unsigned i = 0;; ++i)
        if (!(played >> i & 1u) && !random--) return static_cast<int>(i);
}

struct QqMenu {
    qq_catalog::Page rows;
    qq_catalog::Page parent_rows;  // Preserve the exact playlist order, including personalized feeds.
    uint16_t generation;
    uint16_t page;           // Zero for locally rendered home and filter menus.
    uint16_t playlists_page;
    uint16_t prev_page;
    uint8_t category;
    uint8_t selected;
    uint8_t playlist_selected;
    uint8_t prev_selected;
    uint8_t filter;
    bool choosing_filter;
    bool resolving;
    bool confirm_logout;
    bool has_prev_page;
    char playlist_id[33];
    char playlist_title[64];
    char current_track_id[sizeof(qq_catalog::Item::id)];

    qq_catalog::Kind category_kind() const { return kQqCategories[category].kind; }
    bool has_filters() const {
        return category_kind() == qq_catalog::Kind::NewSongs || category_kind() == qq_catalog::Kind::Playlists;
    }
    qq_catalog::Kind kind() const {
        if (playlist_id[0]) return category_kind() == qq_catalog::Kind::Featured
            ? qq_catalog::Kind::PublicPlaylist : qq_catalog::Kind::Playlist;
        if (category_kind() == qq_catalog::Kind::Playlists && filter == 1) return qq_catalog::Kind::Collected;
        return category_kind();
    }
    const char *request_id() const {
        return kind() == qq_catalog::Kind::NewSongs ? kQqRegions[filter].id : playlist_id;
    }
    const char *filter_label(unsigned index) const {
        return category_kind() == qq_catalog::Kind::NewSongs ? kQqRegions[index].label : kQqLibraries[index];
    }
    const char *title() const {
        if (playlist_id[0]) return playlist_title;
        if (page && has_filters()) return filter_label(filter);
        return kQqCategories[category].label;
    }
    bool can_refresh() const { return page && kind() == qq_catalog::Kind::Guess; }
    const char *action_label(unsigned index) const {
        if (can_refresh()) return rows.count ? "换一批" : "暂无推荐 · 换一批";
        return rows.more && index == rows.count ? "下一页" : "上一页";
    }
    unsigned row_count() const {
        if (choosing_filter) return category_kind() == qq_catalog::Kind::NewSongs
            ? sizeof(kQqRegions) / sizeof(*kQqRegions) : sizeof(kQqLibraries) / sizeof(*kQqLibraries);
        if (!page) return kQqCategoryCount + 1;
        if (can_refresh()) return rows.count + 1;
        return rows.count + (page > 1) + rows.more;
    }
    QqAction choose() {
        if (selected >= row_count()) return QqAction::Stay;
        if (!page) {
            has_prev_page = false;
            if (choosing_filter) {
                filter = selected;
                choosing_filter = false;
            } else {
                if (selected == kQqCategoryCount) return QqAction::Login;
                category = selected;
                filter = 0;
                if (has_filters()) {
                    choosing_filter = true;
                    selected = 0;
                    return QqAction::Stay;
                }
            }
            page = 1;
        } else if (selected < rows.count) {
            if (!qq_catalog::lists_playlists(kind())) return QqAction::Play;
            has_prev_page = false;
            playlists_page = page;
            playlist_selected = selected;
            parent_rows = rows;
            const auto &item = rows.items[selected];
            std::memcpy(playlist_id, item.id, sizeof(playlist_id));
            std::memcpy(playlist_title, item.title, sizeof(playlist_title));
            page = 1;
        } else {
            prev_page = page;
            prev_selected = selected;
            has_prev_page = true;
            if (!can_refresh()) {
                if (rows.more && selected == rows.count) ++page;
                else --page;
            }
        }
        selected = 0;
        return QqAction::Fetch;
    }
    void commit_fetch() { has_prev_page = false; }
    bool cancel_fetch() {
        if (has_prev_page) {
            page = prev_page;
            selected = prev_selected;
            has_prev_page = false;
            return true;
        }
        return back();
    }
    bool back() {
        has_prev_page = false;
        if (playlist_id[0]) {
            playlist_id[0] = 0;
            rows = parent_rows;
            page = playlists_page;
            selected = playlist_selected;
            return true;
        }
        if (!page && !choosing_filter) return false;
        choosing_filter = page && has_filters();
        selected = choosing_filter ? filter : category;
        page = 0;
        return true;
    }
};

}  // namespace netease
