#pragma once
#include <stdint.h>
#include <stddef.h>
#define FONT_ASCII_W 8
#define FONT_ASCII_H 12
#define FONT_CJK_W 16
#define FONT_CJK_H 16
extern const uint8_t font_ascii_8x12[95][12];
extern const uint32_t font_cjk_cp[];
extern const uint8_t font_cjk_bits[][32];
extern const int font_cjk_count;
int font_cjk_lookup(uint32_t cp);
