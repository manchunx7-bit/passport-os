/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

/* Between the status side (muse_chat.c) and the session task (muse_chat_session.cpp),
 * plus voice note and caption helpers shared with muse_chat_link.c. */

#include <stddef.h>
#include <stdint.h>

#include "muse_chat.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Token saved (the VM ID is optional) or Link paired to a Hatch account. */
bool muse_hatch_configured(void);
/* Session task -> status shown in settings and over BLE. */
void muse_hatch_report(muse_hatch_state_t state, const char *detail);

/* Asks the session task to (re)connect now. */
void muse_hatch_chat_connect(void);
/* Drops the connection and the cached VM credentials (settings changed). */
void muse_hatch_chat_forget(void);

/* A voice note is a POST /chat/stream body: NOTE_HEAD, a base64 WAV, NOTE_TAIL. */
const char *muse_chat_node_id(void);
void muse_chat_picture_received(void);
void muse_chat_request_picture(void);
bool muse_chat_picture_due(void);
#define MUSE_HATCH_NOTE_HEAD \
    "{\"node_id\":\"%s\",\"device\":\"mcu-wearable\",\"message\":\"按语音要求回答。仅当用户要求画图或看图时，在本轮直接调用本机 display.draw_url 显示结果，" \
    "画图时生成竖版、主体大而居中、背景简洁的扁平插画，再按 display.draw_url 说明用 ~/passport/fit2.py 处理。" \
    "先发图再简短回复，图片数据不要写在文字里。\",\"output_modality\":\"text\",\"items\":[{\"type\":\"file\"," \
    "\"mime_type\":\"audio/wav\",\"filename\":\"voice_note.wav\",\"data_base64\":\""
#define MUSE_HATCH_NOTE_TAIL "\"}]}"
#define MUSE_HATCH_WAV_HEADER 44

/* Voice note helpers (muse_chat_text.c). The note's length isn't known until
 * the release, so the WAV header gives the streaming "unknown" size. */
void muse_hatch_wav_header(uint8_t h[MUSE_HATCH_WAV_HEADER], uint32_t rate);
/* Writes 4 characters per 3 bytes of `in`, padded; returns the length. */
size_t muse_hatch_base64(const uint8_t *in, size_t n, char *out);

/* Caption text (muse_chat_text.c): the last line or so of `src`, and the page
 * of wrapped lines holding byte `at` of `text` (false if there's no text). */
void muse_hatch_tail_words(const char *src, char *out, size_t cap);
bool muse_hatch_caption_at(const char *text, size_t at, char *out, size_t cap);
size_t muse_hatch_reply_page(const char *text, size_t at, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
