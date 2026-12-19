#pragma once
#include <stdbool.h>
#include <stddef.h>

void ds_init(void);
bool ds_has_key(void);
bool ds_set_key(const char *key);
bool ds_chat(const char *user_text, char *reply, size_t reply_cap, char *err, size_t err_cap);
bool ds_history_text(char *out, size_t cap, size_t *out_len);
bool ds_history_pretty(char *out, size_t cap);
void ds_history_clear(void);
bool ds_asr_file(const char *wav_logical, char *text, size_t cap, char *err, size_t err_cap);
bool ds_tts_to_file(const char *text, const char *wav_logical, char *err, size_t err_cap);

/* ---- voice session (implemented in ds_voice.c) ---- */
void ds_voice_init(void);
void ds_voice_seed_last(const char *user, const char *assistant);
typedef enum { DS_VOICE_IDLE = 0, DS_VOICE_RECORDING, DS_VOICE_ASR, DS_VOICE_CHAT, DS_VOICE_TTS, DS_VOICE_ERROR } ds_voice_state_t;
bool ds_voice_start(void);
bool ds_voice_test_start(const char *wav_path);
void ds_voice_toggle(void);
void ds_voice_abort(void);
ds_voice_state_t ds_voice_state(void);
void ds_voice_snapshot(char *status, size_t status_sz, char *user, size_t user_sz, char *reply, size_t reply_sz);
