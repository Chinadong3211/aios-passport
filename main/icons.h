#pragma once
#include <stdint.h>
#define APP_ICON_COUNT 61
#define APP_ICON_SIZE 32
typedef struct { const char *key; const char *label; } app_icon_meta_t;
extern const uint16_t app_icon_rgb[APP_ICON_COUNT][APP_ICON_SIZE*APP_ICON_SIZE];
extern const uint32_t app_icon_mask[APP_ICON_COUNT][APP_ICON_SIZE];
extern const app_icon_meta_t app_icon_meta[APP_ICON_COUNT];
