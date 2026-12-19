#include "deepseek.h"
#include "config.h"
#include "files.h"
#include "wo.h"
#include "shell.h"
#include "ui.h"
#include "web.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>

#define DS_KEY_KEY     "ds_key"
#define DS_HISTORY     "/system/ds_history.jsonl"
#define DS_MODEL       "deepseek-flash"
#define DS_CTX_MAX     4
#define DS_CTX_LEN     320

static SemaphoreHandle_t s_ds_lock;
static char s_ctx_role[DS_CTX_MAX][10];
static char s_ctx_content[DS_CTX_MAX][DS_CTX_LEN];
static int s_ctx_count;

static void set_err(char *err, size_t n, const char *s) { if (err && n) snprintf(err, n, "%s", s ? s : ""); }

static bool read_key(char *key, size_t cap)
{
    if (!key || cap == 0) return false;
    cfg_get_str(DS_KEY_KEY, "", key, cap);
    return key[0] != 0;
}

bool ds_has_key(void) { char k[260]; return read_key(k, sizeof(k)); }

bool ds_set_key(const char *key)
{
    if (!key) return false;
    char tmp[260];
    size_t n = 0;
    while (*key && isspace((unsigned char)*key)) key++;
    while (*key && n + 1 < sizeof(tmp)) tmp[n++] = *key++;
    while (n > 0 && isspace((unsigned char)tmp[n - 1])) n--;
    tmp[n] = 0;
    cfg_set_str(DS_KEY_KEY, tmp);
    aios_log("deepseek api key %s", tmp[0] ? "saved" : "cleared");
    return true;
}

static void utf8_copy(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) src = "";
    size_t len = strlen(src);
    size_t n = len < cap - 1 ? len : cap - 1;
    if (n < len) {
        /* Do not end in the continuation bytes of a cut UTF-8 sequence. */
        while (n > 0 && (((unsigned char)src[n]) & 0xC0) == 0x80) n--;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}
static void ctx_add(const char *role, const char *content)
{
    if (s_ctx_count >= DS_CTX_MAX) {
        for (int i = 1; i < DS_CTX_MAX; i++) {
            memcpy(s_ctx_role[i-1], s_ctx_role[i], sizeof(s_ctx_role[0]));
            memcpy(s_ctx_content[i-1], s_ctx_content[i], sizeof(s_ctx_content[0]));
        }
        s_ctx_count = DS_CTX_MAX - 1;
    }
    snprintf(s_ctx_role[s_ctx_count], sizeof(s_ctx_role[0]), "%s", role);
    utf8_copy(s_ctx_content[s_ctx_count], sizeof(s_ctx_content[0]), content);
    s_ctx_count++;
}

static char *read_file_tail(const char *logical, size_t tail, size_t *out_len)
{
    char vp[600];
    if (!files_path(logical, vp, sizeof(vp))) return NULL;
    FILE *f = fopen(vp, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return NULL; }
    long start = sz > (long)tail ? sz - (long)tail : 0;
    fseek(f, start, SEEK_SET);
    char *buf = malloc((size_t)(sz - start) + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)(sz - start), f);
    fclose(f);
    buf[got] = 0;
    if (start > 0) {
        char *nl = strchr(buf, '\n');
        if (nl) { memmove(buf, nl + 1, strlen(nl + 1) + 1); got = strlen(buf); }
    }
    if (out_len) *out_len = got;
    return buf;
}

static void load_context(void)
{
    s_ctx_count = 0;
    size_t len = 0;
    char *buf = read_file_tail(DS_HISTORY, 6144, &len);
    if (!buf) return;
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        cJSON *j = cJSON_Parse(line);
        if (!j) continue;
        const char *r = cJSON_GetStringValue(cJSON_GetObjectItem(j, "role"));
        const char *c = cJSON_GetStringValue(cJSON_GetObjectItem(j, "content"));
        if (r && c) ctx_add(r, c);
        cJSON_Delete(j);
    }
    free(buf);
}

void ds_init(void)
{
    if (!s_ds_lock) s_ds_lock = xSemaphoreCreateMutex();
    ds_voice_init();
    files_mkdir_p("/system");
    load_context();
    if (s_ctx_count >= 2 && !strcmp(s_ctx_role[s_ctx_count-2], "user") && !strcmp(s_ctx_role[s_ctx_count-1], "assistant"))
        ds_voice_seed_last(s_ctx_content[s_ctx_count-2], s_ctx_content[s_ctx_count-1]);
}

