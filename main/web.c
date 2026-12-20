#include "web.h"
#include "web_html.h"
#include "files.h"
#include "wo.h"
#include "shell.h"
#include "config.h"
#include "sysapi.h"
#include "battery.h"
#include "input.h"
#include "ui.h"
#include "deepseek.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_sntp.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include "esp_netif_ip_addr.h"
#include "esp_random.h"

static const char *TAG = "net";
static httpd_handle_t s_httpd;
static esp_netif_t *s_ap_netif, *s_sta_netif;
static bool s_net_ready, s_ap_started, s_sta_started, s_sta_connected, s_has_credentials;
static char s_ap_ssid[33], s_ap_pass[65], s_ap_ip[24] = "192.168.4.1";
static char s_sta_ssid[65], s_sta_pass[65], s_sta_ip[24] = "0.0.0.0";
static bool s_sntp_started;
static int s_sta_rssi;
static esp_timer_handle_t s_retry_timer;

static void json_escape(const char *in, char *out, size_t n)
{
    size_t o = 0;
    if (!out || n == 0) return;
    for (const unsigned char *p = (const unsigned char *)(in ? in : ""); *p && o + 6 < n; p++) {
        if (*p == '"' || *p == '\\') { out[o++] = '\\'; out[o++] = (char)*p; }
        else if (*p == '\n') { out[o++] = '\\'; out[o++] = 'n'; }
        else if (*p == '\r') { out[o++] = '\\'; out[o++] = 'r'; }
        else if (*p == '\t') { out[o++] = '\\'; out[o++] = 't'; }
        else if (*p < 0x20) { o += (size_t)snprintf(out + o, n - o, "\\u%04x", *p); }
        else out[o++] = (char)*p;
    }
    out[o] = 0;
}

static void url_decode(const char *src, char *dst, size_t n)
{
    size_t o = 0;
    if (!n) return;
    for (const char *p = src; *p && o + 1 < n; p++) {
        if (*p == '%' && p[1] && p[2]) {
            char h[3] = { p[1], p[2], 0 };
            dst[o++] = (char)strtol(h, NULL, 16);
            p += 2;
        } else if (*p == '+') dst[o++] = ' ';
        else dst[o++] = *p;
    }
    dst[o] = 0;
}

static bool get_param(httpd_req_t *req, const char *key, char *out, size_t n)
{
    char query[700], raw[700];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) return false;
    if (httpd_query_key_value(query, key, raw, sizeof(raw)) != ESP_OK) return false;
    url_decode(raw, out, n);
    return true;
}

static esp_err_t send_text(httpd_req_t *req, const char *txt)
{
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, txt ? txt : "");
}

static esp_err_t send_json(httpd_req_t *req, const char *json)
{
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json ? json : "{}");
}

static char s_web_pin[16];

/* Random per-device admin PIN, generated on first use and stored in NVS.
 * It is intentionally never logged; the device UI shows it to the owner. */
const char *web_admin_pin(void)
{
    if (s_web_pin[0]) return s_web_pin;
    char pin[16] = "";
    bool has = cfg_get_str("web_pin", "", pin, sizeof(pin));
    if (!has || strlen(pin) < 6) {
        uint32_t r = esp_random();
        snprintf(pin, sizeof(pin), "%08x", (unsigned)r);
        cfg_set_str("web_pin", pin);
    }
    snprintf(s_web_pin, sizeof(s_web_pin), "%s", pin);
    return s_web_pin;
}

static int b64_value(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static bool basic_auth_ok(httpd_req_t *req)
{
    char hdr[160];
    size_t hl = sizeof(hdr);
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, hl) != ESP_OK) return false;
    if (strncasecmp(hdr, "Basic ", 6)) return false;
    unsigned char dec[96];
    int out = 0, val = 0, valb = -8;
    for (const unsigned char *p = (const unsigned char *)hdr + 6; *p; p++) {
        if (*p == '=') break;
        int v = b64_value((char)*p);
        if (v < 0) continue;
        val = (val << 6) + v;
        valb += 6;
        if (valb >= 0) {
            if (out < (int)sizeof(dec) - 1) dec[out++] = (unsigned char)((val >> valb) & 0xFF);
            valb -= 8;
        }
    }
    dec[out] = 0;
    char expected[64];
    snprintf(expected, sizeof(expected), "admin:%s", web_admin_pin());
    size_t n = strlen(expected);
    if ((size_t)out != n) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < n; i++) diff |= (unsigned char)dec[i] ^ (unsigned char)expected[i];
    return diff == 0;
}

