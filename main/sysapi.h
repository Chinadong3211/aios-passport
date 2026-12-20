#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Public system API for built-in apps and local scripts (via mini-shell). */
typedef struct {
    uint32_t heap_free;
    uint32_t heap_largest;
    uint32_t render_ms;
    uint32_t uptime_s;
    int battery_soc;
    int volume;
    int brightness;
    int autolock_s;
    bool sta_connected;
    int sta_rssi;
    char sta_ip[24];
    char sta_ssid[33];
    uint64_t storage_total;
    uint64_t storage_free;
} aios_sysinfo_t;

void aios_sysinfo_get(aios_sysinfo_t *out);

int aios_volume_get(void);
bool aios_volume_set(int percent);

int aios_brightness_get(void);
bool aios_brightness_set(int percent);

int aios_autolock_get(void);
bool aios_autolock_set(int seconds);
