#pragma once
#include <stdbool.h>
#include <stdint.h>

void ui_start(void);
bool ui_capture_screen_to_file(const char *logical_path);
void ui_set_wallpaper_external(const char *value);
void ui_open_deepseek_external(void);
uint32_t ui_heartbeat_count(void);
uint32_t ui_last_render_ms(void);
