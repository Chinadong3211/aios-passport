#include "files.h"
#include "esp_vfs_fat.h"
#include "wear_levelling.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <strings.h>

static const char *TAG = "files";
static wl_handle_t s_wl;
static bool s_mounted;

esp_err_t files_init(void)
{
    if (s_mounted) return ESP_OK;
    esp_vfs_fat_mount_config_t cfg = {
        .format_if_mount_failed = true,
        .max_files = 16,
        .allocation_unit_size = CONFIG_WL_SECTOR_SIZE,
        .disk_status_check_enable = false,
        .use_one_fat = false,
    };
    esp_err_t err = esp_vfs_fat_spiflash_mount_rw_wl(AIOS_ROOT, "storage", &cfg, &s_wl);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mount storage failed: %s", esp_err_to_name(err));
        return err;
    }
    s_mounted = true;
    ESP_LOGI(TAG, "storage mounted");
    return ESP_OK;
}

bool files_path(const char *logical, char *out, size_t outsz)
{
    if (!logical || !out || !outsz) return false;
    int n;
    if (logical[0] == '/')
        n = snprintf(out, outsz, "%s%s", AIOS_ROOT, logical);
    else
        n = snprintf(out, outsz, "%s/%s", AIOS_ROOT, logical);
    return n > 0 && (size_t)n < outsz;
}

static bool push_comp(char comps[][AIOS_NAME_LEN], int *depth, const char *s, int len)
{
    if (len <= 0) return true;
    if (len == 1 && s[0] == '.') return true;
    if (len == 2 && s[0] == '.' && s[1] == '.') {
        if (*depth > 0) (*depth)--;
        return true;
    }
    if (len >= AIOS_NAME_LEN) return false;
    if (*depth >= 16) return false;
    memcpy(comps[*depth], s, len);
    comps[*depth][len] = 0;
    (*depth)++;
    return true;
}

bool files_resolve(const char *cwd, const char *input, char *out, size_t outsz)
{
    if (!input || !out || outsz < 2) return false;
    char base[512];
    if (input[0] == '/') {
        base[0] = 0;
    } else {
        if (!cwd || cwd[0] != '/') cwd = "/";
        if (strlen(cwd) + 1 >= sizeof(base)) return false;
        strcpy(base, cwd);
    }
    char combined[512];
    if (base[0]) {
        if (strlen(base) + strlen(input) + 2 >= sizeof(combined)) return false;
        snprintf(combined, sizeof(combined), "%s/%s", base, input);
    } else {
        if (strlen(input) >= sizeof(combined)) return false;
        strcpy(combined, input);
    }
    char comps[20][AIOS_NAME_LEN];
    int depth = 0;
    const char *p = combined;
    while (*p) {
        while (*p == '/') p++;
        const char *q = p;
        while (*q && *q != '/') q++;
        if (!push_comp(comps, &depth, p, (int)(q - p))) return false;
        p = q;
    }
    if (outsz < 2) return false;
    out[0] = '/'; out[1] = 0;
    size_t pos = 1;
    for (int i = 0; i < depth; i++) {
        size_t l = strlen(comps[i]);
        if (pos + l + 2 > outsz) return false;
        if (pos > 1) out[pos++] = '/';
        memcpy(out + pos, comps[i], l);
        pos += l;
        out[pos] = 0;
    }
    return true;
}

bool files_exists(const char *logical)
{
    char p[512]; if (!files_path(logical, p, sizeof(p))) return false;
    struct stat st; return stat(p, &st) == 0;
}
bool files_is_dir(const char *logical)
{
    char p[512]; if (!files_path(logical, p, sizeof(p))) return false;
    struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}
long files_size(const char *logical)
{
    char p[512]; if (!files_path(logical, p, sizeof(p))) return -1;
    struct stat st; if (stat(p, &st) != 0) return -1; return (long)st.st_size;
}

static int cmp_entry(const void *a, const void *b)
{
    const file_entry_t *ea = a, *eb = b;
    if (ea->is_dir != eb->is_dir) return ea->is_dir ? -1 : 1;
    return strcasecmp(ea->name, eb->name);
}

