#include "deepseek.h"
#include "bsp/bsp_audio.h"
#include "files.h"
#include "config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *TAG = "dsvoice";
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static volatile bool s_stop_req, s_cancel_req, s_running;
static ds_voice_state_t s_state = DS_VOICE_IDLE;
static char s_status[128] = "按 OK 开始说话";
static char s_user[512];
static char s_reply[2048];
static bool s_inject;
static char s_inject_path[64];

static void state_set(ds_voice_state_t st, const char *status)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state = st;
    if (status) snprintf(s_status, sizeof(s_status), "%s", status);
    xSemaphoreGive(s_lock);
}

static void put16(unsigned char *p, unsigned v) { p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; }
static void put32(unsigned char *p, unsigned v) { p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; p[2] = (v >> 16) & 0xff; p[3] = (v >> 24) & 0xff; }
static unsigned get16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned get32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }

static void write_wav_header(FILE *f, uint32_t data_bytes, uint32_t rate)
{
    unsigned char h[44];
    memcpy(h, "RIFF", 4); put32(h + 4, 36 + data_bytes); memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16); put16(h + 20, 1); put16(h + 22, 1); put32(h + 24, rate);
    put32(h + 28, rate * 2); put16(h + 32, 2); put16(h + 34, 16); memcpy(h + 36, "data", 4); put32(h + 40, data_bytes);
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, 44, f);
    fseek(f, 0, SEEK_END);
}

static bool record_wav(const char *logical)
{
    if (bsp_audio_init() != ESP_OK) return false;
    if (bsp_audio_set_format(16000, 16, 1) != ESP_OK) return false;
    char vp[600];
    if (!files_path(logical, vp, sizeof(vp))) return false;
    FILE *f = fopen(vp, "wb");
    if (!f) return false;
    write_wav_header(f, 0, 16000);
    unsigned char buf[1024];
    uint32_t total = 0;
    const uint32_t max_bytes = 16000 * 2 * 10; /* 10 seconds */
    int64_t t0 = esp_timer_get_time();
    bool read_ok = true;
    while (!s_stop_req && !s_cancel_req && total < max_bytes) {
        if (bsp_audio_read(buf, sizeof(buf)) != ESP_OK) { read_ok = false; break; }
        size_t n = sizeof(buf);
        if (total + n > max_bytes) n = max_bytes - total;
        if (n && fwrite(buf, 1, n, f) != n) { read_ok = false; break; }
        total += (uint32_t)n;
    }
    write_wav_header(f, total, 16000);
    fclose(f);
    if (!read_ok || total < 16000) {
        files_delete(logical);
        return false;
    }
    (void)t0;
    return true;
}

/* Parse a PCM WAV header; returns data offset/size/rate/channels/bits. */
static bool parse_wav(const char *vp, long *data_off, long *data_len, uint32_t *rate, uint16_t *ch, uint16_t *bits)
{
    FILE *f = fopen(vp, "rb");
    if (!f) return false;
    unsigned char b[64];
    if (fread(b, 1, 12, f) != 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) { fclose(f); return false; }
    bool got_fmt = false, got_data = false;
    while (!got_data && !feof(f)) {
        if (fread(b, 1, 8, f) != 8) break;
        uint32_t sz = get32(b + 4);
        if (!memcmp(b, "fmt ", 4)) {
            if (sz < 16 || fread(b, 1, 16, f) != 16) break;
            *ch = (uint16_t)get16(b + 2); *rate = get32(b + 4); *bits = (uint16_t)get16(b + 14);
            got_fmt = true;
            if (sz > 16) fseek(f, (long)(sz - 16), SEEK_CUR);
        } else if (!memcmp(b, "data", 4)) {
            *data_off = ftell(f); *data_len = (long)sz; got_data = true;
        } else fseek(f, (long)sz + (sz & 1), SEEK_CUR);
    }
    fclose(f);
    return got_fmt && got_data;
}

