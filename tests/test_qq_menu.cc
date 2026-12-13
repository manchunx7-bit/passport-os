#include "apps/netease/qq_menu.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

using netease::qq_pick_unplayed;
using netease::QqAction;
using netease::QqMenu;
using qq_catalog::Kind;

static QqAction select(QqMenu &menu, unsigned row) {
    menu.selected = row;
    return menu.choose();
}

int main() {
    QqMenu menu{};
    assert(menu.row_count() == 8 && !menu.back());
    assert(select(menu, 7) == QqAction::Login && !menu.page && menu.category == 0);
    for (unsigned chart = 0; chart < 3; ++chart) {
        assert(select(menu, chart) == QqAction::Fetch);
        assert(!menu.has_prev_page);
        // Failed initial category fetch falls back to the home category menu.
        assert(menu.cancel_fetch() && !menu.page && menu.selected == chart);
        assert(select(menu, chart) == QqAction::Fetch);
        menu.commit_fetch();
        menu.rows = {};
        menu.rows.count = 10;
        menu.rows.more = true;
        // Failed next-page fetch restores page 1 and the "下一页" selection.
        assert(select(menu, 10) == QqAction::Fetch && menu.page == 2 && menu.has_prev_page);
        assert(menu.cancel_fetch() && menu.page == 1 && menu.selected == 10 && !menu.has_prev_page);
        // Committed next-page fetch followed by failed prev-page fetch restores page 2.
        assert(select(menu, 10) == QqAction::Fetch && menu.page == 2);
        menu.commit_fetch();
        assert(select(menu, 11) == QqAction::Fetch && menu.page == 1 && menu.has_prev_page);
        assert(menu.cancel_fetch() && menu.page == 2 && menu.selected == 11);
        assert(select(menu, 11) == QqAction::Fetch && menu.page == 1);
        menu.commit_fetch();
        assert(select(menu, 1) == QqAction::Play);
        assert(menu.back() && menu.selected == chart && !menu.page);
    }

    assert(select(menu, 4) == QqAction::Stay && menu.row_count() == 6);
    constexpr const char *regions[] = {"5", "1", "6", "2", "3", "4"};
    for (unsigned i = 0; i < 6; ++i) {
        assert(select(menu, i) == QqAction::Fetch);
        assert(menu.kind() == Kind::NewSongs && !std::strcmp(menu.request_id(), regions[i]));
        assert(menu.back() && menu.choosing_filter && menu.selected == i);
    }
    assert(menu.back() && !menu.choosing_filter && menu.selected == 4);

    for (unsigned list = 0; list < 3; ++list) {
        if (list < 2) {
            assert(select(menu, 3) == QqAction::Stay && menu.row_count() == 2);
            assert(select(menu, list) == QqAction::Fetch);
            assert(menu.kind() == (list == 0 ? Kind::Playlists : Kind::Collected));
        } else {
            assert(select(menu, 5) == QqAction::Fetch && menu.kind() == Kind::Featured);
        }
        menu.rows = {};
        menu.rows.count = 2;
        menu.rows.more = true;
        assert(select(menu, 2) == QqAction::Fetch && menu.page == 2);
        std::strcpy(menu.rows.items[1].id, "42");
        std::strcpy(menu.rows.items[1].title, "Parent list");
        assert(select(menu, 1) == QqAction::Fetch);
        assert(!menu.has_prev_page);
        assert(menu.page == 1 && menu.kind() == (list == 2 ? Kind::PublicPlaylist : Kind::Playlist));
        assert(!std::strcmp(menu.request_id(), "42"));
        menu.rows = {};
        assert(!menu.row_count() && select(menu, 0) == QqAction::Stay);
        assert(menu.cancel_fetch() && menu.page == 2 && menu.selected == 1);
        assert(!std::strcmp(menu.rows.items[1].title, "Parent list"));
        assert(menu.back());
        if (list < 2) {
            assert(menu.choosing_filter && menu.selected == list);
            assert(menu.back());
        }
        assert(!menu.page && !menu.choosing_filter);
    }
    assert(select(menu, 6) == QqAction::Fetch && menu.kind() == Kind::Guess);
    menu.commit_fetch();
    menu.rows = {};
    assert(menu.row_count() == 1 && select(menu, 0) == QqAction::Fetch && menu.has_prev_page);
    assert(menu.cancel_fetch() && menu.page == 1 && menu.selected == 0 && !menu.has_prev_page);
    menu.rows.count = 5;
    assert(menu.row_count() == 6 && select(menu, 4) == QqAction::Play);
    assert(select(menu, 5) == QqAction::Fetch && menu.page == 1 && !menu.selected && menu.has_prev_page);
    assert(menu.cancel_fetch() && menu.page == 1 && menu.selected == 5);
    assert(menu.back() && !menu.back());
    // Continuous play visits every row once, in any random order, then reports -1.
    for (unsigned seed : {0u, 7u, 123456789u, 0xffffffffu}) {
        unsigned played = 1u << 3;  // the song the user chose
        for (unsigned n = 1; n < 10; ++n) {
            const int i = qq_pick_unplayed(played, 10, seed * 2654435761u + n);
            assert(i >= 0 && i < 10 && !(played >> i & 1u));
            played |= 1u << i;
        }
        assert(played == 0x3ff && qq_pick_unplayed(played, 10, seed) == -1);
    }
    assert(qq_pick_unplayed(0, 0, 5) == -1 && qq_pick_unplayed(0, 1, 99) == 0);
    std::puts("QQ Music seven categories, regions, playlists, pagination, back, refreshed batches and shuffle: PASS");
}