static bool require_auth(httpd_req_t *req)
{
    if (!basic_auth_ok(req)) {
        vTaskDelay(pdMS_TO_TICKS(150));
        httpd_resp_set_status(req, "401 Unauthorized");
        httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"AIOS Passport\"");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        httpd_resp_sendstr(req, "Authentication required");
        return false;
    }
    if (req->method != HTTP_GET && req->method != HTTP_HEAD) {
        char csrf[8];
        size_t cl = sizeof(csrf);
        if (httpd_req_get_hdr_value_str(req, "X-AIOS-CSRF", csrf, cl) != ESP_OK || strcmp(csrf, "1")) {
            httpd_resp_set_status(req, "403 Forbidden");
            httpd_resp_set_hdr(req, "Cache-Control", "no-store");
            httpd_resp_set_type(req, "text/plain; charset=utf-8");
            httpd_resp_sendstr(req, "ERR: 缺少 X-AIOS-CSRF 请求头");
            return false;
        }
    }
    return true;
}

static esp_err_t shell_disabled(httpd_req_t *req)
{
    return send_text(req, "ERR: 网页 Shell 默认已禁用；请在设备本机运行脚本或应用");
}

static bool ensure_parent_dir(const char *logical)
{
    char parent[512];
    snprintf(parent, sizeof(parent), "%s", logical);
    char *slash = strrchr(parent, '/');
    if (!slash || slash == parent) return true;
    *slash = 0;
    return files_mkdir_p(parent);
}

static esp_err_t recv_body_to_file(httpd_req_t *req, const char *logical, size_t max_len, char *err, size_t errsz)
{
    if (req->content_len > max_len) { snprintf(err, errsz, "file too large"); return ESP_FAIL; }
    if (!ensure_parent_dir(logical)) { snprintf(err, errsz, "cannot create parent folder"); return ESP_FAIL; }
    char vp[600];
    if (!files_path(logical, vp, sizeof(vp))) { snprintf(err, errsz, "bad path"); return ESP_FAIL; }
    FILE *f = fopen(vp, "wb");
    if (!f) { snprintf(err, errsz, "cannot open file"); return ESP_FAIL; }
    char buf[1024];
    size_t left = req->content_len;
    while (left > 0) {
        int want = left > sizeof(buf) ? (int)sizeof(buf) : (int)left;
        int n = httpd_req_recv(req, buf, want);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) { fclose(f); unlink(vp); snprintf(err, errsz, "receive failed"); return ESP_FAIL; }
        if (fwrite(buf, 1, (size_t)n, f) != (size_t)n) { fclose(f); unlink(vp); snprintf(err, errsz, "storage full"); return ESP_FAIL; }
        left -= (size_t)n;
    }
    if (fclose(f) != 0) { unlink(vp); snprintf(err, errsz, "close failed"); return ESP_FAIL; }
    return ESP_OK;
}

/* ------------------------------ WiFi ----------------------------------- */
static void wifi_retry_cb(void *arg)
{
    (void)arg;
    if (s_has_credentials && !s_sta_connected) esp_wifi_connect();
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_STA_START:
            s_sta_started = true;
            if (s_has_credentials) esp_wifi_connect();
            break;
        case WIFI_EVENT_STA_DISCONNECTED: {
            wifi_event_sta_disconnected_t *disc = (wifi_event_sta_disconnected_t *)data;
            s_sta_connected = false;
            snprintf(s_sta_ip, sizeof(s_sta_ip), "0.0.0.0");
            ESP_LOGI(TAG, "STA disconnected reason=%d ssid=%.32s", disc ? disc->reason : -1, s_sta_ssid);
            if (s_has_credentials && s_retry_timer) {
                esp_timer_stop(s_retry_timer);
                esp_timer_start_once(s_retry_timer, 3000 * 1000);
            }
            break;
        }
        case WIFI_EVENT_AP_START:
            s_ap_started = true;
            ESP_LOGI(TAG, "AP started: %s / %s", s_ap_ssid, s_ap_pass);
            break;
        default: break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        snprintf(s_sta_ip, sizeof(s_sta_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        s_sta_connected = true;
        s_sta_rssi = 0;
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) s_sta_rssi = ap.rssi;
        if (!s_sntp_started) {
            esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, "pool.ntp.org");
            esp_sntp_init();
            s_sntp_started = true;
        }
        ESP_LOGI(TAG, "STA got IP %s", s_sta_ip);
    }
}

static void configure_sta(const char *ssid, const char *pass)
{
    wifi_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    if (!ssid || !ssid[0]) {
        s_has_credentials = false;
        esp_wifi_disconnect();
        s_sta_connected = false;
        snprintf(s_sta_ip, sizeof(s_sta_ip), "0.0.0.0");
        return;
    }
    snprintf((char *)cfg.sta.ssid, sizeof(cfg.sta.ssid), "%s", ssid);
    snprintf((char *)cfg.sta.password, sizeof(cfg.sta.password), "%s", pass ? pass : "");
    cfg.sta.threshold.authmode = cfg.sta.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    cfg.sta.pmf_cfg.capable = true;
    cfg.sta.pmf_cfg.required = false;
    snprintf(s_sta_ssid, sizeof(s_sta_ssid), "%s", ssid);
    snprintf(s_sta_pass, sizeof(s_sta_pass), "%s", pass ? pass : "");
    s_has_credentials = true;
    if (s_net_ready) {
        esp_wifi_set_mode(WIFI_MODE_APSTA);
        esp_wifi_set_config(WIFI_IF_STA, &cfg);
        esp_wifi_disconnect();
        esp_wifi_connect();
    }
}

