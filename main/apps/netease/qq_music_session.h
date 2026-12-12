#pragma once

namespace netease {

// Call at device startup before app selection or receiving RPC requests.
void init_qq_session();
// Stage an in-memory QQ Music selection for the next music app start.
// Both operations are safe on the paired RPC task. The launcher owns opening
// or restarting APP_ID_QQ_MUSIC after a successful change.
bool request_qq_track(const char *media_url, const char *title, const char *artist, int duration_sec);
void clear_qq_track();

}  // namespace netease
