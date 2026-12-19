#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
void shell_init(void);
SemaphoreHandle_t shell_lock_handle(void);

/* Execute a mini-shell script. Returns captured output in out (NUL-terminated).
 * Only basic Linux-like commands are implemented (see shell.c); paths are rooted
 * at the internal storage, with / as the root. */
bool shell_run(const char *script, char *out, size_t cap, bool *reboot_requested);
bool shell_run_file(const char *logical_path, char *out, size_t cap, bool *reboot_requested);
