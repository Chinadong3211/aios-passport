#include "shell.h"
#include "files.h"
#include "config.h"
#include "wo.h"
#include "sysapi.h"
#include "web.h"
#include "battery.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include "freertos/semphr.h"
#include <ctype.h>

#define SHELL_MAX_ARGS 16
#define SHELL_ARG_LEN 256
#define SHELL_MAX_VARS 16

typedef struct {
    char name[24];
    char val[96];
} shell_var_t;

typedef struct {
    char cwd[512];
    shell_var_t vars[SHELL_MAX_VARS];
    int nvars;
    int depth;
    /* Argument scratch lives on the heap with the Shell, not on the UI task stack. */
    char args[SHELL_MAX_ARGS][SHELL_ARG_LEN];
    char *argv[SHELL_MAX_ARGS];
} Shell;

typedef struct {
    char *buf;
    size_t cap, len;
    FILE *fp;
    bool truncated;
} Out;

static SemaphoreHandle_t s_shell_lock;

void shell_init(void) { if (!s_shell_lock) s_shell_lock = xSemaphoreCreateMutex(); }
SemaphoreHandle_t shell_lock_handle(void) { return s_shell_lock; }

static void out_write(Out *o, const char *data, size_t n)
{
    if (!o || !n) return;
    if (o->fp) { fwrite(data, 1, n, o->fp); return; }
    if (!o->buf || o->cap == 0) return;
    size_t room = (o->len + 1 < o->cap) ? (o->cap - 1 - o->len) : 0;
    if (n > room) { n = room; o->truncated = true; }
    if (n) { memcpy(o->buf + o->len, data, n); o->len += n; o->buf[o->len] = 0; }
}
static void out_str(Out *o, const char *s) { out_write(o, s, strlen(s)); }
static void out_nl(Out *o) { out_write(o, "\n", 1); }
static void out_printf(Out *o, const char *fmt, ...)
{
    char tmp[384];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof(tmp)) n = sizeof(tmp) - 1;
    out_write(o, tmp, (size_t)n);
}

static const char *shell_getvar(Shell *sh, const char *name)
{
    if (!strcmp(name, "PWD")) return sh->cwd;
    if (!strcmp(name, "HOME")) return "/";
    for (int i = 0; i < sh->nvars; i++) if (!strcmp(sh->vars[i].name, name)) return sh->vars[i].val;
    return NULL;
}
static void shell_setvar(Shell *sh, const char *name, const char *val)
{
    if (!name[0] || strlen(name) >= sizeof(sh->vars[0].name)) return;
    for (int i = 0; i < sh->nvars; i++) {
        if (!strcmp(sh->vars[i].name, name)) { snprintf(sh->vars[i].val, sizeof(sh->vars[i].val), "%s", val); return; }
    }
    if (sh->nvars < SHELL_MAX_VARS) {
        snprintf(sh->vars[sh->nvars].name, sizeof(sh->vars[0].name), "%s", name);
        snprintf(sh->vars[sh->nvars].val, sizeof(sh->vars[0].val), "%s", val);
        sh->nvars++;
    }
}

static void expand_vars(Shell *sh, const char *in, char *out, size_t outsz)
{
    size_t o = 0;
    while (*in && o + 1 < outsz) {
        if (*in == '$' && (isalpha((unsigned char)in[1]) || in[1] == '_')) {
            char name[32]; int ni = 0; in++;
            while ((isalpha((unsigned char)*in) || isdigit((unsigned char)*in) || *in == '_') && ni < 31) name[ni++] = *in++;
            name[ni] = 0;
            const char *v = shell_getvar(sh, name);
            if (v) while (*v && o + 1 < outsz) out[o++] = *v++;
        } else {
            out[o++] = *in++;
        }
    }
    out[o] = 0;
}