static void json_append(char *buf, size_t cap, size_t *len, const char *s)
{
    if (!buf || !cap || !len) return;
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p && *len + 8 < cap; p++) {
        if (*p == '"' || *p == '\\') { buf[(*len)++] = '\\'; buf[(*len)++] = (char)*p; }
        else if (*p == '\n') { buf[(*len)++] = '\\'; buf[(*len)++] = 'n'; }
        else if (*p == '\r') { buf[(*len)++] = '\\'; buf[(*len)++] = 'r'; }
        else if (*p == '\t') { buf[(*len)++] = '\\'; buf[(*len)++] = 't'; }
        else if (*p < 0x20) { *len += (size_t)snprintf(buf + *len, cap - *len, "\\u%04x", *p); }
        else buf[(*len)++] = (char)*p;
    }
    if (*len < cap) buf[*len] = 0;
}

static void list_names(const char *dir, const char *suffix, char *out, size_t cap)
{
    file_entry_t *ents = malloc(sizeof(file_entry_t) * 16);
    if (!ents) { out[0] = 0; return; }
    int n = files_list(dir, ents, 16);
    size_t o = 0;
    out[0] = 0;
    size_t sl = strlen(suffix);
    for (int i = 0; i < n && o + 4 < cap; i++) {
        if (ents[i].is_dir) continue;
        size_t nl = strlen(ents[i].name);
        if (sl && (nl < sl || strcasecmp(ents[i].name + nl - sl, suffix))) continue;
        o += (size_t)snprintf(out + o, cap - o, "%s%s", o ? ", " : "", ents[i].name);
    }
    free(ents);
}

static void build_system_prompt(char *out, size_t cap)
{
    char wl[220], pk[220], sc[220];
    list_names("/wallpapers", ".rgb", wl, sizeof(wl));
    list_names("/packages", ".wo", pk, sizeof(pk));
    list_names("/scripts", ".sh", sc, sizeof(sc));
    snprintf(out, cap,
        "你是运行在 AI Passport 掌上设备上的 DeepSeek 语音助手，用简体中文简短、自然、适合朗读的口语回答，不使用 Markdown、列表符号或表情。"
        "需要操作设备时，只把动作作为单独的行输出，不要把动作读进正文："
        "@@ACTION WALLPAPER b0 到 b4 或 @@ACTION WALLPAPER file:文件名；"
        "@@ACTION INSTALL 包名.wo；@@ACTION RUN 脚本名.sh。"
        "只有存在对应文件时才使用这些动作。当前可用壁纸：b0,b1,b2,b3,b4%s%s。当前安装包：%s。当前脚本：%s。"
        "设备数据区只有约1.6MB，避免生成超长内容。",
        wl[0] ? "," : "", wl[0] ? wl : "(无)", pk[0] ? pk : "(无)", sc[0] ? sc : "(无)");
}