/* --------------------------- saved networks --------------------------- */
static void saved_key(char *buf, size_t n, int idx, bool pass)
{
    snprintf(buf, n, "wifi_%c%d", pass ? 'p' : 's', idx);
}

int net_saved_count(void)
{
    int c = cfg_get_u8("wifi_count", 0);
    if (c < 0) c = 0;
    if (c > NET_SAVED_MAX) c = NET_SAVED_MAX;
    return c;
}

bool net_saved_get(int index, char *ssid, size_t ssidsz, char *pass, size_t passsz)
{
    if (index < 0 || index >= NET_SAVED_MAX) return false;
    char ks[16], kp[16];
    saved_key(ks, sizeof(ks), index, false);
    saved_key(kp, sizeof(kp), index, true);
    if (ssid && ssidsz) cfg_get_str(ks, "", ssid, ssidsz);
    if (pass && passsz) cfg_get_str(kp, "", pass, passsz);
    return ssid && ssid[0];
}

bool net_saved_add(const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0]) return false;
    if (strlen(ssid) > 32 || strlen(pass ? pass : "") > 64) return false;
    int count = net_saved_count();
    char s[65], p[65], k[16];
    for (int i = 0; i < count; i++) {
        if (!net_saved_get(i, s, sizeof(s), p, sizeof(p))) continue;
        if (!strcmp(s, ssid)) {
            saved_key(k, sizeof(k), i, true);
            cfg_set_str(k, pass ? pass : "");
            return true;
        }
    }
    if (count >= NET_SAVED_MAX) {
        /* Drop the oldest entry and shift the rest down. */
        for (int i = 1; i < count; i++) {
            if (!net_saved_get(i, s, sizeof(s), p, sizeof(p))) { s[0] = 0; p[0] = 0; }
            char ks[16], kp[16];
            saved_key(ks, sizeof(ks), i - 1, false); saved_key(kp, sizeof(kp), i - 1, true);
            cfg_set_str(ks, s); cfg_set_str(kp, p);
        }
        count = NET_SAVED_MAX - 1;
    }
    char ks[16], kp[16];
    saved_key(ks, sizeof(ks), count, false); saved_key(kp, sizeof(kp), count, true);
    cfg_set_str(ks, ssid); cfg_set_str(kp, pass ? pass : "");
    cfg_set_u8("wifi_count", (uint8_t)(count + 1));
    return true;
}

int net_saved_current(void)
{
    if (!s_has_credentials) return -1;
    int count = net_saved_count();
    char s[65];
    for (int i = 0; i < count; i++) {
        if (net_saved_get(i, s, sizeof(s), NULL, 0) && !strcmp(s, s_sta_ssid)) return i;
    }
    return -1;
}

bool net_saved_connect(int index)
{
    char ssid[65], pass[65];
    if (!net_saved_get(index, ssid, sizeof(ssid), pass, sizeof(pass))) return false;
    cfg_set_str("wifi_ssid", ssid);
    cfg_set_str("wifi_pass", pass);
    configure_sta(ssid, pass);
    return true;
}

void net_get_ap(char *ssid, size_t ssidsz, char *pass, size_t passsz, char *ip, size_t ipsz)
{
    if (ssid) snprintf(ssid, ssidsz, "%s", s_ap_ssid);
    if (pass) snprintf(pass, passsz, "%s", s_ap_pass);
    if (ip) snprintf(ip, ipsz, "%s", s_ap_ip);
}
const char *net_ap_ssid(void) { return s_ap_ssid; }
const char *net_ap_pass(void) { return s_ap_pass; }

void net_get_sta(char *ip, size_t ipsz, bool *connected, int *rssi)
{
    if (ip) snprintf(ip, ipsz, "%s", s_sta_ip);
    if (connected) *connected = s_sta_connected;
    if (rssi) *rssi = s_sta_connected ? s_sta_rssi : 0;
}

int net_scan_list(net_ap_t *out, int max)
{
    if (!s_net_ready || !out || max <= 0) return 0;
    wifi_scan_config_t sc;
    memset(&sc, 0, sizeof(sc));
    if (esp_wifi_scan_start(&sc, true) != ESP_OK) return -1;
    uint16_t total = 0;
    esp_wifi_scan_get_ap_num(&total);
    wifi_ap_record_t recs[16];
    uint16_t n = total > 16 ? 16 : total;
    if (n) esp_wifi_scan_get_ap_records(&n, recs);
    int cnt = n > (uint16_t)max ? max : (int)n;
    for (int i = 0; i < cnt; i++) {
        snprintf(out[i].ssid, sizeof(out[i].ssid), "%s", (const char *)recs[i].ssid);
        out[i].rssi = recs[i].rssi;
        out[i].auth = (int)recs[i].authmode;
    }
    return cnt;
}

