#pragma once
#include <stdbool.h>

void ui_start(void);
bool ui_capture_screen_to_file(const char *logical_path);
void ui_set_wallpaper_external(const char *value);
void ui_open_deepseek_external(void);