static bool http_post_json(const char *url, const char *api_key, const char *body,
                           char *resp, size_t resp_cap, int *status_out, char *err, size_t errcap)
{
    if (!api_key || !api_key[0]) { set_err(err, errcap, "未设置 DeepSeek API Key"); return false; }
    if (resp && resp_cap) resp[0] = 0;
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 90000,
        .buffer_size = 512,
        .buffer_size_tx = 512,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .keep_alive_enable = false,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) { set_err(err, errcap, "http client init failed"); return false; }
    char auth[300];
    snprintf(auth, sizeof(auth), "Bearer %s", api_key);
    esp_http_client_set_header(c, "Authorization", auth);
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_header(c, "Accept", "application/json");
    size_t blen = strlen(body);
    esp_err_t e = esp_http_client_open(c, (int)blen);
    if (e != ESP_OK) {
        bool conn = false; char ip[24] = ""; int rssi = 0;
        net_get_sta(ip, sizeof(ip), &conn, &rssi);
        if (!conn) snprintf(err, errcap, "设备还没连上能上网的路由器 Wi-Fi（手机连 AIOS-Passport 热点不等于设备上网）：请在手机网页设置连接 2.4GHz Wi-Fi，等出现局域网 IP 再试");
        else snprintf(err, errcap, "网络连接失败：%s（局域网 %s，请检查路由器外网/DNS/时间）", esp_err_to_name(e), ip);
        esp_http_client_cleanup(c); return false;
    }
    size_t off = 0;
    while (off < blen) {
        int w = esp_http_client_write(c, body + off, (int)(blen - off));
        if (w <= 0) { set_err(err, errcap, "发送请求失败"); esp_http_client_close(c); esp_http_client_cleanup(c); return false; }
        off += (size_t)w;
    }
    int64_t hdr = esp_http_client_fetch_headers(c);
    if (hdr < 0) { set_err(err, errcap, "等待服务器响应失败"); esp_http_client_close(c); esp_http_client_cleanup(c); return false; }
    int status = esp_http_client_get_status_code(c);
    if (status_out) *status_out = status;
    size_t rlen = 0;
    while (resp && rlen + 1 < resp_cap) {
        int r = esp_http_client_read(c, resp + rlen, (int)(resp_cap - 1 - rlen));
        if (r == 0) break;
        if (r < 0) { set_err(err, errcap, "读取响应失败"); esp_http_client_close(c); esp_http_client_cleanup(c); return false; }
        rlen += (size_t)r;
    }
    if (resp) resp[rlen] = 0;
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    if (status < 200 || status >= 300) {
        char detail[160] = "";
        cJSON *j = resp ? cJSON_Parse(resp) : NULL;
        if (j) {
            cJSON *er = cJSON_GetObjectItem(j, "error");
            const char *msg = er ? cJSON_GetStringValue(cJSON_GetObjectItem(er, "message")) : NULL;
            if (!msg) msg = cJSON_GetStringValue(cJSON_GetObjectItem(j, "message"));
            if (msg) snprintf(detail, sizeof(detail), "：%s", msg);
            cJSON_Delete(j);
        }
        snprintf(err, errcap, "DeepSeek 返回 HTTP %d%s", status, detail);
        return false;
    }
    return true;
}

static void history_append(const char *role, const char *content)
{
    files_mkdir_p("/system");
    cJSON *j = cJSON_CreateObject();
    if (!j) return;
    cJSON_AddStringToObject(j, "role", role);
    cJSON_AddStringToObject(j, "content", content);
    char *line = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!line) return;
    size_t n = strlen(line);
    if (files_size(DS_HISTORY) > 0) files_write_all(DS_HISTORY, "\n", 1, true);
    files_write_all(DS_HISTORY, line, n, true);
    cJSON_free(line);
}

static void trim_spaces(char *s)
{
    if (!s) return;
    char *p = s;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && (s[n-1] == ' ' || s[n-1] == '\t' || s[n-1] == '\r' || s[n-1] == '\n')) s[--n] = 0;
}