bool net_scan_json(char *buf, size_t cap)
{
    if (!s_net_ready) { snprintf(buf, cap, "{\"aps\":[],\"error\":\"wifi not ready\"}"); return false; }
    net_ap_t aps[16];
    int n = net_scan_list(aps, 16);
    if (n < 0) { snprintf(buf, cap, "{\"aps\":[],\"error\":\"scan failed\"}"); return false; }
    size_t o = (size_t)snprintf(buf, cap, "{\"aps\":[");
    for (int i = 0; i < n && o + 160 < cap; i++) {
        char name[120]; json_escape(aps[i].ssid, name, sizeof(name));
        o += (size_t)snprintf(buf + o, cap - o, "%s{\"ssid\":\"%s\",\"rssi\":%d,\"auth\":%d}",
                              i ? "," : "", name, aps[i].rssi, aps[i].auth);
    }
    snprintf(buf + o, cap - o, "]}");
    return true;
}

esp_err_t net_start(void)
{
    if (s_net_ready) return ESP_OK;
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_ap_netif = esp_netif_create_default_wifi_ap();
    s_sta_netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(s_sta_netif, "aipassport");
    esp_netif_ip_info_t apip;
    if (esp_netif_get_ip_info(s_ap_netif, &apip) == ESP_OK) esp_ip4addr_ntoa(&apip.ip, s_ap_ip, sizeof(s_ap_ip));

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    esp_wifi_set_country_code("CN", true);
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));
    esp_timer_create_args_t targs = { .callback = wifi_retry_cb, .name = "wifi_retry" };
    esp_timer_create(&targs, &s_retry_timer);

    snprintf(s_ap_ssid, sizeof(s_ap_ssid), "AIOS-Passport");
    char ap_pass[64] = "";
    bool has_ap_pass = cfg_get_str("ap_pass", "", ap_pass, sizeof(ap_pass));
    if (!has_ap_pass || strlen(ap_pass) < 8) {
        uint32_t r1 = esp_random(), r2 = esp_random();
        snprintf(ap_pass, sizeof(ap_pass), "%08x%04x", (unsigned)r1, (unsigned)(r2 & 0xffff));
        cfg_set_str("ap_pass", ap_pass);
    }
    snprintf(s_ap_pass, sizeof(s_ap_pass), "%s", ap_pass);
    wifi_config_t ap;
    memset(&ap, 0, sizeof(ap));
    snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "%s", s_ap_ssid);
    ap.ap.ssid_len = (uint8_t)strlen(s_ap_ssid);
    snprintf((char *)ap.ap.password, sizeof(ap.ap.password), "%s", s_ap_pass);
    ap.ap.channel = 1;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.max_connection = 2;
    ap.ap.pmf_cfg.required = false;

    char saved_ssid[65] = "", saved_pass[65] = "";
    cfg_get_str("wifi_ssid", "", saved_ssid, sizeof(saved_ssid));
    cfg_get_str("wifi_pass", "", saved_pass, sizeof(saved_pass));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    if (saved_ssid[0]) {
        wifi_config_t sta; memset(&sta, 0, sizeof(sta));
        snprintf((char *)sta.sta.ssid, sizeof(sta.sta.ssid), "%s", saved_ssid);
        snprintf((char *)sta.sta.password, sizeof(sta.sta.password), "%s", saved_pass);
        sta.sta.threshold.authmode = saved_pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
        sta.sta.pmf_cfg.capable = true;
        sta.sta.pmf_cfg.required = false;
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
        snprintf(s_sta_ssid, sizeof(s_sta_ssid), "%s", saved_ssid);
        snprintf(s_sta_pass, sizeof(s_sta_pass), "%s", saved_pass);
        s_has_credentials = true;
        net_saved_add(saved_ssid, saved_pass);
    }
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);
    s_net_ready = true;
    ESP_LOGI(TAG, "WiFi AP %s ready", s_ap_ssid);
    return ESP_OK;
}

/* ------------------------------ HTTP handlers -------------------------- */
static esp_err_t h_index(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, web_index_html, web_index_html_len);
}

