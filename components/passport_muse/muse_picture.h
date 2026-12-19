#pragma once
#include <cstddef>
#include "noise_control.h"

namespace muse_picture {
cJSON *command(const char *, cJSON *, const char *, noise_ctrl_session_generation_t);
bool poll();
void reset();
bool interrupted();
}

// Reply for pictures damaged in transit, shared with the Muse app's decoder.
extern const char muse_picture_damaged[];

// Display callbacks implemented by the foreground Muse app.
// Returns nullptr once shown, otherwise a reason for the sender.
const char *muse_show_picture(const uint8_t *, size_t, unsigned, unsigned);
void muse_picture_notice(const char *);
void muse_close_picture();
void muse_clear_pictures();
