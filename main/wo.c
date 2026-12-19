#include "wo.h"
#include "files.h"
#include "mbedtls/sha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>

#define ZIP_MAX_ENTRIES 128
#define ZIP_MAX_NAME 240

typedef struct {
    char name[ZIP_MAX_NAME];
    uint16_t method;
    uint32_t csize;
    uint32_t usize;
    uint32_t local_off;
    uint16_t flags;
} zip_entry_t;

typedef struct {
    char name[64];
    char id[48];
    char version[24];
    char entry[64];
    char description[160];
    char sha256[65];
    bool marker;
    bool center;
} manifest_t;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

static void set_msg(char *msg, size_t n, const char *s) { if (msg && n) snprintf(msg, n, "%s", s); }

bool wo_is_wo(const char *path)
{
    if (!path) return false;
    size_t l = strlen(path);
    return l > 3 && !strcasecmp(path + l - 3, ".wo");
}

static void trim(char *s)
{
    char *p = s;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t l = strlen(s);
    while (l && (s[l-1] == ' ' || s[l-1] == '\t' || s[l-1] == '\r' || s[l-1] == '\n')) s[--l] = 0;
}

static bool parse_manifest(const char *text, manifest_t *m)
{
    memset(m, 0, sizeof(*m));
    snprintf(m->entry, sizeof(m->entry), "main.sh");
    char buf[4096];
    snprintf(buf, sizeof(buf), "%s", text);
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        trim(line);
        if (!*line) continue;
        if (strstr(line, "AIPASSPORT")) m->marker = true;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = line, *val = eq + 1;
        trim(key); trim(val);
        if (!strcasecmp(key, "name")) snprintf(m->name, sizeof(m->name), "%s", val);
        else if (!strcasecmp(key, "id")) snprintf(m->id, sizeof(m->id), "%s", val);
        else if (!strcasecmp(key, "version")) snprintf(m->version, sizeof(m->version), "%s", val);
        else if (!strcasecmp(key, "entry")) snprintf(m->entry, sizeof(m->entry), "%s", val);
        else if (!strcasecmp(key, "description") || !strcasecmp(key, "desc")) snprintf(m->description, sizeof(m->description), "%s", val);
        else if (!strcasecmp(key, "center") || !strcasecmp(key, "display")) m->center = (!strcasecmp(val, "1") || !strcasecmp(val, "true") || !strcasecmp(val, "center") || !strcasecmp(val, "yes"));
        else if (!strcasecmp(key, "sha256") || !strcasecmp(key, "entry_sha256")) snprintf(m->sha256, sizeof(m->sha256), "%s", val);
    }
    return m->marker;
}

static bool safe_id(const char *id, char *out, size_t outsz)
{
    if (!id || !*id) return false;
    size_t n = 0;
    for (const char *p = id; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (!(isalnum(c) || c == '_' || c == '-')) return false;
        if (n + 1 >= outsz) return false;
        out[n++] = (char)c;
    }
    out[n] = 0;
    return n > 0;
}

static bool split_dir_file(const char *rel, char *dir, size_t dirsz, char *base, size_t basesz)
{
    if (!rel || !*rel || rel[0] == '/' || strstr(rel, "..") || strchr(rel, '\\')) return false;
    const char *slash = strrchr(rel, '/');
    if (slash) {
        size_t dl = (size_t)(slash - rel);
        if (dl + 1 >= dirsz || dl == 0) return false;
        memcpy(dir, rel, dl); dir[dl] = 0;
        snprintf(base, basesz, "%s", slash + 1);
    } else {
        dir[0] = 0;
        snprintf(base, basesz, "%s", rel);
    }
    return base[0] != 0;
}

