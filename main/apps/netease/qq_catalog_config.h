#pragma once

namespace netease {

void init_qq_catalog_config();

// The music app the user opened most recently (persisted); voice "打开音乐" and
// unnamed music requests follow it. Defaults to NetEase.
bool qq_music_last_used();
// App start of either music app; writes NVS only when the choice changes.
void remember_music_app(bool qq);

}  // namespace netease
