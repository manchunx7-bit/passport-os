#pragma once

namespace netease {

class Lyrics;

// All widgets are created once; a timer renders the shared model.
void ui_create(const Lyrics *lyrics, bool qq);
void ui_destroy();
void ui_confirm_press();
void ui_request_refresh();
// Minimal screen when the app cannot start (workspace busy, no memory).
void ui_show_unavailable(const char *text);

}  // namespace netease