/* Read ZIP EOCD and central directory entries. Returns opened FILE* or NULL. */
static FILE *zip_open(const char *logical, zip_entry_t **out_entries, int *out_count, char *msg, size_t msgsz)
{
    char vp[600];
    if (!files_path(logical, vp, sizeof(vp))) { set_msg(msg, msgsz, "bad package path"); return NULL; }
    FILE *f = fopen(vp, "rb");
    if (!f) { set_msg(msg, msgsz, "cannot open package"); return NULL; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_msg(msg, msgsz, "seek failed"); return NULL; }
    long fsz = ftell(f);
    if (fsz < 22 || fsz > 1024 * 1024) { fclose(f); set_msg(msg, msgsz, "package too large or invalid"); return NULL; }
    long tail = fsz - 65557; if (tail < 0) tail = 0;
    size_t tail_len = (size_t)(fsz - tail);
    uint8_t *buf = malloc(tail_len);
    if (!buf) { fclose(f); set_msg(msg, msgsz, "out of memory"); return NULL; }
    fseek(f, tail, SEEK_SET);
    if (fread(buf, 1, tail_len, f) != tail_len) { free(buf); fclose(f); set_msg(msg, msgsz, "read failed"); return NULL; }
    long eocd = -1;
    for (long i = (long)tail_len - 22; i >= 0; i--) {
        if (rd32(buf + i) == 0x06054b50) { eocd = i; break; }
    }
    if (eocd < 0) { free(buf); fclose(f); set_msg(msg, msgsz, "not a ZIP file (no EOCD)"); return NULL; }
    uint16_t total = rd16(buf + eocd + 10);
    uint32_t cd_size = rd32(buf + eocd + 12);
    uint32_t cd_off = rd32(buf + eocd + 16);
    free(buf);
    if (total == 0 || total > ZIP_MAX_ENTRIES || cd_size == 0 || cd_size > 512 * 1024 || (long long)cd_off + cd_size > fsz) {
        fclose(f); set_msg(msg, msgsz, "unsupported ZIP directory"); return NULL;
    }
    uint8_t *cd = malloc(cd_size);
    if (!cd) { fclose(f); set_msg(msg, msgsz, "out of memory"); return NULL; }
    fseek(f, (long)cd_off, SEEK_SET);
    if (fread(cd, 1, cd_size, f) != cd_size) { free(cd); fclose(f); set_msg(msg, msgsz, "read central directory failed"); return NULL; }
    zip_entry_t *ents = calloc(total, sizeof(*ents));
    if (!ents) { free(cd); fclose(f); set_msg(msg, msgsz, "out of memory"); return NULL; }
    size_t pos = 0; int n = 0;
    for (int i = 0; i < total; i++) {
        if (pos + 46 > cd_size || rd32(cd + pos) != 0x02014b50) { free(ents); free(cd); fclose(f); set_msg(msg, msgsz, "bad central directory"); return NULL; }
        uint16_t flags = rd16(cd + pos + 8);
        uint16_t method = rd16(cd + pos + 10);
        uint32_t csize = rd32(cd + pos + 20);
        uint32_t usize = rd32(cd + pos + 24);
        uint16_t nlen = rd16(cd + pos + 28);
        uint16_t elen = rd16(cd + pos + 30);
        uint16_t clen = rd16(cd + pos + 32);
        uint32_t loff = rd32(cd + pos + 42);
        if (pos + 46 + nlen + elen + clen > cd_size || nlen == 0 || nlen >= ZIP_MAX_NAME) { free(ents); free(cd); fclose(f); set_msg(msg, msgsz, "bad entry"); return NULL; }
        memcpy(ents[n].name, cd + pos + 46, nlen); ents[n].name[nlen] = 0;
        ents[n].flags = flags; ents[n].method = method; ents[n].csize = csize; ents[n].usize = usize; ents[n].local_off = loff;
        n++;
        pos += 46 + nlen + elen + clen;
    }
    free(cd);
    *out_entries = ents; *out_count = n;
    return f;
}

/* Read one stored entry into a heap buffer (NUL terminated), capped at maxlen. */
static bool zip_read_entry(FILE *f, const zip_entry_t *e, uint8_t **out_data, size_t *out_len, char *msg, size_t msgsz)
{
    if (e->method != 0) { set_msg(msg, msgsz, "compressed ZIP entries are not supported; repack .wo with stored method"); return false; }
    if (e->csize > 512 * 1024 || e->csize != e->usize) { set_msg(msg, msgsz, "entry too large or size mismatch"); return false; }
    fseek(f, (long)e->local_off, SEEK_SET);
    uint8_t lh[30];
    if (fread(lh, 1, 30, f) != 30 || rd32(lh) != 0x04034b50) { set_msg(msg, msgsz, "bad local header"); return false; }
    uint16_t nlen = rd16(lh + 26), elen = rd16(lh + 28);
    long data_off = (long)e->local_off + 30 + nlen + elen;
    uint8_t *data = malloc((size_t)e->csize + 1);
    if (!data) { set_msg(msg, msgsz, "out of memory"); return false; }
    fseek(f, data_off, SEEK_SET);
    if (fread(data, 1, e->csize, f) != e->csize) { free(data); set_msg(msg, msgsz, "read data failed"); return false; }
    data[e->csize] = 0;
    *out_data = data; if (out_len) *out_len = e->csize;
    return true;
}