static esp_err_t h_list(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char path[512];
    if (!get_param(req, "path", path, sizeof(path))) snprintf(path, sizeof(path), "/");
    char norm[512];
    if (!files_resolve("/", path, norm, sizeof(norm)) || !files_is_dir(norm)) return send_json(req, "{\"entries\":[],\"error\":\"bad path\"}");
    file_entry_t *ents = malloc(sizeof(file_entry_t) * 64);
    char *buf = malloc(16384);
    if (!ents || !buf) { free(ents); free(buf); return send_json(req, "{\"entries\":[],\"error\":\"oom\"}"); }
    int n = files_list(norm, ents, 64);
    size_t o = 0; char ep[300], en[300];
    json_escape(norm, ep, sizeof(ep));
    o += (size_t)snprintf(buf + o, 16384 - o, "{\"path\":\"%s\",\"entries\":[", ep);
    for (int i = 0; i < n && o + 500 < 16384; i++) {
        json_escape(ents[i].name, en, sizeof(en));
        o += (size_t)snprintf(buf + o, 16384 - o, "%s{\"name\":\"%s\",\"dir\":%s,\"size\":%u}",
                              i ? "," : "", en, ents[i].is_dir ? "true" : "false", (unsigned)ents[i].size);
    }
    snprintf(buf + o, 16384 - o, "]}");
    esp_err_t err = send_json(req, buf);
    free(ents); free(buf);
    return err;
}

static esp_err_t h_download(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char path[512], norm[512], vp[600];
    if (!get_param(req, "path", path, sizeof(path)) || !files_resolve("/", path, norm, sizeof(norm)) || !files_path(norm, vp, sizeof(vp))) return send_text(req, "ERR: bad path");
    if (files_is_dir(norm)) return send_text(req, "ERR: is a directory");
    FILE *f = fopen(vp, "rb");
    if (!f) return send_text(req, "ERR: cannot open");
    long sz = files_size(norm);
    if (sz < 0) { fclose(f); return send_text(req, "ERR: stat failed"); }
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char buf[1024]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (httpd_resp_send_chunk(req, buf, (ssize_t)n) != ESP_OK) break;
    }
    fclose(f);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

static esp_err_t h_write(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char path[512], norm[512], err[128] = "";
    if (!get_param(req, "path", path, sizeof(path)) || !files_resolve("/", path, norm, sizeof(norm)) || !strcmp(norm, "/")) return send_text(req, "ERR: bad path");
    if (recv_body_to_file(req, norm, 1024 * 1024, err, sizeof(err)) != ESP_OK) return send_text(req, err);
    return send_text(req, "OK");
}

static esp_err_t h_mkdir(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char path[512], norm[512];
    if (!get_param(req, "path", path, sizeof(path)) || !files_resolve("/", path, norm, sizeof(norm))) return send_text(req, "ERR: bad path");
    return send_text(req, files_mkdir_p(norm) ? "OK" : "ERR: mkdir failed");
}

static esp_err_t h_delete(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char path[512], norm[512];
    if (!get_param(req, "path", path, sizeof(path)) || !files_resolve("/", path, norm, sizeof(norm)) || !strcmp(norm, "/")) return send_text(req, "ERR: bad path");
    return send_text(req, files_delete(norm) ? "OK" : "ERR: delete failed");
}

static esp_err_t h_rename(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char path[512], to[512], fromn[512], ton[512];
    if (!get_param(req, "path", path, sizeof(path)) || !get_param(req, "to", to, sizeof(to)) ||
        !files_resolve("/", path, fromn, sizeof(fromn)) || !files_resolve("/", to, ton, sizeof(ton))) return send_text(req, "ERR: bad path");
    return send_text(req, files_rename(fromn, ton) ? "OK" : "ERR: rename failed");
}

static esp_err_t h_status(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    bool connected = s_sta_connected; int rssi = s_sta_connected ? s_sta_rssi : 0;
    uint64_t total = 0, freeb = 0; files_usage(&total, &freeb);
    char ap_ssid[100], ap_pass[100], sta_ip[64], sta_ssid[100], buf[1400];
    json_escape(s_ap_ssid, ap_ssid, sizeof(ap_ssid)); json_escape(s_ap_pass, ap_pass, sizeof(ap_pass)); json_escape(s_sta_ip, sta_ip, sizeof(sta_ip)); json_escape(s_sta_ssid, sta_ssid, sizeof(sta_ssid));
    snprintf(buf, sizeof(buf),
        "{\"ap_ssid\":\"%s\",\"ap_pass\":\"%s\",\"ap_ip\":\"%s\",\"sta_ip\":\"%s\",\"sta_ssid\":\"%s\",\"sta_connected\":%s,\"rssi\":%d,"
        "\"heap\":%u,\"uptime\":%lld,\"storage_total\":%llu,\"storage_free\":%llu,\"version\":\"1.1.1\",\"ds_key\":%s,\"render_ms\":%u,"
        "\"volume\":%u,\"brightness\":%u,\"autolock\":%u,\"battery\":%d,"
        "\"hint\":\"浏览器打开 http://%s 管理文件与脚本\"}",
        ap_ssid, ap_pass, s_ap_ip, sta_ip, sta_ssid, connected ? "true" : "false", rssi,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (long long)(esp_timer_get_time() / 1000000),
        (unsigned long long)total, (unsigned long long)freeb, ds_has_key() ? "true" : "false", (unsigned)ui_last_render_ms(),
        (unsigned)aios_volume_get(), (unsigned)aios_brightness_get(), (unsigned)aios_autolock_get(), battery_soc(), s_ap_ip);
    return send_json(req, buf);
}

