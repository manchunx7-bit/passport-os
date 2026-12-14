#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// User data that a reflash must not cost (profile/cards/avatar index, saved
// Wi-Fi, Muse pairing) is mirrored from NVS into the storage partition.
// Writing a full image at 0x0 blanks NVS but leaves storage intact; the next
// boot copies the mirror back. A sentinel key marks an NVS that has already
// been restored or set up, so user deletions are never undone.

// Right after nvs_flash_init(), before anything reads NVS.
void nvs_mirror_boot(void);
// A mirrored key changed (cheap; the file is written later, debounced).
void nvs_mirror_note_change(void);
// Once per second from the system monitor.
void nvs_mirror_tick(void);
// Write the mirror now if its content changed. False on storage/NVS failure.
bool nvs_mirror_snapshot(void);

#ifdef __cplusplus
}
#endif