static void exec_actions(char *content, char *result, size_t result_cap)
{
    result[0] = 0;
    char *out = content; /* filtered text is written in-place over content */
    char *line_save = NULL;
    char *buf = strdup(content);
    if (!buf) return;
    size_t olen = 0, rlen = 0;
    for (char *line = strtok_r(buf, "\n", &line_save); line; line = strtok_r(NULL, "\n", &line_save)) {
        trim_spaces(line);
        if (!line[0]) continue;
        bool action = !strncasecmp(line, "@@ACTION", 8) || !strncasecmp(line, "[ACTION]", 8);
        if (!action) {
            size_t l = strlen(line);
            if (olen + l + 2 < 2048) {
                memcpy(out + olen, line, l); olen += l; out[olen++] = '\n';
            }
            continue;
        }
        char *cmd = line + (line[0] == '@' ? 8 : 8);
        while (*cmd == ' ' || *cmd == '\t') cmd++;
        char msg[160] = "";
        if (!strncasecmp(cmd, "WALLPAPER", 9)) {
            char *arg = cmd + 9; while (*arg == ' ' || *arg == '\t') arg++;
            char val[80];
            if (!strncasecmp(arg, "file:", 5)) snprintf(val, sizeof(val), "f:%s", arg + 5);
            else if ((arg[0]=='b' || arg[0]=='B') && arg[1] >= '0' && arg[1] <= '4') snprintf(val, sizeof(val), "b%c", arg[1]);
            else val[0] = 0;
            if (val[0] == 'f') {
                char p[300]; snprintf(p, sizeof(p), "/wallpapers/%s", val + 2);
                if (files_size(p) == 240*320*2) { cfg_set_str("wallpaper", val); ui_set_wallpaper_external(val); snprintf(msg, sizeof(msg), "壁纸已设置为 %.50s", val); }
                else snprintf(msg, sizeof(msg), "壁纸文件不存在或格式不符");
            } else if (val[0]) {
                cfg_set_str("wallpaper", val); ui_set_wallpaper_external(val); snprintf(msg, sizeof(msg), "壁纸已设置");
            } else snprintf(msg, sizeof(msg), "壁纸参数无效");
        } else if (!strncasecmp(cmd, "INSTALL", 7)) {
            char *arg = cmd + 7; while (*arg == ' ' || *arg == '\t') arg++;
            char *sp = strchr(arg, ' '); if (sp) *sp = 0;
            if (!strstr(arg, "..") && wo_is_wo(arg)) {
                char p[300]; snprintf(p, sizeof(p), "/packages/%s", arg);
                char m[256] = "";
                if (wo_install(p, m, sizeof(m))) snprintf(msg, sizeof(msg), "安装完成：%.100s", m);
                else snprintf(msg, sizeof(msg), "安装失败：%.100s", m);
            } else snprintf(msg, sizeof(msg), "安装包名无效");
        } else if (!strncasecmp(cmd, "RUN", 3)) {
            char *arg = cmd + 3; while (*arg == ' ' || *arg == '\t') arg++;
            char *sp = strchr(arg, ' '); if (sp) *sp = 0;
            if (!strstr(arg, "..") && strlen(arg) > 3 && !strcasecmp(arg + strlen(arg) - 3, ".sh")) {
                char p[300]; snprintf(p, sizeof(p), "/scripts/%s", arg);
                if (files_exists(p)) {
                    char *o = malloc(1024);
                    if (o) { bool rb = false; shell_run_file(p, o, 1024, &rb); free(o); }
                    snprintf(msg, sizeof(msg), "脚本 %.80s 已运行", arg);
                } else snprintf(msg, sizeof(msg), "脚本不存在");
            } else snprintf(msg, sizeof(msg), "脚本名无效");
        } else snprintf(msg, sizeof(msg), "未知动作");
        if (msg[0] && rlen + strlen(msg) + 4 < result_cap) {
            if (rlen) rlen += (size_t)snprintf(result + rlen, result_cap - rlen, "，");
            rlen += (size_t)snprintf(result + rlen, result_cap - rlen, "%s", msg);
        }
    }
    out[olen] = 0;
    free(buf);
}