/* Split a command line into argv, handling single/double quotes and backslashes. */
static int tokenize(char *s, char *argv[], int max_args)
{
    int n = 0;
    char *p = s;
    while (*p && n < max_args) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *start = p, *w = p;
        char quote = 0;
        bool had = false;
        while (*p) {
            char c = *p;
            if (quote) {
                if (c == quote) { quote = 0; p++; continue; }
                if (c == '\\' && quote == '"' && p[1]) { p++; *w++ = *p++; had = true; continue; }
                *w++ = c; p++; had = true;
            } else {
                if (c == '\'' || c == '"') { quote = c; p++; had = true; continue; }
                if (c == '\\' && p[1]) { p++; *w++ = *p++; had = true; continue; }
                if (c == ' ' || c == '\t') break;
                *w++ = c; p++; had = true;
            }
        }
        if (*p) p++;
        *w = 0;
        if (had || w != start) argv[n++] = start;
    }
    return n;
}

/* Find an unquoted redirection operator. Truncates the command part in place. */
static bool split_redirection(char *line, char *target, size_t target_sz, bool *append)
{
    char quote = 0;
    for (char *p = line; *p; p++) {
        if (quote) {
            if (*p == '\\' && quote == '"' && p[1]) { p++; continue; }
            if (*p == quote) quote = 0;
            continue;
        }
        if (*p == '\'' || *p == '"') { quote = *p; continue; }
        if (*p == '\\' && p[1]) { p++; continue; }
        if (*p == '>') {
            *append = (p[1] == '>');
            char *op = p;
            char *t = p + (*append ? 2 : 1);
            *op = 0;
            char *end = line + strlen(line);
            while (end > line && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
            while (*t == ' ' || *t == '\t') t++;
            char *te = t + strlen(t);
            while (te > t && (te[-1] == ' ' || te[-1] == '\t' || te[-1] == '\r')) *--te = 0;
            if (*t == '"' || *t == '\'') {
                char q = *t++;
                char *w = t;
                while (*t && *t != q) *w++ = *t++;
                *w = 0;
            }
            snprintf(target, target_sz, "%s", t);
            return true;
        }
    }
    return false;
}

static bool resolve_arg(Shell *sh, const char *arg, char *out, size_t outsz)
{
    return files_resolve(sh->cwd, arg, out, outsz);
}

static bool copy_vfs(const char *src, const char *dst)
{
    struct stat st;
    if (stat(src, &st) != 0) return false;
    if (!S_ISDIR(st.st_mode)) {
        FILE *in = fopen(src, "rb");
        if (!in) return false;
        FILE *out = fopen(dst, "wb");
        if (!out) { fclose(in); return false; }
        char buf[1024]; size_t n; bool ok = true;
        while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
            if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
        }
        fclose(in);
        if (fclose(out) != 0) ok = false;
        return ok;
    }
    if (mkdir(dst, 0775) != 0 && errno != EEXIST) return false;
    DIR *d = opendir(src);
    if (!d) return false;
    struct dirent *de; bool ok = true;
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        char a[1024], b[1024];
        if (snprintf(a, sizeof(a), "%s/%s", src, de->d_name) >= (int)sizeof(a) ||
            snprintf(b, sizeof(b), "%s/%s", dst, de->d_name) >= (int)sizeof(b)) { ok = false; continue; }
        if (!copy_vfs(a, b)) ok = false;
    }
    closedir(d);
    return ok;
}

static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static bool shell_run_buffer(Shell *sh, const char *script, Out *out, bool *reboot);

static bool command_sh(Shell *sh, int argc, char **argv, Out *out, bool *reboot)
{
    if (argc < 2) { out_str(out, "sh: missing script\n"); return false; }
    char logical[512];
    if (!resolve_arg(sh, argv[1], logical, sizeof(logical))) { out_printf(out, "sh: bad path %s\n", argv[1]); return false; }
    if (sh->depth >= 4) { out_str(out, "sh: nesting too deep\n"); return false; }
    char *buf = malloc(65536);
    if (!buf) { out_str(out, "sh: out of memory\n"); return false; }
    size_t len = 0;
    if (!files_read_all(logical, buf, 65535, &len, 65535)) {
        out_printf(out, "sh: %s: cannot read\n", logical);
        free(buf); return false;
    }
    if (len == 65535) out_str(out, "sh: script truncated\n");
    char saved[512]; snprintf(saved, sizeof(saved), "%s", sh->cwd);
    sh->depth++;
    bool ok = shell_run_buffer(sh, buf, out, reboot);
    sh->depth--;
    snprintf(sh->cwd, sizeof(sh->cwd), "%s", saved);
    free(buf);
    return ok;
}