static bool play_wav(const char *logical)
{
    char vp[600];
    if (!files_path(logical, vp, sizeof(vp))) return false;
    long off = 0, len = 0; uint32_t rate = 0; uint16_t ch = 0, bits = 0;
    if (!parse_wav(vp, &off, &len, &rate, &ch, &bits) || rate < 8000 || rate > 48000 || ch < 1 || ch > 2 || bits != 16) return false;
    if (bsp_audio_init() != ESP_OK) return false;
    if (bsp_audio_set_format(rate, 16, (uint8_t)ch) != ESP_OK) return false;
    bsp_audio_set_volume(cfg_get_u8("volume", 70));
    FILE *f = fopen(vp, "rb");
    if (!f) return false;
    fseek(f, off, SEEK_SET);
    unsigned char buf[1024];
    long left = len;
    bool ok = true;
    while (left > 0 && !s_cancel_req) {
        size_t want = left > (long)sizeof(buf) ? sizeof(buf) : (size_t)left;
        size_t n = fread(buf, 1, want, f);
        if (!n) break;
        if (bsp_audio_write(buf, n) != ESP_OK) { ok = false; break; }
        left -= (long)n;
    }
    fclose(f);
    return ok;
}

static void voice_task(void *arg)
{
    (void)arg;
    char wav_path[64];
    bool inject = false;
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        inject = s_inject;
        if (inject) snprintf(wav_path, sizeof(wav_path), "%s", s_inject_path);
        s_inject = false;
        xSemaphoreGive(s_lock);
    }
    if (!inject) snprintf(wav_path, sizeof(wav_path), "/system/voice.wav");
    char tts_path[64];
    snprintf(tts_path, sizeof(tts_path), "/system/tts.wav");
    char err[200] = "";
    char asr[512] = "";
    char reply[2048] = "";
    ESP_LOGI(TAG, "stage start inject=%d", inject);

    if (!inject) {
        state_set(DS_VOICE_RECORDING, "正在听... 再按 OK 结束");
        files_mkdir_p("/system");
        if (!record_wav(wav_path)) { state_set(DS_VOICE_ERROR, "录音失败，请检查麦克风"); goto end; }
        bsp_audio_deinit();
        if (s_cancel_req) goto cleanup;
    }
    if (inject) {
        bsp_audio_init();
        bsp_audio_set_format(16000, 16, 1);
    }
    state_set(DS_VOICE_ASR, inject ? "自检：正在识别..." : "正在识别...");
    ESP_LOGI(TAG, "stage asr");
    if (!ds_asr_file(wav_path, asr, sizeof(asr), err, sizeof(err))) {
        char st[160]; snprintf(st, sizeof(st), "识别失败：%.110s", err); state_set(DS_VOICE_ERROR, st); goto cleanup;
    }
    if (!asr[0]) { state_set(DS_VOICE_ERROR, "没有听清，请再说一次"); goto cleanup; }
    if (s_cancel_req) goto cleanup;
    ESP_LOGI(TAG, "stage chat text_len=%u", (unsigned)strlen(asr));
    if (s_lock) { xSemaphoreTake(s_lock, portMAX_DELAY); snprintf(s_user, sizeof(s_user), "%s", asr); snprintf(s_reply, sizeof(s_reply), "%s", ""); s_state = DS_VOICE_CHAT; snprintf(s_status, sizeof(s_status), "正在思考..."); xSemaphoreGive(s_lock); }
    char chat_err[200] = "";
    if (!ds_chat(asr, reply, sizeof(reply), chat_err, sizeof(chat_err))) {
        char st[160]; snprintf(st, sizeof(st), "对话失败：%.110s", chat_err); state_set(DS_VOICE_ERROR, st); goto cleanup;
    }
    if (s_cancel_req) goto cleanup;
    ESP_LOGI(TAG, "stage tts play reply_len=%u", (unsigned)strlen(reply));
    if (s_lock) { xSemaphoreTake(s_lock, portMAX_DELAY); snprintf(s_reply, sizeof(s_reply), "%s", reply); s_state = DS_VOICE_TTS; snprintf(s_status, sizeof(s_status), "正在说话..."); xSemaphoreGive(s_lock); }
    if (ds_tts_to_file(reply, tts_path, err, sizeof(err))) {
        bsp_audio_init();
        play_wav(tts_path);
        bsp_audio_deinit();
        files_delete(tts_path);
    }
    if (s_cancel_req) goto cleanup;
    state_set(DS_VOICE_IDLE, "OK 继续说话，长OK返回");
