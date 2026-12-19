#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

esp_err_t net_start(void);
esp_err_t web_start(void);
void net_get_ap(char *ssid, size_t ssidsz, char *pass, size_t passsz, char *ip, size_t ipsz);
void net_get_sta(char *ip, size_t ipsz, bool *connected, int *rssi);
bool net_scan_json(char *buf, size_t cap);
const char *net_ap_ssid(void);
const char *net_ap_pass(void);
const char *web_admin_pin(void);
typedef struct { char ssid[33]; int rssi; int auth; } net_ap_t;
int net_scan_list(net_ap_t *out, int max);
#define NET_SAVED_MAX 8
int net_saved_count(void);
bool net_saved_get(int index, char *ssid, size_t ssidsz, char *pass, size_t passsz);
bool net_saved_add(const char *ssid, const char *pass);
bool net_saved_connect(int index);
int net_saved_current(void);
