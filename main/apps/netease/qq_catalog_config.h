#pragma once

namespace netease {

struct QqCatalogEndpoint {
    char host[16];
    char token[33];
};

void init_qq_catalog_config();
bool qq_catalog_enabled();
bool qq_catalog_endpoint(QqCatalogEndpoint &out, unsigned &version);
// Called by the paired companion RPC task. A null endpoint selects NetEase.
bool save_qq_catalog(const QqCatalogEndpoint *endpoint, int slot, unsigned version = 1);
void forget_qq_catalog(int slot);

// The music app the user opened most recently (persisted); voice "打开音乐" and
// unnamed music requests follow it. Defaults to NetEase.
bool qq_music_last_used();
// App start of either music app; writes NVS only when the choice changes.
void remember_music_app(bool qq);

}  // namespace netease
