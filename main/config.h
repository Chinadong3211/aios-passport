#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>

void cfg_init(void);
bool cfg_get_str(const char *key, const char *def, char *out, size_t outsz);
void cfg_set_str(const char *key, const char *val);
uint8_t cfg_get_u8(const char *key, uint8_t def);
void cfg_set_u8(const char *key, uint8_t val);

void aios_log(const char *fmt, ...);
const char *log_text(void);
void log_clear(void);

bool time_is_set(void);
void time_set_epoch(time_t t);
const char *time_fmt(char *buf, size_t sz, const char *fmt);
void sys_reboot_later(int ms);