int files_list(const char *logical_dir, file_entry_t *out, int max_entries)
{
    if (!out || max_entries <= 0) return 0;
    char vp[512];
    if (!files_path(logical_dir, vp, sizeof(vp))) return 0;
    DIR *d = opendir(vp);
    if (!d) return -1;
    int n = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && n < max_entries) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (strlen(de->d_name) >= sizeof(out[n].name)) continue;
        struct stat st;
        char full[768];
        snprintf(full, sizeof(full), "%s/%s", vp, de->d_name);
        bool isdir = stat(full, &st) == 0 && S_ISDIR(st.st_mode);
        uint32_t size = (stat(full, &st) == 0) ? (uint32_t)st.st_size : 0;
        snprintf(out[n].name, sizeof(out[n].name), "%s", de->d_name);
        out[n].is_dir = isdir;
        out[n].size = size;
        n++;
    }
    closedir(d);
    qsort(out, n, sizeof(out[0]), cmp_entry);
    return n;
}

bool files_mkdir_p(const char *logical)
{
    char norm[512];
    if (!files_resolve("/", logical, norm, sizeof(norm))) return false;
    if (!strcmp(norm, "/")) return true;
    char vp[512];
    if (!files_path(norm, vp, sizeof(vp))) return false;
    char cur[600];
    snprintf(cur, sizeof(cur), "%s", AIOS_ROOT);
    char tmp[512]; strncpy(tmp, norm, sizeof(tmp)-1); tmp[sizeof(tmp)-1] = 0;
    char *save = NULL;
    for (char *tok = strtok_r(tmp, "/", &save); tok; tok = strtok_r(NULL, "/", &save)) {
        size_t l = strlen(cur);
        if (l + strlen(tok) + 2 >= sizeof(cur)) return false;
        snprintf(cur + l, sizeof(cur) - l, "/%s", tok);
        if (mkdir(cur, 0775) != 0 && errno != EEXIST) return false;
    }
    return true;
}

static bool delete_vfs(const char *vfs)
{
    struct stat st;
    if (stat(vfs, &st) != 0) return false;
    if (!S_ISDIR(st.st_mode)) return unlink(vfs) == 0;
    DIR *d = opendir(vfs);
    if (!d) return false;
    bool ok = true;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        char child[1024];
        if (snprintf(child, sizeof(child), "%s/%s", vfs, de->d_name) >= (int)sizeof(child)) { ok = false; continue; }
        if (!delete_vfs(child)) ok = false;
    }
    closedir(d);
    if (rmdir(vfs) != 0) ok = false;
    return ok;
}

bool files_delete(const char *logical)
{
    char norm[512];
    if (!files_resolve("/", logical, norm, sizeof(norm))) return false;
    if (!strcmp(norm, "/")) return false;  /* never delete the storage root */
    char vp[512];
    if (!files_path(norm, vp, sizeof(vp))) return false;
    return delete_vfs(vp);
}

bool files_rename(const char *logical_from, const char *logical_to)
{
    char a[512], b[512], pa[600], pb[600];
    if (!files_resolve("/", logical_from, a, sizeof(a))) return false;
    if (!files_resolve("/", logical_to, b, sizeof(b))) return false;
    if (!files_path(a, pa, sizeof(pa)) || !files_path(b, pb, sizeof(pb))) return false;
    return rename(pa, pb) == 0;
}

bool files_read_all(const char *logical, char *out, size_t cap, size_t *out_len, size_t max_bytes)
{
    if (out_len) *out_len = 0;
    char vp[512];
    if (!files_path(logical, vp, sizeof(vp)) || !out || cap == 0) return false;
    FILE *f = fopen(vp, "rb");
    if (!f) return false;
    size_t want = max_bytes ? max_bytes : cap - 1;
    if (want > cap - 1) want = cap - 1;
    size_t n = fread(out, 1, want, f);
    fclose(f);
    out[n] = 0;
    if (out_len) *out_len = n;
    return true;
}

bool files_write_all(const char *logical, const void *data, size_t len, bool append)
{
    char vp[512];
    if (!files_path(logical, vp, sizeof(vp))) return false;
    FILE *f = fopen(vp, append ? "ab" : "wb");
    if (!f) return false;
    size_t n = len ? fwrite(data, 1, len, f) : 0;
    int rc = fclose(f);
    return n == len && rc == 0;
}

void files_usage(uint64_t *total, uint64_t *free_bytes)
{
    uint64_t t = 0, f = 0;
    esp_vfs_fat_info(AIOS_ROOT, &t, &f);
    if (total) *total = t;
    if (free_bytes) *free_bytes = f;
}