static bool extract_entry(FILE *f, const zip_entry_t *e, const char *app_id, char *msg, size_t msgsz)
{
    size_t nl = strlen(e->name);
    if (nl == 0) return true;
    char name[ZIP_MAX_NAME];
    snprintf(name, sizeof(name), "%s", e->name);
    if (name[nl - 1] == '/') return true; /* directory entry */
    char dirpart[ZIP_MAX_NAME], base[128];
    if (!split_dir_file(name, dirpart, sizeof(dirpart), base, sizeof(base))) { set_msg(msg, msgsz, "unsafe path in package"); return false; }
    if (!strncmp(name, "__MACOSX/", 9)) return true;
    char logical_dir[256];
    if (dirpart[0]) snprintf(logical_dir, sizeof(logical_dir), "/apps/.tmp_%s/%s", app_id, dirpart);
    else snprintf(logical_dir, sizeof(logical_dir), "/apps/.tmp_%s", app_id);
    if (!files_mkdir_p(logical_dir)) { set_msg(msg, msgsz, "cannot create folder"); return false; }
    char logical[400];
    snprintf(logical, sizeof(logical), "%s/%s", logical_dir, base);
    uint8_t *data = NULL; size_t len = 0;
    if (!zip_read_entry(f, e, &data, &len, msg, msgsz)) return false;
    bool ok = files_write_all(logical, data, len, false);
    free(data);
    if (!ok) { set_msg(msg, msgsz, "cannot write file (storage full?)"); return false; }
    return true;
}

static bool verify_entry_sha256(FILE *f, const zip_entry_t *e, const char *expected, char *msg, size_t msgsz)
{
    if (!expected || !expected[0]) return true;
    if (strlen(expected) != 64) { set_msg(msg, msgsz, "sha256 must be 64 hex characters"); return false; }
    uint8_t *data = NULL; size_t len = 0;
    if (!zip_read_entry(f, e, &data, &len, msg, msgsz)) return false;
    unsigned char digest[32];
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    mbedtls_sha256_update(&ctx, data, len);
    mbedtls_sha256_finish(&ctx, digest);
    mbedtls_sha256_free(&ctx);
    free(data);
    char hex[65];
    for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    if (strcasecmp(hex, expected)) { set_msg(msg, msgsz, "entry sha256 mismatch"); return false; }
    return true;
}

