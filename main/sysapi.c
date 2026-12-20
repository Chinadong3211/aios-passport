#include "sysapi.h"
#include "config.h"
#include "display.h"
#include "battery.h"
#include "web.h"
#include "files.h"
#include "ui.h"
#include "bsp/bsp_audio.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>

static const int s_autolock_secs[] = { 0, 15, 30, 60, 120, 300 };

int aios_volume_get(void)
{
    int v = cfg_get_u8("volume", 70);
    return v > 100 ? 100 : v;
}

bool aios_volume_set(int percent)
{
    if (percent < 0 || percent > 100) return false;
    cfg_set_u8("volume", (uint8_t)percent);
    bsp_audio_set_volume((uint8_t)percent);
    return true;
}

int aios_brightness_get(void)
{
    int v = cfg_get_u8("brightness", 100);
    return v > 100 ? 100 : v;
}

bool aios_brightness_set(int percent)
{
    /* Keep a lower bound so a script cannot leave the screen permanently dark. */
    if (percent < 5 || percent > 100) return false;
    cfg_set_u8("brightness", (uint8_t)percent);
    display_set_backlight((uint8_t)percent);
    return true;
}

int aios_autolock_get(void)
{
    uint8_t idx = cfg_get_u8("autolock", 3);
    if (idx >= sizeof(s_autolock_secs) / sizeof(s_autolock_secs[0])) idx = 3;
    return s_autolock_secs[idx];
}

bool aios_autolock_set(int seconds)
{
    for (int i = 0; i < (int)(sizeof(s_autolock_secs) / sizeof(s_autolock_secs[0])); i++) {
        if (s_autolock_secs[i] == seconds) {
            cfg_set_u8("autolock", (uint8_t)i);
            return true;
        }
    }
    return false;
}

void aios_sysinfo_get(aios_sysinfo_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->heap_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT);
    out->heap_largest = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    out->render_ms = ui_last_render_ms();
    out->uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
    out->battery_soc = battery_soc();
    out->volume = aios_volume_get();
    out->brightness = aios_brightness_get();
    out->autolock_s = aios_autolock_get();
    bool connected = false;
    int rssi = 0;
    char ip[24] = "";
    net_get_sta(ip, sizeof(ip), &connected, &rssi);
    out->sta_connected = connected;
    out->sta_rssi = rssi;
    snprintf(out->sta_ip, sizeof(out->sta_ip), "%s", ip[0] ? ip : "0.0.0.0");
    cfg_get_str("wifi_ssid", "", out->sta_ssid, sizeof(out->sta_ssid));
    files_usage(&out->storage_total, &out->storage_free);
}