static esp_err_t h_scan(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char *buf = malloc(4096);
    if (!buf) return send_json(req, "{\"aps\":[],\"error\":\"oom\"}");
    net_scan_json(buf, 4096);
    esp_err_t err = send_json(req, buf);
    free(buf);
    return err;
}

static esp_err_t h_time(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char v[32];
    if (!get_param(req, "epoch", v, sizeof(v))) return send_text(req, "ERR: missing epoch");
    time_set_epoch((time_t)strtoll(v, NULL, 10));
    return send_text(req, "OK");
}

static esp_err_t h_wifi(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char ssid[65], pass[65];
    if (!get_param(req, "ssid", ssid, sizeof(ssid))) ssid[0] = 0;
    if (!get_param(req, "pass", pass, sizeof(pass))) pass[0] = 0;
    if (strlen(ssid) > 32 || strlen(pass) > 64) return send_text(req, "ERR: too long");
    cfg_set_str("wifi_ssid", ssid);
    cfg_set_str("wifi_pass", pass);
    if (ssid[0]) net_saved_add(ssid, pass);
    configure_sta(ssid, pass);
    return send_text(req, "OK");
}

static esp_err_t h_key(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char k[24];
    if (!get_param(req, "k", k, sizeof(k))) return send_text(req, "ERR: missing k");
    input_event_t ev;
    if (!strcmp(k, "up")) ev = INPUT_UP;
    else if (!strcmp(k, "down")) ev = INPUT_DOWN;
    else if (!strcmp(k, "ok")) ev = INPUT_OK;
    else if (!strcmp(k, "ok_long")) ev = INPUT_OK_LONG;
    else if (!strcmp(k, "up_long")) ev = INPUT_UP_LONG;
    else if (!strcmp(k, "down_long")) ev = INPUT_DOWN_LONG;
    else if (!strcmp(k, "home")) ev = INPUT_HOME;
    else return send_text(req, "ERR: bad key");
    input_post(ev);
    return send_text(req, "OK");
}

static esp_err_t h_run_common(httpd_req_t *req, const char *script)
{
    char *out = malloc(12288);
    if (!out) return send_text(req, "out of memory");
    bool rb = false;
    shell_run(script, out, 12288, &rb);
    esp_err_t err = send_text(req, out);
    free(out);
    if (rb) sys_reboot_later(500);
    return err;
}

static esp_err_t h_run(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    return shell_disabled(req);
    size_t len = req->content_len;
    if (len > 16384) return send_text(req, "ERR: script too large");
    char *script = malloc(len + 1);
    if (!script) return send_text(req, "ERR: out of memory");
    size_t got = 0;
    while (got < len) {
        int n = httpd_req_recv(req, script + got, (int)(len - got));
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) { free(script); return send_text(req, "ERR: receive failed"); }
        got += (size_t)n;
    }
    script[len] = 0;
    esp_err_t err = h_run_common(req, script);
    free(script);
    return err;
}

static esp_err_t h_run_file(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    return shell_disabled(req);
    char path[512], norm[512];
    if (!get_param(req, "path", path, sizeof(path)) || !files_resolve("/", path, norm, sizeof(norm))) return send_text(req, "ERR: bad path");
    char *out = malloc(12288);
    if (!out) return send_text(req, "out of memory");
    bool rb = false;
    if (!files_exists(norm)) { free(out); return send_text(req, "ERR: file not found"); }
    shell_run_file(norm, out, 12288, &rb);
    esp_err_t err = send_text(req, out);
    free(out);
    if (rb) sys_reboot_later(500);
    return err;
}

static esp_err_t h_apps(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    wo_app_t *apps = malloc(sizeof(wo_app_t) * 32);
    char *buf = malloc(8192);
    if (!apps || !buf) { free(apps); free(buf); return send_json(req, "{\"apps\":[],\"error\":\"oom\"}"); }
    int n = wo_scan_installed(apps, 32);
    size_t o = (size_t)snprintf(buf, 8192, "{\"apps\":[");
    for (int i = 0; i < n && o + 400 < 8192; i++) {
        char nm[200], id[120], ver[80];
        json_escape(apps[i].name, nm, sizeof(nm)); json_escape(apps[i].id, id, sizeof(id)); json_escape(apps[i].version, ver, sizeof(ver));
        o += (size_t)snprintf(buf + o, 8192 - o, "%s{\"id\":\"%s\",\"name\":\"%s\",\"version\":\"%s\"}",
                              i ? "," : "", id, nm, ver);
    }
    snprintf(buf + o, 8192 - o, "]}");
    esp_err_t err = send_json(req, buf);
    free(apps); free(buf);
    return err;
}

