#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char id[48];
    char name[64];
    char version[24];
    char entry[64];
    char description[160];
    bool center;
} wo_app_t;

bool wo_install(const char *logical_package, char *msg, size_t msgsz);
int wo_scan_installed(wo_app_t *out, int max_apps);
bool wo_is_wo(const char *path);
