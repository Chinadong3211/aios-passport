#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"

#define AIOS_MAX_FILES 128
#define AIOS_NAME_LEN 128

typedef struct {
    char name[AIOS_NAME_LEN];
    bool is_dir;
    uint32_t size;
} file_entry_t;

#define AIOS_ROOT "/storage"

esp_err_t files_init(void);
bool files_resolve(const char *cwd, const char *input, char *out, size_t outsz);
bool files_path(const char *logical, char *out, size_t outsz);
bool files_exists(const char *logical);
bool files_is_dir(const char *logical);
long files_size(const char *logical);
int files_list(const char *logical_dir, file_entry_t *out, int max_entries);
bool files_mkdir_p(const char *logical);
bool files_delete(const char *logical);
bool files_rename(const char *logical_from, const char *logical_to);
bool files_read_all(const char *logical, char *out, size_t cap, size_t *out_len, size_t max_bytes);
bool files_write_all(const char *logical, const void *data, size_t len, bool append);
void files_usage(uint64_t *total, uint64_t *free_bytes);