cleanup:
    if (!inject) files_delete(wav_path);
    if (s_cancel_req) state_set(DS_VOICE_IDLE, "已取消，按 OK 重新说话");
end:
    ESP_LOGI(TAG, "stage end");
    bsp_audio_deinit();
    if (s_lock) { xSemaphoreTake(s_lock, portMAX_DELAY); s_running = false; xSemaphoreGive(s_lock); }
    s_task = NULL;
    vTaskDelete(NULL);
}

void ds_voice_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (s_state == DS_VOICE_IDLE && !s_running) snprintf(s_status, sizeof(s_status), "按 OK 开始说话");
}

void ds_voice_seed_last(const char *user, const char *assistant)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (user) snprintf(s_user, sizeof(s_user), "%s", user);
    if (assistant) snprintf(s_reply, sizeof(s_reply), "%s", assistant);
    xSemaphoreGive(s_lock);
}

bool ds_voice_start(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!ds_has_key()) { state_set(DS_VOICE_ERROR, "请先用手机打开设备网页设置 DeepSeek API Key"); return false; }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_running) { xSemaphoreGive(s_lock); return false; }
    s_stop_req = false; s_cancel_req = false; s_running = true; s_inject = false;
    s_state = DS_VOICE_RECORDING; snprintf(s_status, sizeof(s_status), "正在听... 再按 OK 结束");
    xSemaphoreGive(s_lock);
    if (xTaskCreate(voice_task, "ds_voice", 16384, NULL, 5, &s_task) != pdPASS) {
        xSemaphoreTake(s_lock, portMAX_DELAY); s_running = false; s_state = DS_VOICE_ERROR; snprintf(s_status, sizeof(s_status), "内存不足，语音任务创建失败"); xSemaphoreGive(s_lock);
        return false;
    }
    return true;
}

bool ds_voice_test_start(const char *wav_path)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!ds_has_key()) { state_set(DS_VOICE_ERROR, "请先设置 DeepSeek API Key"); return false; }
    if (!wav_path || !files_exists(wav_path)) { state_set(DS_VOICE_ERROR, "测试音频不存在"); return false; }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_running) { xSemaphoreGive(s_lock); return false; }
    s_stop_req = false; s_cancel_req = false; s_running = true; s_inject = true;
    snprintf(s_inject_path, sizeof(s_inject_path), "%s", wav_path);
    s_state = DS_VOICE_ASR; snprintf(s_status, sizeof(s_status), "自检：正在识别...");
    xSemaphoreGive(s_lock);
    if (xTaskCreate(voice_task, "ds_voice", 16384, NULL, 5, &s_task) != pdPASS) {
        xSemaphoreTake(s_lock, portMAX_DELAY); s_running = false; s_inject = false; s_state = DS_VOICE_ERROR;
        snprintf(s_status, sizeof(s_status), "内存不足，语音任务创建失败"); xSemaphoreGive(s_lock);
        return false;
    }
    return true;
}

void ds_voice_toggle(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    ds_voice_state_t st = s_state;
    xSemaphoreGive(s_lock);
    if (st == DS_VOICE_RECORDING) s_stop_req = true;
    else if (st == DS_VOICE_IDLE || st == DS_VOICE_ERROR) ds_voice_start();
}

void ds_voice_abort(void)
{
    s_stop_req = true;
    s_cancel_req = true;
}

ds_voice_state_t ds_voice_state(void)
{
    if (!s_lock) return s_state;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    ds_voice_state_t st = s_state;
    xSemaphoreGive(s_lock);
    return st;
}

void ds_voice_snapshot(char *status, size_t status_sz, char *user, size_t user_sz, char *reply, size_t reply_sz)
{
    if (status && status_sz) status[0] = 0;
    if (user && user_sz) user[0] = 0;
    if (reply && reply_sz) reply[0] = 0;
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (status && status_sz) snprintf(status, status_sz, "%s", s_status);
    if (user && user_sz) snprintf(user, user_sz, "%s", s_user);
    if (reply && reply_sz) snprintf(reply, reply_sz, "%s", s_reply);
    xSemaphoreGive(s_lock);
}
