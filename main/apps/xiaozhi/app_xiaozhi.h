#pragma once

#include "apps/app_base.h"

#ifdef __cplusplus
extern "C" {
#endif

void xiaozhi_app_init(void);
void xiaozhi_app_start(void);
void xiaozhi_app_stop(void);
// Idempotent user request: connect if needed, then listen once hello/audio are
// ready. Only the control task touches the protocol and microphone.
typedef enum {
    XZ_LISTEN_NONE = 0,
    XZ_LISTEN_CONTINUOUS,
    XZ_LISTEN_ONCE,
} xiaozhi_listen_mode_t;
void xiaozhi_app_request_conversation(xiaozhi_listen_mode_t mode);
void xiaozhi_app_request_end_conversation(void);
const char *xiaozhi_app_conversation_status(bool *can_end);
void xiaozhi_app_on_key(uint8_t btn, app_btn_event_t event, uint16_t mv);

extern const passport_app_t g_xiaozhi_app;

#ifdef __cplusplus
}
#endif