static esp_err_t h_install(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char name[128], err[128] = "";
    if (!get_param(req, "name", name, sizeof(name)) || !wo_is_wo(name) || strchr(name, '/') || strchr(name, '\\')) return send_text(req, "ERR: package name must be *.wo");
    files_mkdir_p("/packages");
    char logical[256];
    snprintf(logical, sizeof(logical), "/packages/%s", name);
    if (recv_body_to_file(req, logical, 1024 * 1024, err, sizeof(err)) != ESP_OK) return send_text(req, err);
    char msg[300] = "";
    if (!wo_install(logical, msg, sizeof(msg))) return send_text(req, msg);
    char out[400]; snprintf(out, sizeof(out), "安装成功：%s\n", msg);
    return send_text(req, out);
}

static esp_err_t h_install_local(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char path[512], norm[512];
    if (!get_param(req, "path", path, sizeof(path)) || !files_resolve("/", path, norm, sizeof(norm))) return send_text(req, "ERR: bad path");
    char msg[300] = "";
    bool ok = wo_install(norm, msg, sizeof(msg));
    char out[400]; snprintf(out, sizeof(out), "%s%s", ok ? "安装成功：" : "", msg);
    return send_text(req, out);
}

static esp_err_t h_run_app(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    return shell_disabled(req);
    char id[64];
    if (!get_param(req, "id", id, sizeof(id))) return send_text(req, "ERR: missing id");
    wo_app_t *apps = malloc(sizeof(wo_app_t) * 32);
    if (!apps) return send_text(req, "ERR: out of memory");
    int n = wo_scan_installed(apps, 32);
    for (int i = 0; i < n; i++) {
        if (!strcmp(apps[i].id, id)) {
            char path[256];
            snprintf(path, sizeof(path), "/apps/%s/%s", apps[i].id, apps[i].entry);
            if (!files_exists(path)) { free(apps); return send_text(req, "ERR: app entry missing"); }
            char *out = malloc(12288);
            if (!out) { free(apps); return send_text(req, "ERR: out of memory"); }
            bool rb = false;
            char cwd_before[4] = "/";
            shell_run_file(path, out, 12288, &rb);
            esp_err_t err = send_text(req, out);
            free(out); free(apps);
            if (rb) sys_reboot_later(500);
            (void)cwd_before;
            return err;
        }
    }
    free(apps);
    return send_text(req, "ERR: app not found");
}

static esp_err_t h_screenshot(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    const char *path = "/.screenshot.rgb";
    if (!ui_capture_screen_to_file(path)) return send_text(req, "ERR: screenshot failed");
    char vp[600];
    if (!files_path(path, vp, sizeof(vp))) return send_text(req, "ERR: path");
    FILE *f = fopen(vp, "rb");
    if (!f) return send_text(req, "ERR: cannot open screenshot");
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"aios_screenshot.rgb\"");
    char buf[1024]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) if (httpd_resp_send_chunk(req, buf, (ssize_t)n) != ESP_OK) break;
    fclose(f);
    unlink(vp);
    httpd_resp_send_chunk(req, NULL, 0);
    (void)sz;
    return ESP_OK;
}

static char *read_text_body(httpd_req_t *req, size_t maxlen, size_t *out_len)
{
    if (req->content_len > maxlen) return NULL;
    char *buf = malloc(req->content_len + 1);
    if (!buf) return NULL;
    size_t got = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, buf + got, (int)(req->content_len - got));
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) { free(buf); return NULL; }
        got += (size_t)n;
    }
    buf[got] = 0;
    if (out_len) *out_len = got;
    return buf;
}

static esp_err_t h_ds_key(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    size_t len = 0;
    char *body = read_text_body(req, 512, &len);
    if (!body) return send_text(req, "ERR: body too large");
    bool ok = ds_set_key(body);
    free(body);
    return send_text(req, ok ? "OK" : "ERR");
}

static esp_err_t h_ds_chat(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    size_t len = 0;
    char *body = read_text_body(req, 1024, &len);
    if (!body) return send_text(req, "ERR: 内容过长");
    char *reply = malloc(3072);
    char err[256] = "";
    if (!reply) { free(body); return send_text(req, "ERR: 内存不足"); }
    bool ok = ds_chat(body, reply, 3072, err, sizeof(err));
    free(body);
    esp_err_t ret;
    if (ok) ret = send_text(req, reply);
    else { char out[320]; snprintf(out, sizeof(out), "ERR: %s", err); ret = send_text(req, out); }
    free(reply);
    return ret;
}

static esp_err_t h_ds_history(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char *buf = malloc(9000);
    if (!buf) return send_text(req, "ERR: oom");
    size_t len = 0;
    ds_history_text(buf, 9000, &len);
    esp_err_t ret = send_text(req, buf);
    free(buf);
    return ret;
}