bool ds_chat(const char *user_text, char *reply, size_t reply_cap, char *err, size_t errcap)
{
    if (!s_ds_lock) return false;
    if (!user_text || !user_text[0]) { set_err(err, errcap, "内容为空"); return false; }
    char key[260];
    if (!read_key(key, sizeof(key))) { set_err(err, errcap, "请先用手机打开设备网页，在 DeepSeek 页设置 API Key"); return false; }
    xSemaphoreTake(s_ds_lock, portMAX_DELAY);
    bool ok = false;
    char *req = malloc(6144);
    char *resp = malloc(4096);
    char *sys = malloc(1400);
    if (!req || !resp || !sys) { set_err(err, errcap, "内存不足"); goto out; }
    build_system_prompt(sys, 1400);
    size_t len = 0;
    len += (size_t)snprintf(req + len, 6144 - len, "{\"model\":\"%s\",\"stream\":false,\"max_tokens\":384,\"messages\":[", DS_MODEL);
    req[len++] = '{'; req[len++] = '"'; req[len++] = 'r'; req[len++] = 'o'; req[len++] = 'l'; req[len++] = 'e'; req[len++] = '"'; req[len++] = ':'; req[len++] = '"'; req[len++] = 's'; req[len++] = 'y'; req[len++] = 's'; req[len++] = 't'; req[len++] = 'e'; req[len++] = 'm'; req[len++] = '"'; req[len++] = ','; req[len++] = '"'; req[len++] = 'c'; req[len++] = 'o'; req[len++] = 'n'; req[len++] = 't'; req[len++] = 'e'; req[len++] = 'n'; req[len++] = 't'; req[len++] = '"'; req[len++] = ':'; req[len++] = '"';
    json_append(req, 6144, &len, sys);
    len += (size_t)snprintf(req + len, 6144 - len, "\"}");
    for (int i = 0; i < s_ctx_count && len + 500 < 6130; i++) {
        len += (size_t)snprintf(req + len, 6144 - len, ",{\"role\":\"%s\",\"content\":\"", s_ctx_role[i]);
        json_append(req, 6144, &len, s_ctx_content[i]);
        len += (size_t)snprintf(req + len, 6144 - len, "\"}");
    }
    len += (size_t)snprintf(req + len, 6144 - len, ",{\"role\":\"user\",\"content\":\"");
    json_append(req, 6144, &len, user_text);
    len += (size_t)snprintf(req + len, 6144 - len, "\"}]}");
    free(sys); sys = NULL;
    int status = 0;
    bool http_ok = http_post_json("https://api.deepseek.com/chat/completions", key, req, resp, 4096, &status, err, errcap);
    free(req); req = NULL;
    if (!http_ok) goto out;
    cJSON *root = cJSON_Parse(resp);
    if (!root) { set_err(err, errcap, "DeepSeek 响应解析失败"); goto out; }
    cJSON *choices = cJSON_GetObjectItem(root, "choices");
    cJSON *first = choices ? cJSON_GetArrayItem(choices, 0) : NULL;
    cJSON *msg = first ? cJSON_GetObjectItem(first, "message") : NULL;
    const char *content = msg ? cJSON_GetStringValue(cJSON_GetObjectItem(msg, "content")) : NULL;
    if (!content) content = msg ? cJSON_GetStringValue(cJSON_GetObjectItem(msg, "reasoning_content")) : NULL;
    if (!content) { cJSON_Delete(root); set_err(err, errcap, "DeepSeek 没有返回内容"); goto out; }
    char *work = strdup(content);
    cJSON_Delete(root);
    if (!work) { set_err(err, errcap, "内存不足"); goto out; }
    char action_result[512] = "";
    exec_actions(work, action_result, sizeof(action_result));
    trim_spaces(work);
    if (reply && reply_cap) {
        if (work[0]) snprintf(reply, reply_cap, "%s", work);
        else snprintf(reply, reply_cap, "%s", action_result[0] ? action_result : "完成");
        if (action_result[0] && work[0]) {
            size_t rl = strlen(reply);
            snprintf(reply + rl, reply_cap > rl ? reply_cap - rl : 0, "（%s）", action_result);
        }
    }
    ctx_add("user", user_text);
    ctx_add("assistant", reply ? reply : "");
    history_append("user", user_text);
    history_append("assistant", reply ? reply : "");
    free(work);
    ok = true;
out:
    free(req); free(resp); free(sys);
    xSemaphoreGive(s_ds_lock);
    return ok;
}

bool ds_history_text(char *out, size_t cap, size_t *out_len)
{
    if (!out || cap == 0) return false;
    out[0] = 0;
    size_t len = 0;
    char *buf = read_file_tail(DS_HISTORY, cap > 8192 ? 8192 : cap, &len);
    if (!buf) { if (out_len) *out_len = 0; return false; }
    size_t n = strlen(buf);
    if (n >= cap) n = cap - 1;
    memcpy(out, buf, n); out[n] = 0;
    if (out_len) *out_len = n;
    free(buf);
    return true;
}

bool ds_history_pretty(char *out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = 0;
    size_t len = 0;
    char *buf = read_file_tail(DS_HISTORY, 16384, &len);
    if (!buf) return false;
    size_t o = 0;
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        cJSON *j = cJSON_Parse(line);
        if (!j) continue;
        const char *r = cJSON_GetStringValue(cJSON_GetObjectItem(j, "role"));
        const char *c = cJSON_GetStringValue(cJSON_GetObjectItem(j, "content"));
        if (r && c) {
            const char *who = !strcmp(r, "user") ? "你：" : "DeepSeek：";
            o += (size_t)snprintf(out + o, cap - o, "%s%s\n\n", who, c);
            if (o >= cap - 1) { o = cap - 1; cJSON_Delete(j); break; }
        }
        cJSON_Delete(j);
    }
    free(buf);
    out[o] = 0;
    return o > 0;
}

