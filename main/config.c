#include "config.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <sys/time.h>
#include <esp_timer.h>
#include "esp_system.h"

static bool s_nvs_ready;
static SemaphoreHandle_t s_log_lock;
static char s_log[1024];
static size_t s_log_len;

void cfg_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    s_nvs_ready = (err == ESP_OK);
    s_log_lock = xSemaphoreCreateMutex();
    setenv("TZ", "CST-8", 1);
    tzset();
    if (!s_nvs_ready) {
        printf("NVS init failed: %d\n", err);
    } else {
        nvs_handle_t h;
        if (nvs_open("aios", NVS_READWRITE, &h) == ESP_OK) nvs_close(h);
    }
}

bool cfg_get_str(const char *key, const char *def, char *out, size_t outsz)
{
    if (!out || outsz == 0) return false;
    if (def) snprintf(out, outsz, "%s", def);
    else out[0] = 0;
    if (!s_nvs_ready) return false;
    nvs_handle_t h;
    if (nvs_open("aios", NVS_READONLY, &h) != ESP_OK) return false;
    size_t len = outsz;
    esp_err_t err = nvs_get_str(h, key, out, &len);
    nvs_close(h);
    if (err != ESP_OK) {
        if (def) snprintf(out, outsz, "%s", def);
        return false;
    }
    return true;
}

void cfg_set_str(const char *key, const char *val)
{
    if (!s_nvs_ready) return;
    nvs_handle_t h;
    if (nvs_open("aios", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, key, val ? val : "");
    nvs_commit(h);
    nvs_close(h);
}

uint8_t cfg_get_u8(const char *key, uint8_t def)
{
    if (!s_nvs_ready) return def;
    nvs_handle_t h;
    if (nvs_open("aios", NVS_READONLY, &h) != ESP_OK) return def;
    uint8_t v = def;
    nvs_get_u8(h, key, &v);
    nvs_close(h);
    return v;
}

void cfg_set_u8(const char *key, uint8_t val)
{
    if (!s_nvs_ready) return;
    nvs_handle_t h;
    if (nvs_open("aios", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, val);
    nvs_commit(h);
    nvs_close(h);
}

void aios_log(const char *fmt, ...)
{
    char line[256];
    int64_t ms = esp_timer_get_time() / 1000;
    int n = snprintf(line, sizeof(line), "[%02d:%02d:%02d] ", (int)((ms / 3600000) % 100), (int)((ms / 60000) % 60), (int)((ms / 1000) % 60));
    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(line + n, sizeof(line) - n, fmt, ap);
    va_end(ap);
    if (m < 0) return;
    n += m;
    if (n > (int)sizeof(line) - 1) n = sizeof(line) - 1;
    if (n < (int)sizeof(line) - 1) line[n++] = '\n';
    xSemaphoreTake(s_log_lock, portMAX_DELAY);
    if (s_log_len + n > sizeof(s_log)) {
        size_t drop = s_log_len + n - sizeof(s_log) + 256;
        if (drop < s_log_len) {
            size_t pos = drop;
            while (pos < s_log_len && s_log[pos] != '\n') pos++;
            if (pos < s_log_len) pos++;
            memmove(s_log, s_log + pos, s_log_len - pos);
            s_log_len -= pos;
        } else {
            s_log_len = 0;
        }
    }
    if (s_log_len + n <= sizeof(s_log)) {
        memcpy(s_log + s_log_len, line, n);
        s_log_len += n;
        s_log[s_log_len] = 0;
    }
    xSemaphoreGive(s_log_lock);
}

const char *log_text(void) { return s_log; }
void log_clear(void) { if (s_log_lock) { xSemaphoreTake(s_log_lock, portMAX_DELAY); s_log_len = 0; s_log[0] = 0; xSemaphoreGive(s_log_lock); } }

bool time_is_set(void) { return time(NULL) > 1700000000; }

void time_set_epoch(time_t t)
{
    if (t < 1700000000) return;
    struct timeval tv = { .tv_sec = t, .tv_usec = 0 };
    settimeofday(&tv, NULL);
}

const char *time_fmt(char *buf, size_t sz, const char *fmt)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(buf, sz, fmt, &tm);
    return buf;
}


static void reboot_timer_cb(void *arg)
{
    (void)arg;
    esp_restart();
}

void sys_reboot_later(int ms)
{
    static esp_timer_handle_t timer;
    if (!timer) {
        const esp_timer_create_args_t args = {
            .callback = reboot_timer_cb,
            .arg = NULL,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "reboot",
        };
        if (esp_timer_create(&args, &timer) != ESP_OK) { esp_restart(); return; }
    }
    esp_timer_stop(timer);
    esp_timer_start_once(timer, (uint64_t)ms * 1000);
}
