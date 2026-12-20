#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"

#define AIOS_W 240
#define AIOS_H 320
#define AIOS_STRIP_H 8

esp_err_t display_init(void);
void display_acquire_buffer(void);
esp_err_t display_submit_async(int y0, int height, const void *pixels);
void display_wait_idle(void);
void display_set_backlight(uint8_t percent);
uint8_t display_get_backlight(void);