bool wo_install(const char *logical_package, char *msg, size_t msgsz)
{
    if (!wo_is_wo(logical_package)) { set_msg(msg, msgsz, "file name must end with .wo"); return false; }
    zip_entry_t *ents = NULL; int nent = 0;
    FILE *f = zip_open(logical_package, &ents, &nent, msg, msgsz);
    if (!f) return false;
    char emsg[128] = "";
    uint8_t *manifest_raw = NULL; size_t manifest_len = 0;
    const zip_entry_t *mentry = NULL, *entry_ent = NULL;
    manifest_t man;
    bool ok = false;

    for (int i = 0; i < nent; i++) {
        if (!strcasecmp(ents[i].name, "olp.sc")) {
            mentry = &ents[i];
            if (!zip_read_entry(f, mentry, &manifest_raw, &manifest_len, emsg, sizeof(emsg))) goto done;
            break;
        }
    }
    if (!mentry) { set_msg(msg, msgsz, "olp.sc missing: install refused"); goto done; }
    if (!parse_manifest((const char *)manifest_raw, &man)) {
        set_msg(msg, msgsz, "olp.sc does not declare AIPASSPORT: install refused");
        goto done;
    }
    char id[48];
    if (man.id[0]) {
        if (!safe_id(man.id, id, sizeof(id))) snprintf(id, sizeof(id), "app");
    } else {
        snprintf(id, sizeof(id), "app");
    }
    if (!man.id[0] || !safe_id(man.id, id, sizeof(id))) {
        /* derive from package file name */
        const char *bn = strrchr(logical_package, '/'); bn = bn ? bn + 1 : logical_package;
        char tmp[64]; snprintf(tmp, sizeof(tmp), "%s", bn);
        char *dot = strrchr(tmp, '.'); if (dot) *dot = 0;
        if (!safe_id(tmp, id, sizeof(id))) snprintf(id, sizeof(id), "app");
    }
    if (!man.name[0]) snprintf(man.name, sizeof(man.name), "%s", id);
    if (!man.entry[0]) snprintf(man.entry, sizeof(man.entry), "main.sh");
    for (int i = 0; i < nent; i++) {
        if (!strcasecmp(ents[i].name, man.entry)) { entry_ent = &ents[i]; break; }
    }
    if (!entry_ent) {
        set_msg(msg, msgsz, "entry script from olp.sc not found in package");
        goto done;
    }
    if (!verify_entry_sha256(f, entry_ent, man.sha256, emsg, sizeof(emsg))) {
        set_msg(msg, msgsz, emsg[0] ? emsg : "entry sha256 mismatch");
        goto done;
    }
    /* refuse compressed entries up front */
    for (int i = 0; i < nent; i++) {
        if (ents[i].method != 0) {
            set_msg(msg, msgsz, "compressed ZIP entries are not supported; repack .wo with ZIP_STORED");
            goto done;
        }
    }
    for (int i = 0; i < nent; i++) {
        if (ents[i].usize > 1024 * 1024) { set_msg(msg, msgsz, "package too large"); goto done; }
    }
    files_mkdir_p("/apps");
    char tempdir[128], target[128];
    snprintf(tempdir, sizeof(tempdir), "/apps/.tmp_%s", id);
    snprintf(target, sizeof(target), "/apps/%s", id);
    if (files_exists(tempdir)) files_delete(tempdir);
    if (files_exists(tempdir)) { set_msg(msg, msgsz, "cannot clean old temp folder"); goto done; }
    if (!files_mkdir_p(tempdir)) { set_msg(msg, msgsz, "cannot create app folder"); goto done; }
    for (int i = 0; i < nent; i++) {
        if (!extract_entry(f, &ents[i], id, emsg, sizeof(emsg))) {
            set_msg(msg, msgsz, emsg);
            files_delete(tempdir);
            goto done;
        }
    }
    char temp_entry[400], temp_manifest[400];
    snprintf(temp_entry, sizeof(temp_entry), "%s/%s", tempdir, man.entry);
    if (!files_exists(temp_entry)) { set_msg(msg, msgsz, "entry script missing after extract"); files_delete(tempdir); goto done; }
    snprintf(temp_manifest, sizeof(temp_manifest), "%s/olp.sc", tempdir);
    if (!files_exists(temp_manifest)) { set_msg(msg, msgsz, "olp.sc missing after extract"); files_delete(tempdir); goto done; }
    if (files_exists(target)) files_delete(target);
    if (!files_rename(tempdir, target)) { set_msg(msg, msgsz, "cannot finalize app folder"); files_delete(tempdir); goto done; }
    snprintf(msg, msgsz, "Installed %.32s v%.16s -> /apps/%s", man.name, man.version[0] ? man.version : "?", id);
    ok = true;
done:
    free(manifest_raw);
    free(ents);
    fclose(f);
    return ok;
}

int wo_scan_installed(wo_app_t *out, int max_apps)
{
    if (!out || max_apps <= 0) return 0;
    file_entry_t *ents = malloc(sizeof(file_entry_t) * AIOS_MAX_FILES);
    if (!ents) return 0;
    int n = files_list("/apps", ents, AIOS_MAX_FILES);
    int count = 0;
    for (int i = 0; i < n && count < max_apps; i++) {
        if (!ents[i].is_dir || ents[i].name[0] == '.') continue;
        char lp[400], raw[4096];
        snprintf(lp, sizeof(lp), "/apps/%s/olp.sc", ents[i].name);
        size_t len = 0;
        if (!files_read_all(lp, raw, sizeof(raw), &len, sizeof(raw) - 1)) continue;
        manifest_t m;
        if (!parse_manifest(raw, &m)) continue;
        wo_app_t *a = &out[count++];
        memset(a, 0, sizeof(*a));
        snprintf(a->id, sizeof(a->id), "%s", ents[i].name);
        snprintf(a->name, sizeof(a->name), "%s", m.name[0] ? m.name : ents[i].name);
        snprintf(a->version, sizeof(a->version), "%s", m.version);
        snprintf(a->entry, sizeof(a->entry), "%s", m.entry);
        snprintf(a->description, sizeof(a->description), "%s", m.description);
        a->center = m.center;
    }
    free(ents);
    return count;
}