static void command_help(Out *out)
{
    out_str(out,
        "AIOS mini shell commands:\n"
        "  echo [-n] text       ls [-l] [path]     cd [path]         pwd\n"
        "  cat file...          head/tail [-n N] f  wc file\n"
        "  rm [-rf] path...     mkdir path...      rmdir path        touch path\n"
        "  cp [-r] src dst      mv src dst\n"
        "  df                   free               uptime            date\n"
        "  uname                whoami             id                sleep N\n"
        "  sh file              export K=V         install file.wo   reboot\n"
        "  sysinfo | sys        batt | battery     wifi | ip         log | dmesg\n"
        "  volume [0-100]       bright [5-100]     autolock [0|15|30|60|120|300]\n"
        "  cfg get <key>        cfg set <key> <v>  settime <unix>\n"
        "  clear                help\n");
}

static bool parse_int_arg(const char *s, int *out)
{
    if (!s || !*s || !out) return false;
    char *end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno || end == s || *end || v < -2147483647L || v > 2147483647L) return false;
    *out = (int)v;
    return true;
}

static bool exec_one(Shell *sh, char *cmd, Out *console, bool *reboot)
{
    char target[256] = "", cmdpart[1024];
    bool append = false;
    Out rout = {0};
    Out *out = console;

    bool has_redir = split_redirection(cmd, target, sizeof(target), &append);
    if (has_redir) {
        snprintf(cmdpart, sizeof(cmdpart), "%s", cmd);
        char logical[512];
        if (!files_resolve(sh->cwd, target, logical, sizeof(logical))) {
            out_printf(console, "sh: bad redirect path %s\n", target); return false;
        }
        char vp[600];
        if (!files_path(logical, vp, sizeof(vp))) { out_printf(console, "sh: bad path\n"); return false; }
        fflush(stdout);
        rout.fp = fopen(vp, append ? "ab" : "wb");
        if (!rout.fp) { out_printf(console, "sh: cannot write %s: %s\n", target, strerror(errno)); return false; }
        out = &rout;
    } else {
        snprintf(cmdpart, sizeof(cmdpart), "%s", cmd);
    }

    char *toks[SHELL_MAX_ARGS];
    int argc = tokenize(cmdpart, toks, SHELL_MAX_ARGS);
    if (argc == 0) { if (rout.fp) fclose(rout.fp); return true; }

    char (*av_storage)[SHELL_ARG_LEN] = sh->args;
    char **argv = sh->argv;
    for (int i = 0; i < argc; i++) {
        expand_vars(sh, toks[i], av_storage[i], sizeof(av_storage[i]));
        argv[i] = av_storage[i];
    }

    const char *c = argv[0];
    bool ok = true;
    if (!strcmp(c, "echo")) {
        int i = 1; bool nl = true;
        if (i < argc && !strcmp(argv[i], "-n")) { nl = false; i++; }
        for (; i < argc; i++) { if (i > (argv[0][0] ? 1 : 1)) {} if (i > (nl ? 1 : 2)) out_str(out, " "); out_str(out, argv[i]); }
        if (nl) out_nl(out);
    } else if (!strcmp(c, "pwd")) {
        out_str(out, sh->cwd); out_nl(out);
    } else if (!strcmp(c, "cd")) {
        char logical[512];
        const char *arg = argc > 1 ? argv[1] : "/";
        if (!resolve_arg(sh, arg, logical, sizeof(logical)) || !files_is_dir(logical)) {
            out_printf(out, "cd: %s: no such directory\n", arg); ok = false;
        } else {
            snprintf(sh->cwd, sizeof(sh->cwd), "%s", logical);
        }
    } else if (!strcmp(c, "ls")) {
        bool longf = false; int argi = 1;
        if (argi < argc && !strcmp(argv[argi], "-l")) { longf = true; argi++; }
        char logical[512];
        const char *arg = argi < argc ? argv[argi] : sh->cwd;
        if (!resolve_arg(sh, arg, logical, sizeof(logical))) { out_printf(out, "ls: bad path %s\n", arg); ok = false; }
        else if (files_is_dir(logical)) {
            file_entry_t *ents = malloc(sizeof(file_entry_t) * AIOS_MAX_FILES);
            if (!ents) { out_str(out, "ls: out of memory\n"); ok = false; }
            else {
                int n = files_list(logical, ents, AIOS_MAX_FILES);
                for (int i = 0; i < n; i++) {
                    if (longf) out_printf(out, "%s %8u %s\n", ents[i].is_dir ? "d" : "-", (unsigned)ents[i].size, ents[i].name);
                    else out_printf(out, "%s%s\n", ents[i].name, ents[i].is_dir ? "/" : "");
                }
                free(ents);
            }
        } else {
            long sz = files_size(logical);
            if (longf) out_printf(out, "- %8ld %s\n", sz, base_name(logical));
            else { out_str(out, base_name(logical)); out_nl(out); }
        }
    } else if (!strcmp(c, "cat")) {
        for (int i = 1; i < argc; i++) {
            char logical[512], vp[600];
            if (!resolve_arg(sh, argv[i], logical, sizeof(logical)) || !files_path(logical, vp, sizeof(vp))) { out_printf(out, "cat: %s: bad path\n", argv[i]); ok = false; continue; }
            FILE *f = fopen(vp, "rb");
            if (!f) { out_printf(out, "cat: %s: %s\n", argv[i], strerror(errno)); ok = false; continue; }
            char buf[512]; size_t n;
            while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
                out_write(out, buf, n);
                if (out->truncated) break;
            }
            fclose(f);
        }
    } else if (!strcmp(c, "rm")) {
        bool rec = false, force = false; int i = 1;
        for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
            for (char *p = argv[i] + 1; *p; p++) { if (*p == 'r' || *p == 'R') rec = true; if (*p == 'f') force = true; }
        }
        if (i >= argc) { out_str(out, "rm: missing operand\n"); ok = false; }
        for (; i < argc; i++) {
            char logical[512];
            if (!resolve_arg(sh, argv[i], logical, sizeof(logical)) || !strcmp(logical, "/")) { out_printf(out, "rm: refusing %s\n", argv[i]); ok = false; continue; }
            if (!files_exists(logical)) { if (!force) { out_printf(out, "rm: %s: not found\n", argv[i]); ok = false; } continue; }
            if (files_is_dir(logical) && !rec) { out_printf(out, "rm: %s: is a directory (use -r)\n", argv[i]); ok = false; continue; }
            if (!files_delete(logical)) { out_printf(out, "rm: %s: delete failed\n", argv[i]); ok = false; }
        }
    } else if (!strcmp(c, "mkdir")) {
        int i = 1; if (i < argc && !strcmp(argv[i], "-p")) i++;
        if (i >= argc) { out_str(out, "mkdir: missing operand\n"); ok = false; }
        for (; i < argc; i++) {
            char logical[512];
            if (!resolve_arg(sh, argv[i], logical, sizeof(logical)) || !files_mkdir_p(logical)) { out_printf(out, "mkdir: %s: failed\n", argv[i]); ok = false; }
        }
    } else if (!strcmp(c, "rmdir")) {
        for (int i = 1; i < argc; i++) {
            char logical[512], vp[600];
            if (!resolve_arg(sh, argv[i], logical, sizeof(logical)) || !files_path(logical, vp, sizeof(vp)) || rmdir(vp) != 0) { out_printf(out, "rmdir: %s: failed\n", argv[i]); ok = false; }
        }
    } else if (!strcmp(c, "touch")) {
        for (int i = 1; i < argc; i++) {
            char logical[512];
            if (!resolve_arg(sh, argv[i], logical, sizeof(logical)) || !files_write_all(logical, "", 0, true)) { out_printf(out, "touch: %s: failed\n", argv[i]); ok = false; }
        }
    } else if (!strcmp(c, "cp") || !strcmp(c, "mv")) {
        int i = 1; if (!strcmp(c, "cp") && i < argc && !strcmp(argv[i], "-r")) i++;
        if (argc - i != 2) { out_printf(out, "%s: need source and destination\n", c); ok = false; }
        else {
            char sl[512], dl[512], sv[600], dv[600];
            if (!resolve_arg(sh, argv[i], sl, sizeof(sl)) || !resolve_arg(sh, argv[i+1], dl, sizeof(dl)) ||
                !files_path(sl, sv, sizeof(sv)) || !files_path(dl, dv, sizeof(dv))) { out_printf(out, "%s: bad path\n", c); ok = false; }
            else {
                if (files_is_dir(dl)) {
                    char tmp[512];
                    int tn = snprintf(tmp, sizeof(tmp), "%s/%s", dl, base_name(sl));
                    if (tn < 0 || (size_t)tn >= sizeof(tmp)) { out_str(out, "path too long\n"); ok = false; }
                    else {
                        snprintf(dl, sizeof(dl), "%s", tmp);
                        if (!files_path(dl, dv, sizeof(dv))) { out_str(out, "path too long\n"); ok = false; }
                    }
                }
                if (!strcmp(c, "cp")) ok = copy_vfs(sv, dv);
                else ok = (rename(sv, dv) == 0);
                if (!ok) out_printf(out, "%s: %s\n", c, strerror(errno));
            }
        }
    } else if (!strcmp(c, "head") || !strcmp(c, "tail")) {
        int n = 10, argi = 1;
        if (argi + 1 < argc && !strcmp(argv[argi], "-n")) { n = atoi(argv[argi+1]); argi += 2; }
        if (argi >= argc) { out_printf(out, "%s: missing file\n", c); ok = false; }
        else {
            char logical[512], vp[600];
            if (!resolve_arg(sh, argv[argi], logical, sizeof(logical)) || !files_path(logical, vp, sizeof(vp))) { out_str(out, "bad path\n"); ok = false; }
            else {
                FILE *f = fopen(vp, "rb"); if (!f) { out_printf(out, "%s: cannot open\n", c); ok = false; }
                else {
                    char *buf = malloc(8192);
                    if (!buf) { out_str(out, "out of memory\n"); ok = false; }
                    else {
                        size_t len = fread(buf, 1, 8191, f); buf[len] = 0;
                        /* simple line selection for short files */
                        char *start = buf, *end = buf + len;
                        int total = 0; for (char *p = buf; p < end; p++) if (*p == '\n') total++;
                        int skip = 0;
                        if (!strcmp(c, "tail") && total > n) skip = total - n;
                        int line = 0; for (char *p = start; p < end; p++) {
                            if (line >= skip) out_write(out, p, 1);
                            if (*p == '\n') { line++; if (!strcmp(c, "head") && line >= n) break; }
                        }
                        free(buf);
                    }
                    fclose(f);
                }
            }
        }
    } else if (!strcmp(c, "wc")) {
        for (int i = 1; i < argc; i++) {
            char logical[512], vp[600];
            if (!resolve_arg(sh, argv[i], logical, sizeof(logical)) || !files_path(logical, vp, sizeof(vp))) { out_str(out, "wc: bad path\n"); ok = false; continue; }
            FILE *f = fopen(vp, "rb"); if (!f) { out_printf(out, "wc: %s: cannot open\n", argv[i]); ok = false; continue; }
            size_t bytes = 0, lines = 0, words = 0; int ch, inw = 0;
            while ((ch = fgetc(f)) != EOF) { bytes++; if (ch == '\n') lines++; if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') inw = 0; else if (!inw) { inw = 1; words++; } }
            fclose(f);
            out_printf(out, "%u %u %u %s\n", (unsigned)lines, (unsigned)words, (unsigned)bytes, argv[i]);
        }
    } else if (!strcmp(c, "df")) {
        uint64_t total = 0, freeb = 0; files_usage(&total, &freeb);
        out_printf(out, "storage: total=%llu bytes, free=%llu bytes, used=%llu bytes\n",
                   (unsigned long long)total, (unsigned long long)freeb, (unsigned long long)(total - freeb));
    } else if (!strcmp(c, "free") || !strcmp(c, "heap")) {
        out_printf(out, "heap: free=%u bytes, largest=%u bytes\n",
                   (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                   (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    } else if (!strcmp(c, "uptime")) {
        int64_t sec = esp_timer_get_time() / 1000000;
        out_printf(out, "up %lld days, %02lld:%02lld:%02lld\n", (long long)(sec / 86400),
                   (long long)((sec / 3600) % 24), (long long)((sec / 60) % 60), (long long)(sec % 60));
    } else if (!strcmp(c, "date")) {
        char buf[64]; out_str(out, time_fmt(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S")); out_nl(out);
    } else if (!strcmp(c, "uname")) {
        out_str(out, "AIOS Passport (ESP32-C3, RISC-V)\n");
    } else if (!strcmp(c, "whoami")) {
        out_str(out, "aios\n");
    } else if (!strcmp(c, "id")) {
        out_str(out, "uid=1000(aios) gid=1000(aios)\n");
    } else if (!strcmp(c, "sleep")) {
        int sec = argc > 1 ? atoi(argv[1]) : 0;
        if (sec < 0) sec = 0;
        if (sec > 60) sec = 60;
        vTaskDelay(pdMS_TO_TICKS(sec * 1000));
    } else if (!strcmp(c, "reboot") || !strcmp(c, "poweroff") || !strcmp(c, "halt")) {
        if (reboot) *reboot = true;
        out_str(out, "rebooting...\n");
    } else if (!strcmp(c, "sh") || !strcmp(c, "source")) {
        ok = command_sh(sh, argc, argv, out, reboot);
    } else if (!strcmp(c, "export") || !strcmp(c, "set")) {
        for (int i = 1; i < argc; i++) {
            char *eq = strchr(argv[i], '=');
            if (eq) { *eq = 0; shell_setvar(sh, argv[i], eq + 1); }
            else { const char *v = shell_getvar(sh, argv[i]); if (v) out_printf(out, "%s=%s\n", argv[i], v); }
        }
    } else if (!strcmp(c, "install")) {
        if (argc < 2) { out_str(out, "install: missing .wo file\n"); ok = false; }
        else {
            char logical[512];
            if (!resolve_arg(sh, argv[1], logical, sizeof(logical))) { out_str(out, "install: bad path\n"); ok = false; }
            else {
                char msg[256] = "";
                ok = wo_install(logical, msg, sizeof(msg));
                out_str(out, msg); out_nl(out);
            }
        }
    } else if (!strcmp(c, "sysinfo") || !strcmp(c, "sys")) {
        aios_sysinfo_t si;
        aios_sysinfo_get(&si);
        uint64_t used = si.storage_total > si.storage_free ? si.storage_total - si.storage_free : 0;
        out_printf(out, "AIOS system  heap=%uKB largest=%uKB render=%ums uptime=%us\n",
                   (unsigned)(si.heap_free / 1024), (unsigned)(si.heap_largest / 1024),
                   (unsigned)si.render_ms, (unsigned)si.uptime_s);
        out_printf(out, "battery=%d%% volume=%d%% brightness=%d%% autolock=%ds\n",
                   si.battery_soc, si.volume, si.brightness, si.autolock_s);
        out_printf(out, "wifi=%s ssid=%s ip=%s rssi=%ddBm\n",
                   si.sta_connected ? "connected" : "offline", si.sta_ssid[0] ? si.sta_ssid : "-",
                   si.sta_ip, si.sta_rssi);
        out_printf(out, "storage used=%lluKB free=%lluKB\n",
                   (unsigned long long)(used / 1024), (unsigned long long)(si.storage_free / 1024));
    } else if (!strcmp(c, "batt") || !strcmp(c, "battery")) {
        out_printf(out, "battery: %d%%\n", battery_soc());
    } else if (!strcmp(c, "volume") || !strcmp(c, "vol")) {
        if (argc >= 2) {
            int v = 0;
            if (!parse_int_arg(argv[1], &v) || !aios_volume_set(v)) {
                out_str(out, "volume: 0..100\n"); ok = false;
            } else {
                out_printf(out, "volume: %d%%\n", aios_volume_get());
            }
        } else {
            out_printf(out, "volume: %d%%\n", aios_volume_get());
        }
    } else if (!strcmp(c, "bright") || !strcmp(c, "brightness")) {
        if (argc >= 2) {
            int v = 0;
            if (!parse_int_arg(argv[1], &v) || !aios_brightness_set(v)) {
                out_str(out, "brightness: 5..100\n"); ok = false;
            } else {
                out_printf(out, "brightness: %d%%\n", aios_brightness_get());
            }
        } else {
            out_printf(out, "brightness: %d%%\n", aios_brightness_get());
        }
    } else if (!strcmp(c, "autolock")) {
        if (argc >= 2) {
            int sec = 0;
            if (!strcmp(argv[1], "off") || !strcmp(argv[1], "0")) {
                if (!aios_autolock_set(0)) { out_str(out, "autolock: setting failed\n"); ok = false; }
            } else if (!parse_int_arg(argv[1], &sec) || !aios_autolock_set(sec)) {
                out_str(out, "autolock: 0|15|30|60|120|300\n"); ok = false;
            }
        }
        if (ok) {
            int sec = aios_autolock_get();
            if (sec <= 0) out_str(out, "autolock: off\n");
            else out_printf(out, "autolock: %ds\n", sec);
        }
    } else if (!strcmp(c, "wifi") || !strcmp(c, "ip")) {
        char apssid[40], appass[80], apip[24], ssid[33], sip[24];
        bool conn = false; int rssi = 0;
        net_get_ap(apssid, sizeof(apssid), appass, sizeof(appass), apip, sizeof(apip));
        net_get_sta(sip, sizeof(sip), &conn, &rssi);
        cfg_get_str("wifi_ssid", "", ssid, sizeof(ssid));
        if (conn) out_printf(out, "sta: connected ssid=%s ip=%s rssi=%ddBm\n", ssid[0] ? ssid : "-", sip, rssi);
        else out_str(out, "sta: offline\n");
        out_printf(out, "ap: ssid=%s ip=%s\n", apssid, apip);
    } else if (!strcmp(c, "log") || !strcmp(c, "dmesg")) {
        const char *lt = log_text();
        out_str(out, (lt && lt[0]) ? lt : "(no log)\n");
    } else if (!strcmp(c, "settime")) {
        if (argc < 2 || !argv[1][0]) {
            out_str(out, "usage: settime <unix-seconds>\n"); ok = false;
        } else {
            char *end = NULL;
            errno = 0;
            long long t = strtoll(argv[1], &end, 10);
            if (errno || end == argv[1] || *end || t < 1700000000LL || t > 4102444800LL) {
                out_str(out, "settime: invalid time\n"); ok = false;
            } else {
                time_set_epoch((time_t)t);
                char dbuf[64];
                out_printf(out, "time: %s\n", time_fmt(dbuf, sizeof(dbuf), "%Y-%m-%d %H:%M:%S"));
            }
        }
    } else if (!strcmp(c, "cfg")) {
        if (argc < 3) {
            out_str(out, "usage: cfg get <key> | cfg set <key> <value>\n"); ok = false;
        } else if (!strcmp(argv[1], "get")) {
            const char *key = argv[2];
            if (!strcmp(key, "volume")) out_printf(out, "volume=%d%%\n", aios_volume_get());
            else if (!strcmp(key, "brightness")) out_printf(out, "brightness=%d%%\n", aios_brightness_get());
            else if (!strcmp(key, "autolock")) out_printf(out, "autolock=%ds\n", aios_autolock_get());
            else if (!strcmp(key, "boot_count")) out_printf(out, "boot_count=%u\n", (unsigned)cfg_get_u8("boot_count", 0));
            else if (!strcmp(key, "wifi_ssid") || !strcmp(key, "wallpaper")) {
                char v[192]; cfg_get_str(key, "", v, sizeof(v));
                out_printf(out, "%s=%s\n", key, v);
            } else {
                out_str(out, "cfg: unsupported key\n"); ok = false;
            }
        } else if (!strcmp(argv[1], "set") && argc >= 4) {
            const char *key = argv[2];
            int v = 0;
            if (!strcmp(key, "volume")) {
                if (!parse_int_arg(argv[3], &v) || !aios_volume_set(v)) { out_str(out, "cfg: volume 0..100\n"); ok = false; }
            } else if (!strcmp(key, "brightness")) {
                if (!parse_int_arg(argv[3], &v) || !aios_brightness_set(v)) { out_str(out, "cfg: brightness 5..100\n"); ok = false; }
            } else if (!strcmp(key, "autolock")) {
                if (!strcmp(argv[3], "off")) v = 0;
                else if (!parse_int_arg(argv[3], &v)) v = -1;
                if (!aios_autolock_set(v)) { out_str(out, "cfg: autolock 0|15|30|60|120|300\n"); ok = false; }
            } else {
                out_str(out, "cfg: unsupported key\n"); ok = false;
            }
            if (ok) out_str(out, "ok\n");
        } else {
            out_str(out, "usage: cfg get <key> | cfg set <key> <value>\n"); ok = false;
        }
    } else if (!strcmp(c, "clear")) {
        if (out == console && out->buf) { out->len = 0; out->buf[0] = 0; out->truncated = false; }
    } else if (!strcmp(c, "help")) {
        command_help(out);
    } else {
        out_printf(out, "sh: %s: not found\n", c); ok = false;
    }

    if (rout.fp) fclose(rout.fp);
    return ok;
}

static bool shell_run_buffer(Shell *sh, const char *script, Out *out, bool *reboot)
{
    char line[1024];
    const char *p = script;
    bool all_ok = true;
    while (*p) {
        size_t n = 0;
        while (*p && *p != '\n' && n + 1 < sizeof(line)) line[n++] = *p++;
        if (*p == '\n') p++;
        while (n > 0 && (line[n-1] == '\r' || line[n-1] == ' ' || line[n-1] == '\t')) n--;
        line[n] = 0;
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (!*s || *s == '#') continue;
        /* strip unquoted inline comments */
        char quote = 0;
        for (char *q = s; *q; q++) {
            if (quote) { if (*q == quote) quote = 0; continue; }
            if (*q == '\'' || *q == '"') { quote = *q; continue; }
            if (*q == '#' && (q == s || q[-1] == ' ' || q[-1] == '\t')) { *q = 0; break; }
        }
        /* split on unquoted semicolons */
        char *cmd = s;
        for (;;) {
            char *semi = NULL; quote = 0;
            for (char *q = cmd; *q; q++) {
                if (quote) { if (*q == quote) quote = 0; continue; }
                if (*q == '\'' || *q == '"') { quote = *q; continue; }
                if (*q == ';') { semi = q; break; }
            }
            if (semi) *semi = 0;
            char tmp[1024]; snprintf(tmp, sizeof(tmp), "%s", cmd);
            if (!exec_one(sh, tmp, out, reboot)) all_ok = false;
            if (!semi) break;
            cmd = semi + 1;
        }
    }
    return all_ok;
}

bool shell_run(const char *script, char *out, size_t cap, bool *reboot_requested)
{
    bool rb = false;
    if (out && cap) out[0] = 0;
    if (s_shell_lock) xSemaphoreTake(s_shell_lock, portMAX_DELAY);
    Out o = { .buf = out, .cap = cap };
    Shell *sh = calloc(1, sizeof(Shell));
    if (!sh) { if (out && cap) snprintf(out, cap, "out of memory\n"); if (s_shell_lock) xSemaphoreGive(s_shell_lock); return false; }
    snprintf(sh->cwd, sizeof(sh->cwd), "/");
    shell_setvar(sh, "PATH", "/");
    shell_setvar(sh, "HOME", "/");
    bool ok = shell_run_buffer(sh, script ? script : "", &o, &rb);
    if (o.truncated && out && cap > 20) {
        size_t l = strlen(out);
        if (l + 15 < cap) snprintf(out + l, cap - l, "\n[truncated]\n");
    }
    free(sh);
    if (reboot_requested) *reboot_requested = rb;
    if (s_shell_lock) xSemaphoreGive(s_shell_lock);
    return ok;
}

bool shell_run_file(const char *logical_path, char *out, size_t cap, bool *reboot_requested)
{
    long sz = files_size(logical_path);
    if (sz < 0) { if (out && cap) snprintf(out, cap, "cannot read script\n"); return false; }
    if (sz > 65535) sz = 65535;
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { if (out && cap) snprintf(out, cap, "out of memory\n"); return false; }
    size_t len = 0;
    bool read_ok = files_read_all(logical_path, buf, (size_t)sz + 1, &len, (size_t)sz);
    if (!read_ok) {
        if (out && cap) snprintf(out, cap, "cannot read script\n");
        free(buf);
        return false;
    }
    bool ok = shell_run(buf, out, cap, reboot_requested);
    free(buf);
    return ok;
}