static esp_err_t h_ds_clear(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    ds_history_clear();
    return send_text(req, "OK");
}
static esp_err_t h_ds_clear_key(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    bool ok = ds_set_key("");
    return send_text(req, ok ? "OK" : "ERR");
}

static esp_err_t h_ds_selftest(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    char mode[16] = "tts", err[200] = "";
    get_param(req, "mode", mode, sizeof(mode));
    if (!strcmp(mode, "tts")) {
        bool ok = ds_tts_to_file("你好，这是语音测试。", "/system/tts_test.wav", err, sizeof(err));
        long sz = files_size("/system/tts_test.wav");
        char out[320];
        snprintf(out, sizeof(out), "TTS %s bytes=%ld err=%s", ok ? "OK" : "FAIL", sz, err);
        return send_text(req, out);
    }
    if (!strcmp(mode, "asr")) {
        char txt[512] = "";
        bool ok = ds_asr_file("/system/tts_test.wav", txt, sizeof(txt), err, sizeof(err));
        char out[700];
        snprintf(out, sizeof(out), "ASR %s text=%s err=%s", ok ? "OK" : "FAIL", txt, err);
        return send_text(req, out);
    }
    return send_text(req, "ERR: mode=tts|asr");
}


static esp_err_t h_ds_voicetest(httpd_req_t *req)
{
    if (!require_auth(req)) return ESP_FAIL;
    ui_open_deepseek_external();
    bool ok = ds_voice_test_start("/system/tts_test.wav");
    return send_text(req, ok ? "VOICE TEST STARTED" : "ERR: voice test not started (busy, missing key or missing /system/tts_test.wav)");
}

static const httpd_uri_t s_uris[] = {
    { .uri = "/", .method = HTTP_GET, .handler = h_index },
    { .uri = "/api/list", .method = HTTP_GET, .handler = h_list },
    { .uri = "/api/download", .method = HTTP_GET, .handler = h_download },
    { .uri = "/api/status", .method = HTTP_GET, .handler = h_status },
    { .uri = "/api/scan", .method = HTTP_GET, .handler = h_scan },
    { .uri = "/api/apps", .method = HTTP_GET, .handler = h_apps },
    { .uri = "/api/screenshot", .method = HTTP_GET, .handler = h_screenshot },
    { .uri = "/api/write", .method = HTTP_POST, .handler = h_write },
    { .uri = "/api/mkdir", .method = HTTP_POST, .handler = h_mkdir },
    { .uri = "/api/delete", .method = HTTP_POST, .handler = h_delete },
    { .uri = "/api/rename", .method = HTTP_POST, .handler = h_rename },
    { .uri = "/api/run", .method = HTTP_POST, .handler = h_run },
    { .uri = "/api/run_file", .method = HTTP_POST, .handler = h_run_file },
    { .uri = "/api/install", .method = HTTP_POST, .handler = h_install },
    { .uri = "/api/install_local", .method = HTTP_POST, .handler = h_install_local },
    { .uri = "/api/run_app", .method = HTTP_POST, .handler = h_run_app },
    { .uri = "/api/time", .method = HTTP_POST, .handler = h_time },
    { .uri = "/api/wifi", .method = HTTP_POST, .handler = h_wifi },
    { .uri = "/api/key", .method = HTTP_POST, .handler = h_key },
    { .uri = "/api/deepseek/key", .method = HTTP_POST, .handler = h_ds_key },
    { .uri = "/api/deepseek/chat", .method = HTTP_POST, .handler = h_ds_chat },
    { .uri = "/api/deepseek/history", .method = HTTP_GET, .handler = h_ds_history },
    { .uri = "/api/deepseek/clear", .method = HTTP_POST, .handler = h_ds_clear },
    { .uri = "/api/deepseek/clear_key", .method = HTTP_POST, .handler = h_ds_clear_key },
    { .uri = "/api/deepseek/selftest", .method = HTTP_GET, .handler = h_ds_selftest },
    { .uri = "/api/deepseek/voicetest", .method = HTTP_POST, .handler = h_ds_voicetest },
};

esp_err_t web_start(void)
{
    if (s_httpd) return ESP_OK;
    (void)web_admin_pin();
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 16384;
    cfg.max_uri_handlers = 32;
    cfg.max_open_sockets = 3;
    cfg.lru_purge_enable = true;
    cfg.server_port = 80;
    esp_err_t err = httpd_start(&s_httpd, &cfg);
    if (err != ESP_OK) { ESP_LOGE(TAG, "httpd_start: %s", esp_err_to_name(err)); return err; }
    for (size_t i = 0; i < sizeof(s_uris)/sizeof(s_uris[0]); i++) {
        err = httpd_register_uri_handler(s_httpd, &s_uris[i]);
        if (err != ESP_OK) ESP_LOGW(TAG, "register %s failed: %s", s_uris[i].uri, esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "HTTP API on port 80");
    return ESP_OK;
}