void ds_history_clear(void)
{
    files_delete(DS_HISTORY);
    s_ctx_count = 0;
    aios_log("deepseek history cleared");
}

static esp_http_client_handle_t ds_http_open(const char *url, const char *key, const char *ctype, size_t content_len, char *err, size_t errcap)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 120000,
        .buffer_size = 512,
        .buffer_size_tx = 512,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .keep_alive_enable = false,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) { set_err(err, errcap, "http client init failed"); return NULL; }
    char auth[300];
    snprintf(auth, sizeof(auth), "Bearer %s", key);
    esp_http_client_set_header(c, "Authorization", auth);
    esp_http_client_set_header(c, "Content-Type", ctype);
    esp_err_t e = esp_http_client_open(c, (int)content_len);
    if (e != ESP_OK) {
        bool conn = false; char ip[24] = ""; int rssi = 0;
        net_get_sta(ip, sizeof(ip), &conn, &rssi);
        if (!conn) snprintf(err, errcap, "设备还没连上能上网的路由器 Wi-Fi（手机连 AIOS-Passport 热点不等于设备上网）：请在手机网页设置连接 2.4GHz Wi-Fi，等出现局域网 IP 再试");
        else snprintf(err, errcap, "网络连接失败：%s（局域网 %s，请检查路由器外网/DNS/时间）", esp_err_to_name(e), ip);
        esp_http_client_cleanup(c);
        return NULL;
    }
    return c;
}

static bool ds_http_write_all(esp_http_client_handle_t c, const void *data, size_t len, char *err, size_t errcap)
{
    const unsigned char *p = data;
    while (len > 0) {
        int w = esp_http_client_write(c, (const char *)p, (int)len);
        if (w <= 0) { set_err(err, errcap, "发送数据失败"); return false; }
        p += w; len -= (size_t)w;
    }
    return true;
}

bool ds_asr_file(const char *wav_logical, char *text, size_t cap, char *err, size_t errcap)
{
    char key[260];
    if (!read_key(key, sizeof(key))) { set_err(err, errcap, "未设置 DeepSeek API Key"); return false; }
    char vp[600];
    if (!files_path(wav_logical, vp, sizeof(vp))) { set_err(err, errcap, "录音路径无效"); return false; }
    FILE *f = fopen(vp, "rb");
    if (!f) { set_err(err, errcap, "录音文件不存在"); return false; }
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsz < 44 || fsz > 4 * 1024 * 1024) { fclose(f); set_err(err, errcap, "录音文件大小无效"); return false; }
    static const char *boundary = "----AIOSDeepSeekBoundary";
    char hdr[300];
    int hn = snprintf(hdr, sizeof(hdr),
        "--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"speech.wav\"\r\nContent-Type: audio/wav\r\n\r\n", boundary);
    char foot[64];
    int fn = snprintf(foot, sizeof(foot), "\r\n--%s--\r\n", boundary);
    size_t total = (size_t)hn + (size_t)fsz + (size_t)fn;
    char ctype[128];
    snprintf(ctype, sizeof(ctype), "multipart/form-data; boundary=%s", boundary);
    esp_http_client_handle_t c = ds_http_open("https://api.deepseek.com/v1/tools/asr", key, ctype, total, err, errcap);
    bool ok = false;
    char *resp = NULL;
    if (!c) { fclose(f); return false; }
    if (!ds_http_write_all(c, hdr, (size_t)hn, err, errcap)) goto done;
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (!ds_http_write_all(c, buf, n, err, errcap)) goto done;
    }
    if (!ds_http_write_all(c, foot, (size_t)fn, err, errcap)) goto done;
    if (esp_http_client_fetch_headers(c) < 0) { set_err(err, errcap, "等待 ASR 响应失败"); goto done; }
    int status = esp_http_client_get_status_code(c);
    resp = malloc(4096);
    if (!resp) { set_err(err, errcap, "内存不足"); goto done; }
    size_t rlen = 0;
    while (rlen + 1 < 4096) {
        int r = esp_http_client_read(c, resp + rlen, (int)(4095 - rlen));
        if (r == 0) break;
        if (r < 0) { set_err(err, errcap, "读取 ASR 响应失败"); goto done; }
        rlen += (size_t)r;
    }
    resp[rlen] = 0;
    if (status != 200) {
        cJSON *e = cJSON_Parse(resp);
        const char *m = e ? cJSON_GetStringValue(cJSON_GetObjectItem(e, "error")) : NULL;
        if (m) snprintf(err, errcap, "ASR 失败：%.120s", m); else snprintf(err, errcap, "ASR 返回 HTTP %d", status);
        cJSON_Delete(e); goto done;
    }
    cJSON *j = cJSON_Parse(resp);
    if (!j) { set_err(err, errcap, "ASR 响应解析失败"); goto done; }
    const char *t = cJSON_GetStringValue(cJSON_GetObjectItem(j, "text"));
    if (!t) t = cJSON_GetStringValue(cJSON_GetObjectItem(j, "error"));
    if (t) { snprintf(text, cap, "%s", t); ok = true; } else set_err(err, errcap, "ASR 没有返回文字");
    cJSON_Delete(j);
done:
    free(resp);
    fclose(f);
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return ok;
}

bool ds_tts_to_file(const char *text_in, const char *wav_logical, char *err, size_t errcap)
{
    char key[260];
    if (!read_key(key, sizeof(key))) { set_err(err, errcap, "未设置 DeepSeek API Key"); return false; }
    if (!text_in || !text_in[0]) { set_err(err, errcap, "TTS 文本为空"); return false; }
    char *text = malloc(1200);
    char *body = malloc(2048);
    if (!text || !body) { free(text); free(body); set_err(err, errcap, "内存不足"); return false; }
    snprintf(text, 1200, "%.1190s", text_in);
    size_t len = 0;
    len += (size_t)snprintf(body + len, 2048 - len, "{\"text\":\"");
    json_append(body, 2048, &len, text);
    len += (size_t)snprintf(body + len, 2048 - len, "\",\"voice_id\":\"stella\",\"format\":\"wav\",\"filter_markdown\":true}");
    free(text);
    esp_http_client_handle_t c = ds_http_open("https://api.deepseek.com/v1/tools/tts", key, "application/json", strlen(body), err, errcap);
    if (!c) { free(body); return false; }
    bool ok = false, opened = false;
    FILE *f = NULL;
    if (!ds_http_write_all(c, body, strlen(body), err, errcap)) goto done;
    if (esp_http_client_fetch_headers(c) < 0) { set_err(err, errcap, "等待 TTS 响应失败"); goto done; }
    int status = esp_http_client_get_status_code(c);
    if (status != 200) {
        char eb[512]; size_t el = 0;
        while (el + 1 < sizeof(eb)) { int r = esp_http_client_read(c, eb + el, (int)(sizeof(eb) - 1 - el)); if (r <= 0) break; el += (size_t)r; }
        eb[el] = 0;
        cJSON *j = cJSON_Parse(eb);
        const char *m = j ? cJSON_GetStringValue(cJSON_GetObjectItem(j, "error")) : NULL;
        if (m) snprintf(err, errcap, "TTS 失败：%.120s", m); else snprintf(err, errcap, "TTS 返回 HTTP %d", status);
        cJSON_Delete(j); goto done;
    }
    char vp[600];
    if (!files_path(wav_logical, vp, sizeof(vp))) { set_err(err, errcap, "TTS 路径无效"); goto done; }
    f = fopen(vp, "wb");
    if (!f) { set_err(err, errcap, "无法创建 TTS 文件"); goto done; }
    opened = true;
    size_t total = 0;
    char buf[1024];
    while (total < 1400 * 1024) {
        int r = esp_http_client_read(c, buf, sizeof(buf));
        if (r == 0) break;
        if (r < 0) { set_err(err, errcap, "读取 TTS 音频失败"); goto done; }
        if (fwrite(buf, 1, (size_t)r, f) != (size_t)r) { set_err(err, errcap, "写入 TTS 音频失败"); goto done; }
        total += (size_t)r;
    }
    fclose(f); f = NULL;
    if (total < 44) { set_err(err, errcap, "TTS 音频过短"); goto done; }
    ok = true;
done:
    if (f) fclose(f);
    if (!ok && opened) files_delete(wav_logical);
    free(body);
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return ok;
}
