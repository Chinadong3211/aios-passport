#include "ui.h"
#include "display.h"
#include "input.h"
#include "icons.h"
#include "fonts.h"
#include "files.h"
#include "wo.h"
#include "shell.h"
#include "config.h"
#include "battery.h"
#include "web.h"
#include "deepseek.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_random.h"
#include "bsp/bsp_audio.h"
#include <math.h>
#include "esp_chip_info.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <ctype.h>
#include <time.h>
#include <unistd.h>

static const char *TAG = "ui";

#define RGB565(r,g,b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define C_BG       RGB565(8,12,23)
#define C_BAR      RGB565(5,8,16)
#define C_TEXT     RGB565(242,246,255)
#define C_DIM      RGB565(139,156,186)
#define C_ACCENT   RGB565(102,184,255)
#define C_SEL      RGB565(24,52,92)
#define C_CARD     RGB565(15,24,44)
#define C_LINE     RGB565(28,42,68)
#define C_BLACK    RGB565(0,0,0)
#define C_WHITE    RGB565(255,255,255)

enum {
    APP_FILES = 0, APP_SETTINGS, APP_TERM, APP_SCRIPTS, APP_INSTALLER, APP_WALLPAPER,
    APP_WEB, APP_NOTES, APP_CLOCK, APP_TIMER, APP_CALENDAR, APP_SYSTEM, APP_ABOUT,
    APP_HELP, APP_REBOOT, APP_FIRMWARE, APP_APPS, APP_WIFI, APP_SCREEN, APP_LOGS,
    APP_DEEPSEEK,
    APP_T_DECIBEL, APP_T_STOPWATCH, APP_T_CALC, APP_T_UNIT, APP_T_RANDOM,
    APP_T_PASSWORD, APP_T_DAYS, APP_T_WORLD, APP_T_POMODORO, APP_T_HEAP,
    APP_T_STORAGE, APP_T_KEYTEST, APP_T_SCREENTEST, APP_T_AUDIOTEST, APP_T_PALETTE,
    APP_T_NETWORK, APP_T_RUNTIME, APP_T_FILESTAT, APP_T_CLEAN, APP_T_DIAG,
    APP_G_SNAKE, APP_G_2048, APP_G_BREAKOUT, APP_G_GUESS, APP_G_RPS,
    APP_G_TICTACTOE, APP_G_MINES, APP_G_TETRIS, APP_G_SHOOTER, APP_G_PONG,
    APP_G_MEMORY, APP_G_SLIDE, APP_G_REACTION, APP_G_WHACK, APP_G_GOMOKU,
    APP_G_HIGHLOW, APP_G_WHEEL, APP_G_RHYTHM, APP_G_CATCH, APP_G_DODGE,
    APP_COUNT
};
#define APP_TOOL_FIRST APP_T_DECIBEL
#define APP_TOOL_LAST  APP_T_DIAG
#define APP_GAME_FIRST APP_G_SNAKE
#define APP_GAME_LAST  APP_G_DODGE

typedef enum { UI_HOME, UI_LIST, UI_TEXT, UI_CLOCK, UI_TIMER, UI_CALENDAR, UI_REBOOT, UI_SCREEN, UI_FOLDER, UI_NETWORKS, UI_DEEPSEEK, UI_LOCK, UI_MINIAPP } ui_mode_t;
typedef enum { IK_NORMAL = 0, IK_DIR, IK_PARENT, IK_SH, IK_WO, IK_APP, IK_WALLPAPER, IK_SETTING, IK_HEADER } item_kind_t;

typedef struct {
    char label[128];
    char value[192];
    uint8_t kind;
    bool is_dir;
    uint32_t size;
} ui_item_t;

#define UI_MAX_ITEMS 20
#define UI_TEXT_CAP 6144
typedef struct {
    ui_mode_t mode;
    int app;
    int home_sel;
    ui_item_t items[UI_MAX_ITEMS];
    int nitems;
    int sel, scroll;
    int home_page;
    int folder;
    int folder_sel;
    int folder_scroll;
    int ds_scroll;
    bool lock_clock;
    bool volume_edit;
    bool center_text;
    int bat_soc;
    uint32_t min_heap;
    int64_t last_active_us;
    char cwd[256];
    char title[64];
    char text[UI_TEXT_CAP];
    int text_scroll;
    ui_mode_t return_mode;
    int return_app;
    int64_t timer_start_us, timer_acc_us;
    bool timer_running;
    int month_offset;
    int screen_idx;
    char wallpaper[64];
    int last_minute;
} ui_state_t;

#define HOME_PAGE_COUNT 2
#define HOME_FOLDER_COUNT 4
#define HOME_PAGE_MAX 12
#define FOLDER_MAX_APPS 20
typedef struct { int app; int folder; } home_cell_t;
static const home_cell_t home_page_items[HOME_PAGE_COUNT][HOME_PAGE_MAX] = {
    { {APP_FILES,-1}, {APP_SETTINGS,-1}, {APP_TERM,-1}, {APP_SCRIPTS,-1},
      {APP_INSTALLER,-1}, {APP_WALLPAPER,-1}, {APP_WEB,-1}, {APP_NOTES,-1},
      {-1,0}, {-1,1}, {-1,2}, {-1,3} },
    { {APP_REBOOT,-1}, {APP_APPS,-1}, {APP_WIFI,-1}, {APP_LOGS,-1}, {APP_DEEPSEEK,-1} },
};
static const int home_page_counts[HOME_PAGE_COUNT] = { 12, 5 };
static const char *folder_names[HOME_FOLDER_COUNT] = { "工具", "设备", "实用", "游戏" };
static const int folder_counts[HOME_FOLDER_COUNT] = { 4, 4, 20, 20 };
static const int folder_apps[HOME_FOLDER_COUNT][FOLDER_MAX_APPS] = {
    { APP_CLOCK, APP_TIMER, APP_CALENDAR, APP_SCREEN },
    { APP_SYSTEM, APP_ABOUT, APP_HELP, APP_FIRMWARE },
    { APP_T_DECIBEL, APP_T_STOPWATCH, APP_T_CALC, APP_T_UNIT, APP_T_RANDOM,
      APP_T_PASSWORD, APP_T_DAYS, APP_T_WORLD, APP_T_POMODORO, APP_T_HEAP,
      APP_T_STORAGE, APP_T_KEYTEST, APP_T_SCREENTEST, APP_T_AUDIOTEST, APP_T_PALETTE,
      APP_T_NETWORK, APP_T_RUNTIME, APP_T_FILESTAT, APP_T_CLEAN, APP_T_DIAG },
    { APP_G_SNAKE, APP_G_2048, APP_G_BREAKOUT, APP_G_GUESS, APP_G_RPS,
      APP_G_TICTACTOE, APP_G_MINES, APP_G_TETRIS, APP_G_SHOOTER, APP_G_PONG,
      APP_G_MEMORY, APP_G_SLIDE, APP_G_REACTION, APP_G_WHACK, APP_G_GOMOKU,
      APP_G_HIGHLOW, APP_G_WHEEL, APP_G_RHYTHM, APP_G_CATCH, APP_G_DODGE },
};

static void mini_exit(int app);
static ui_state_t ui;
static SemaphoreHandle_t s_ui_lock;
static uint16_t s_strip[2][AIOS_W * AIOS_STRIP_H];
static bool s_ui_ready;
static int64_t s_last_periodic;

typedef struct { uint16_t *buf; int y0, h; } Canvas;

static inline void put_px(Canvas *c, int x, int y, uint16_t col)
{
    if (x < 0 || x >= AIOS_W || y < c->y0 || y >= c->y0 + c->h) return;
    uint16_t sw = (uint16_t)((col >> 8) | (col << 8));
    c->buf[(y - c->y0) * AIOS_W + x] = sw;
}

static void fill_rect(Canvas *c, int x, int y, int w, int h, uint16_t col)
{
    int x0 = x < 0 ? 0 : x, y0 = y < c->y0 ? c->y0 : y;
    int x1 = x + w > AIOS_W ? AIOS_W : x + w, y1 = y + h > c->y0 + c->h ? c->y0 + c->h : y + h;
    uint16_t sw = (uint16_t)((col >> 8) | (col << 8));
    for (int yy = y0; yy < y1; yy++) {
        uint16_t *row = c->buf + (yy - c->y0) * AIOS_W;
        for (int xx = x0; xx < x1; xx++) row[xx] = sw;
    }
}

static bool in_round(int x, int y, int rx, int ry, int rw, int rh, int r)
{
    if (x < rx || y < ry || x >= rx + rw || y >= ry + rh) return false;
    int dx = 0, dy = 0;
    if (x < rx + r) dx = rx + r - 1 - x; else if (x >= rx + rw - r) dx = x - (rx + rw - r);
    if (y < ry + r) dy = ry + r - 1 - y; else if (y >= ry + rh - r) dy = y - (ry + rh - r);
    return dx * dx + dy * dy <= r * r;
}

static void outline_round_rect(Canvas *c, int x, int y, int w, int h, int r, int thick, uint16_t col)
{
    int yy0 = y < c->y0 ? c->y0 : y;
    int yy1 = y + h > c->y0 + c->h ? c->y0 + c->h : y + h;
    for (int yy = yy0; yy < yy1; yy++) for (int xx = x; xx < x + w; xx++) {
        if (in_round(xx, yy, x, y, w, h, r) &&
            !in_round(xx, yy, x + thick, y + thick, w - 2 * thick, h - 2 * thick, r > thick ? r - thick : 0))
            put_px(c, xx, yy, col);
    }
}

static void fill_round_rect(Canvas *c, int x, int y, int w, int h, int r, uint16_t col)
{
    int y0 = y < c->y0 ? c->y0 : y;
    int y1 = y + h > c->y0 + c->h ? c->y0 + c->h : y + h;
    uint16_t sw = (uint16_t)((col >> 8) | (col << 8));
    for (int yy = y0; yy < y1; yy++) {
        int xl = x, xr = x + w - 1;
        while (xl <= xr && !in_round(xl, yy, x, y, w, h, r)) xl++;
        while (xr >= xl && !in_round(xr, yy, x, y, w, h, r)) xr--;
        if (xl > xr) continue;
        if (xl < 0) xl = 0;
        if (xr >= AIOS_W) xr = AIOS_W - 1;
        uint16_t *row = c->buf + (yy - c->y0) * AIOS_W;
        for (int xx = xl; xx <= xr; xx++) row[xx] = sw;
    }
}

static void draw_mini_icon(Canvas *c, int app, int x, int y, int size)
{
    if (y + size <= c->y0 || y >= c->y0 + c->h || x >= AIOS_W || x + size <= 0) return;
    for (int yy = 0; yy < size; yy++) {
        int dy = y + yy;
        if (dy < c->y0 || dy >= c->y0 + c->h) continue;
        int sy = yy * 32 / size;
        uint32_t mask = app_icon_mask[app][sy];
        uint16_t *dst = c->buf + (dy - c->y0) * AIOS_W;
        for (int xx = 0; xx < size; xx++) {
            int dx = x + xx;
            if (dx < 0 || dx >= AIOS_W) continue;
            int sx = xx * 32 / size;
            if (mask & (1u << (31 - sx))) {
                uint16_t col = app_icon_rgb[app][sy * 32 + sx];
                dst[dx] = (uint16_t)((col >> 8) | (col << 8));
            }
        }
    }
}

static void draw_folder_icon(Canvas *c, int folder, int x, int y, int size)
{
    int r = size >= 34 ? 9 : 7;
    fill_round_rect(c, x, y, size, size, r, RGB565(40, 52, 78));
    outline_round_rect(c, x, y, size, size, r, 1, RGB565(105, 130, 170));
    int s = (size - 8) / 2;
    if (s < 8) s = 8;
    for (int k = 0; k < 4; k++) {
        int app = folder_apps[folder][k];
        int ix = x + 3 + (k % 2) * (s + 2);
        int iy = y + 3 + (k / 2) * (s + 2);
        draw_mini_icon(c, app, ix, iy, s);
    }
}

static int utf8_get(const char **pp)
{
    const unsigned char *p = (const unsigned char *)*pp;
    unsigned c = *p;
    if (!c) return 0;
    if (c < 0x80) { *pp = (const char *)(p + 1); return (int)c; }
    int need = 0; unsigned cp = 0;
    if ((c & 0xE0) == 0xC0) { need = 1; cp = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { need = 2; cp = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { need = 3; cp = c & 0x07; }
    else { *pp = (const char *)(p + 1); return '?'; }
    for (int i = 0; i < need; i++) {
        if ((p[1 + i] & 0xC0) != 0x80) { *pp = (const char *)(p + 1); return '?'; }
        cp = (cp << 6) | (p[1 + i] & 0x3F);
    }
    *pp = (const char *)(p + 1 + need);
    return (int)cp;
}

static int glyph_width(int cp, int scale)
{
    if (cp < 128) return 8 * scale;
    return 16 * scale;
}

/* Draws one Unicode glyph with its top-left at x,y (the 16px line box). */
static int draw_glyph(Canvas *c, int x, int y, int cp, uint16_t col, int scale)
{
    if (cp < 32) return 0;
    uint16_t sw = (uint16_t)((col >> 8) | (col << 8));
    if (cp < 128) {
        const uint8_t *g = font_ascii_8x12[cp - 32];
        int oy = y + 2 * scale;
        for (int r = 0; r < 12; r++) {
            int py = oy + r * scale;
            if (py + scale <= c->y0 || py >= c->y0 + c->h) continue;
            uint8_t bits = g[r];
            if (!bits) continue;
            for (int b = 0; b < 8; b++) {
                if (!(bits & (1 << (7 - b)))) continue;
                int px = x + b * scale;
                for (int dy = 0; dy < scale; dy++) {
                    int yy = py + dy;
                    if (yy < c->y0 || yy >= c->y0 + c->h) continue;
                    uint16_t *row = c->buf + (yy - c->y0) * AIOS_W;
                    int x0 = px < 0 ? 0 : px, x1 = px + scale > AIOS_W ? AIOS_W : px + scale;
                    for (int xx = x0; xx < x1; xx++) row[xx] = sw;
                }
            }
        }
        return 8 * scale;
    }
    int idx = font_cjk_lookup((uint32_t)cp);
    if (idx < 0) return draw_glyph(c, x, y, '?', col, scale);
    for (int r = 0; r < 16; r++) {
        int py = y + r * scale;
        if (py + scale <= c->y0 || py >= c->y0 + c->h) continue;
        uint16_t rowbits = (uint16_t)((font_cjk_bits[idx][r * 2] << 8) | font_cjk_bits[idx][r * 2 + 1]);
        if (!rowbits) continue;
        for (int b = 0; b < 16; b++) {
            if (!(rowbits & (1 << (15 - b)))) continue;
            int px = x + b * scale;
            for (int dy = 0; dy < scale; dy++) {
                int yy = py + dy;
                if (yy < c->y0 || yy >= c->y0 + c->h) continue;
                uint16_t *row = c->buf + (yy - c->y0) * AIOS_W;
                int x0 = px < 0 ? 0 : px, x1 = px + scale > AIOS_W ? AIOS_W : px + scale;
                for (int xx = x0; xx < x1; xx++) row[xx] = sw;
            }
        }
    }
    return 16 * scale;
}

static int text_width(const char *text, int scale);

static int draw_text(Canvas *c, int x, int y, const char *text, uint16_t col, int scale)
{
    const char *p = text ? text : "";
    int x0 = x;
    if (!p[0]) return 0;
    /* The strip renderer calls every draw routine for every 8-row strip.
       Skip glyph bit work entirely when the text line is outside this strip. */
    if (y + 16 * scale <= c->y0 || y >= c->y0 + c->h) return 0;
    if (x >= AIOS_W) return 0;
    while (*p) {
        int cp = utf8_get(&p);
        if (!cp || cp == '\n' || cp == '\r') break;
        if (cp == '\t') { x += 4 * 8 * scale; continue; }
        int adv = glyph_width(cp, scale);
        if (x >= AIOS_W) break;
        draw_glyph(c, x, y, cp, col, scale);
        x += adv;
    }
    return x - x0;
}

static int text_width(const char *text, int scale)
{
    const char *p = text ? text : "";
    int w = 0;
    while (*p) {
        int cp = utf8_get(&p);
        if (!cp || cp == '\n' || cp == '\r') break;
        if (cp == '\t') w += 32 * scale; else w += glyph_width(cp, scale);
    }
    return w;
}

static void draw_text_center(Canvas *c, int cx, int y, const char *text, uint16_t col, int scale)
{
    int w = text_width(text, scale);
    draw_text(c, cx - w / 2, y, text, col, scale);
}

static void draw_shadow_center(Canvas *c, int cx, int y, const char *text, uint16_t col)
{
    int w = text_width(text, 1);
    int x = cx - w / 2;
    draw_text(c, x + 1, y + 1, text, C_BLACK, 1);
    draw_text(c, x, y, text, col, 1);
}

static void draw_page_title(Canvas *c, const char *title, const char *right)
{
    fill_round_rect(c, 7, 24, 3, 10, 1, C_ACCENT);
    draw_text(c, 15, 20, title ? title : "", C_TEXT, 1);
    if (right && right[0]) draw_text(c, AIOS_W - 10 - text_width(right, 1), 20, right, C_DIM, 1);
    fill_rect(c, 12, 43, AIOS_W - 24, 1, C_LINE);
}

static int wrap_line_count(const char *text, int width, int scale)
{
    const char *p = text ? text : "";
    int lines = 1, x = 0;
    while (*p) {
        int cp = utf8_get(&p);
        if (!cp) break;
        if (cp == '\r') continue;
        if (cp == '\n') { lines++; x = 0; continue; }
        if (cp == '\t') cp = ' ';
        int w = glyph_width(cp, scale);
        if (x + w > width && x > 0) { lines++; x = 0; }
        x += w;
    }
    return lines;
}

static int draw_wrapped(Canvas *c, int x, int y, int width, const char *text, uint16_t col,
                        int scale, int line_h, int first_line, int max_lines)
{
    const char *p = text ? text : "";
    int line = 0, cx = 0;
    while (*p) {
        int cp = utf8_get(&p);
        if (!cp) break;
        if (cp == '\r') continue;
        if (cp == '\n') { line++; cx = 0; continue; }
        if (cp == '\t') cp = ' ';
        int w = glyph_width(cp, scale);
        if (cx + w > width && cx > 0) { line++; cx = 0; }
        if (line >= first_line && line < first_line + max_lines)
            draw_glyph(c, x + cx, y + (line - first_line) * line_h, cp, col, scale);
        cx += w;
    }
    return line + 1;
}

/* ------------------------------ status/wallpaper ----------------------- */
static void draw_status_bar(Canvas *c)
{
    fill_rect(c, 0, 0, AIOS_W, 18, C_BAR);
    char tbuf[16];
    if (time_is_set()) time_fmt(tbuf, sizeof(tbuf), "%H:%M");
    else snprintf(tbuf, sizeof(tbuf), "--:--");
    draw_text(c, 4, 0, tbuf, C_TEXT, 1);
    bool conn = false; int rssi = 0; char sip[24];
    net_get_sta(sip, sizeof(sip), &conn, &rssi);
    const char *ind = conn ? "LAN" : "AP";
    draw_text(c, AIOS_W - 4 - text_width(ind, 1), 0, ind, conn ? RGB565(90,220,130) : C_DIM, 1);

    /* Battery icon + percentage, left of the network indicator. */
    int soc = ui.bat_soc;
    if (soc > 100) soc = 100;
    uint16_t bcol = soc < 0 ? C_DIM :
                    (soc <= 10 ? RGB565(255,80,90) :
                     (soc <= 20 ? RGB565(250,200,70) : RGB565(90,220,130)));
    char pct[8];
    if (soc >= 0) snprintf(pct, sizeof(pct), "%d%%", soc);
    else snprintf(pct, sizeof(pct), "--%%");
    const int icon_x = 184, icon_y = 4, icon_w = 18, icon_h = 10;
    draw_text(c, icon_x - 4 - text_width(pct, 1), 0, pct,
              soc >= 0 ? C_TEXT : C_DIM, 1);
    fill_rect(c, icon_x, icon_y, icon_w, 1, bcol);
    fill_rect(c, icon_x, icon_y + icon_h - 1, icon_w, 1, bcol);
    fill_rect(c, icon_x, icon_y + 1, 1, icon_h - 2, bcol);
    fill_rect(c, icon_x + icon_w - 1, icon_y + 1, 1, icon_h - 2, bcol);
    fill_rect(c, icon_x + icon_w, icon_y + 3, 2, 4, bcol);
    if (soc > 0) {
        int fw = (icon_w - 4) * soc / 100;
        if (fw > 0) fill_rect(c, icon_x + 2, icon_y + 2, fw, icon_h - 4, bcol);
    }
    fill_rect(c, 0, 17, AIOS_W, 1, C_LINE);
}

static uint16_t builtin_wallpaper_row(int id, int y)
{
    int r = 8, g = 12, b = 26;
    switch (id) {
    case 0: /* ocean */
        r = 7 + y / 32; g = 12 + y / 18; b = 28 + y / 7; break;
    case 1: /* aurora */
        r = 9 + y / 30; g = 24 + y / 12; b = 46 + y / 8; break;
    case 2: /* sunset */
        if (y < 170) { r = 32 + y / 5; g = 18 + y / 14; b = 52 + y / 12; }
        else { int t = y - 170; r = 122 + t / 3; g = 48 + t / 6; b = 48 - t / 12; }
        break;
    case 3: /* forest */
        r = 6 + y / 40; g = 26 + y / 8; b = 24 + y / 16; break;
    case 4: /* stars */
        r = 4 + y / 48; g = 6 + y / 40; b = 12 + y / 24; break;
    default: break;
    }
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    if (r < 0) r = 0;
    if (g < 0) g = 0;
    if (b < 0) b = 0;
    return RGB565(r, g, b);
}

static void fill_wallpaper(Canvas *c, int y0, int h)
{
    const char *w = ui.wallpaper;
    if (!strncmp(w, "f:", 2)) {
        char lp[300], vp[400];
        snprintf(lp, sizeof(lp), "/wallpapers/%s", w + 2);
        if (files_size(lp) == AIOS_W * AIOS_H * 2 && files_path(lp, vp, sizeof(vp))) {
            FILE *f = fopen(vp, "rb");
            if (f) {
                fseek(f, (long)y0 * AIOS_W * 2, SEEK_SET);
                size_t want = (size_t)AIOS_W * h * 2;
                size_t got = fread(c->buf, 1, want, f);
                fclose(f);
                if (got == want) return;
            }
        }
    }
    int id = 0;
    if (w[0] == 'b' && w[1] >= '0' && w[1] <= '4') id = w[1] - '0';
    for (int y = y0; y < y0 + h; y++) {
        uint16_t col = builtin_wallpaper_row(id, y);
        uint16_t sw = (uint16_t)((col >> 8) | (col << 8));
        uint16_t *row = c->buf + (y - c->y0) * AIOS_W;
        for (int x = 0; x < AIOS_W; x++) row[x] = sw;
    }
}

/* ------------------------------ list helpers --------------------------- */
static void set_item(int n, const char *label, const char *value, int kind, bool is_dir, uint32_t size)
{
    if (n < 0 || n >= UI_MAX_ITEMS) return;
    ui_item_t *it = &ui.items[n];
    snprintf(it->label, sizeof(it->label), "%s", label ? label : "");
    snprintf(it->value, sizeof(it->value), "%s", value ? value : "");
    it->kind = (uint8_t)kind;
    it->is_dir = is_dir;
    it->size = size;
}

static void add_placeholder(const char *text)
{
    if (ui.nitems < UI_MAX_ITEMS) set_item(ui.nitems++, text, "", IK_NORMAL, false, 0);
}

static bool item_selectable(int i)
{
    return i >= 0 && i < ui.nitems && ui.items[i].kind != IK_HEADER;
}

static int first_selectable(void)
{
    for (int i = 0; i < ui.nitems; i++) if (item_selectable(i)) return i;
    return 0;
}

static int move_selectable(int from, int dir)
{
    for (int i = from + dir; i >= 0 && i < ui.nitems; i += dir) if (item_selectable(i)) return i;
    return from;
}

static bool ends_with(const char *s, const char *suf)
{
    size_t l = strlen(s), l2 = strlen(suf);
    return l >= l2 && !strcasecmp(s + l - l2, suf);
}

static void join_logical(const char *cwd, const char *name, char *out, size_t outsz)
{
    if (!strcmp(cwd, "/")) snprintf(out, outsz, "/%s", name);
    else snprintf(out, outsz, "%s/%s", cwd, name);
}

static void load_files(void)
{
    ui.nitems = 0;
    if (strcmp(ui.cwd, "/")) {
        char parent[256]; snprintf(parent, sizeof(parent), "%s", ui.cwd);
        char *slash = strrchr(parent, '/');
        if (!slash) snprintf(parent, sizeof(parent), "/");
        else if (slash == parent) snprintf(parent, sizeof(parent), "/");
        else *slash = 0;
        set_item(ui.nitems++, "..", parent, IK_PARENT, true, 0);
    }
    file_entry_t *ents = malloc(sizeof(file_entry_t) * UI_MAX_ITEMS);
    if (!ents) return;
    int n = files_list(ui.cwd, ents, UI_MAX_ITEMS);
    for (int i = 0; i < n && ui.nitems < UI_MAX_ITEMS; i++) {
        char label[128], value[256];
        snprintf(label, sizeof(label), "%s%s", ents[i].name, ents[i].is_dir ? "/" : "");
        join_logical(ui.cwd, ents[i].name, value, sizeof(value));
        int kind = IK_NORMAL;
        if (ents[i].is_dir) kind = IK_DIR;
        else if (ends_with(ents[i].name, ".sh")) kind = IK_SH;
        else if (ends_with(ents[i].name, ".wo")) kind = IK_WO;
        set_item(ui.nitems++, label, value, kind, ents[i].is_dir, ents[i].size);
    }
    free(ents);
    if (ui.cwd[1] == 0 && ui.nitems == 0) add_placeholder("（空目录）");
    if (ui.sel >= ui.nitems) ui.sel = ui.nitems ? ui.nitems - 1 : 0;
    if (ui.sel < 0) ui.sel = 0;
}

static void load_scripts(void)
{
    ui.nitems = 0;
    file_entry_t *ents = malloc(sizeof(file_entry_t) * UI_MAX_ITEMS);
    if (ents) {
        int n = files_list("/scripts", ents, UI_MAX_ITEMS);
        for (int i = 0; i < n && ui.nitems < UI_MAX_ITEMS; i++) {
            if (ents[i].is_dir || !ends_with(ents[i].name, ".sh")) continue;
            char value[256]; snprintf(value, sizeof(value), "/scripts/%s", ents[i].name);
            set_item(ui.nitems++, ents[i].name, value, IK_SH, false, ents[i].size);
        }
        free(ents);
    }
    if (!ui.nitems) add_placeholder("（还没有脚本，网页上传）");
    if (ui.sel >= ui.nitems) ui.sel = ui.nitems - 1;
}

static void load_packages(void)
{
    ui.nitems = 0;
    file_entry_t *ents = malloc(sizeof(file_entry_t) * UI_MAX_ITEMS);
    if (ents) {
        int n = files_list("/packages", ents, UI_MAX_ITEMS);
        for (int i = 0; i < n && ui.nitems < UI_MAX_ITEMS; i++) {
            if (ents[i].is_dir || !ends_with(ents[i].name, ".wo")) continue;
            char value[256]; snprintf(value, sizeof(value), "/packages/%s", ents[i].name);
            set_item(ui.nitems++, ents[i].name, value, IK_WO, false, ents[i].size);
        }
        free(ents);
    }
    if (!ui.nitems) add_placeholder("（没有 .wo 安装包）");
    if (ui.sel >= ui.nitems) ui.sel = ui.nitems - 1;
}

static void load_notes(void)
{
    ui.nitems = 0;
    file_entry_t *ents = malloc(sizeof(file_entry_t) * UI_MAX_ITEMS);
    if (ents) {
        int n = files_list("/notes", ents, UI_MAX_ITEMS);
        for (int i = 0; i < n && ui.nitems < UI_MAX_ITEMS; i++) {
            if (ents[i].is_dir) continue;
            char value[256]; snprintf(value, sizeof(value), "/notes/%s", ents[i].name);
            set_item(ui.nitems++, ents[i].name, value, IK_NORMAL, false, ents[i].size);
        }
        free(ents);
    }
    if (!ui.nitems) add_placeholder("（还没有笔记）");
    if (ui.sel >= ui.nitems) ui.sel = ui.nitems - 1;
}

static void load_wallpapers(void)
{
    static const char *names[] = { "深海", "极光", "晚霞", "森林", "暗夜" };
    ui.nitems = 0;
    for (int i = 0; i < 5 && ui.nitems < UI_MAX_ITEMS; i++) {
        char val[8]; snprintf(val, sizeof(val), "b%d", i);
        char label[64]; snprintf(label, sizeof(label), "%s%s", names[i], !strcmp(ui.wallpaper, val) ? " *" : "");
        set_item(ui.nitems++, label, val, IK_WALLPAPER, false, 0);
    }
    file_entry_t *ents = malloc(sizeof(file_entry_t) * UI_MAX_ITEMS);
    if (ents) {
        int n = files_list("/wallpapers", ents, UI_MAX_ITEMS);
        for (int i = 0; i < n && ui.nitems < UI_MAX_ITEMS; i++) {
            if (ents[i].is_dir || !ends_with(ents[i].name, ".rgb")) continue;
            char val[80]; snprintf(val, sizeof(val), "f:%s", ents[i].name);
            char label[96]; snprintf(label, sizeof(label), "%s%s", ents[i].name, !strcmp(ui.wallpaper, val) ? " *" : "");
            set_item(ui.nitems++, label, val, IK_WALLPAPER, false, ents[i].size);
        }
        free(ents);
    }
    if (ui.sel >= ui.nitems) ui.sel = ui.nitems - 1;
}

static void load_apps(void)
{
    ui.nitems = 0;
    wo_app_t *apps = malloc(sizeof(wo_app_t) * 32);
    if (!apps) { add_placeholder("（内存不足）"); return; }
    int n = wo_scan_installed(apps, 32);
    for (int i = 0; i < n && ui.nitems < UI_MAX_ITEMS; i++) {
        char label[96]; snprintf(label, sizeof(label), "%s%s%s", apps[i].name,
                                 apps[i].version[0] ? " " : "", apps[i].version);
        set_item(ui.nitems++, label, apps[i].id, IK_APP, true, 0);
    }
    free(apps);
    if (!ui.nitems) add_placeholder("（还没有安装 .wo 应用）");
    if (ui.sel >= ui.nitems) ui.sel = ui.nitems - 1;
}

static bool partition_has_bootable_app(esp_partition_subtype_t sub)
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_APP, sub, NULL);
    if (!p) return false;
    uint8_t magic = 0;
    if (esp_partition_read(p, 0, &magic, 1) != ESP_OK || magic != 0xE9) return false;
    uint32_t app_magic = 0;
    if (esp_partition_read(p, 32, &app_magic, sizeof(app_magic)) != ESP_OK) return false;
    return app_magic == 0xABCD5432u;   /* ESP-IDF app descriptor magic */
}

static void load_firmware(void)
{
    ui.nitems = 0;
    if (partition_has_bootable_app(ESP_PARTITION_SUBTYPE_APP_FACTORY))
        set_item(ui.nitems++, "重启到固件选择器", "factory", IK_SETTING, false, 0);
    else
        set_item(ui.nitems++, "原厂系统未安装（0x0）", "factory_absent", IK_SETTING, false, 0);
    set_item(ui.nitems++, "切换到槽 B 并重启", "slotb", IK_SETTING, false, 0);
    set_item(ui.nitems++, "重启当前系统（槽 A）", "slota", IK_SETTING, false, 0);
}

#define AUTOLOCK_DEFAULT 3
static const int s_autolock_secs[] = { 0, 15, 30, 60, 120, 300 };
static const char *s_autolock_names[] = { "关闭", "15秒", "30秒", "1分钟", "2分钟", "5分钟" };
static int autolock_index(void) { uint8_t v = cfg_get_u8("autolock", AUTOLOCK_DEFAULT); return v < 6 ? v : AUTOLOCK_DEFAULT; }
static int autolock_seconds(void) { return s_autolock_secs[autolock_index()]; }
static void ui_lock_now(void)
{
    if (ui.mode == UI_MINIAPP) mini_exit(ui.app);
    ui.mode = UI_LOCK;
    ui.app = -1;
    ui.lock_clock = false;
    ui.last_active_us = esp_timer_get_time();
    display_set_backlight(0);
}

static void load_settings(void)
{
    ui.nitems = 0;
    set_item(ui.nitems++, "网络", "", IK_HEADER, false, 0);
    set_item(ui.nitems++, "无线网络（切换已保存）", "networks", IK_SETTING, false, 0);
    set_item(ui.nitems++, "网页管理", "web", IK_SETTING, false, 0);
    set_item(ui.nitems++, "AI", "", IK_HEADER, false, 0);
    set_item(ui.nitems++, "DeepSeek 语音助手", "deepseek", IK_SETTING, false, 0);
    set_item(ui.nitems++, "显示", "", IK_HEADER, false, 0);
    set_item(ui.nitems++, "壁纸设置", "wallpaper", IK_SETTING, false, 0);
    char bl[64]; snprintf(bl, sizeof(bl), "屏幕亮度：%u%%", cfg_get_u8("brightness", 100));
    set_item(ui.nitems++, bl, "bright", IK_SETTING, false, 0);
    char vl[64]; snprintf(vl, sizeof(vl), "音量调节：%u%%", cfg_get_u8("volume", 70));
    set_item(ui.nitems++, vl, "volume", IK_SETTING, false, 0);
    char al[80]; snprintf(al, sizeof(al), "自动待机锁屏：%s", s_autolock_names[autolock_index()]);
    set_item(ui.nitems++, al, "autolock", IK_SETTING, false, 0);
    set_item(ui.nitems++, "立即锁屏", "locknow", IK_SETTING, false, 0);
    set_item(ui.nitems++, "存储", "", IK_HEADER, false, 0);
    set_item(ui.nitems++, "文件管理（可删除）", "files", IK_SETTING, false, 0);
    set_item(ui.nitems++, "应用", "", IK_HEADER, false, 0);
    set_item(ui.nitems++, "安装 .wo 应用", "installer", IK_SETTING, false, 0);
    set_item(ui.nitems++, "系统", "", IK_HEADER, false, 0);
    set_item(ui.nitems++, "系统信息", "system", IK_SETTING, false, 0);
    set_item(ui.nitems++, "固件与重启", "firmware", IK_SETTING, false, 0);
    set_item(ui.nitems++, "关于本机", "about", IK_SETTING, false, 0);
    set_item(ui.nitems++, "使用帮助", "help", IK_SETTING, false, 0);
    if (ui.sel >= ui.nitems) ui.sel = ui.nitems - 1;
    if (ui.sel < 0 || !item_selectable(ui.sel)) ui.sel = first_selectable();
}

static void load_networks(void)
{
    ui.nitems = 0;
    int count = net_saved_count();
    int cur = net_saved_current();
    for (int i = 0; i < count && ui.nitems < UI_MAX_ITEMS; i++) {
        char ssid[65];
        if (!net_saved_get(i, ssid, sizeof(ssid), NULL, 0) || !ssid[0]) continue;
        char label[128], val[16];
        snprintf(label, sizeof(label), "%s%s", i == cur ? "* " : "  ", ssid);
        snprintf(val, sizeof(val), "%d", i);
        set_item(ui.nitems++, label, val, IK_NORMAL, false, 0);
    }
    if (ui.sel >= ui.nitems) ui.sel = ui.nitems ? ui.nitems - 1 : 0;
    if (ui.sel < 0) ui.sel = 0;
}

static void open_networks(void)
{
    ui.app = APP_SETTINGS;
    ui.sel = 0; ui.scroll = 0;
    load_networks();
    ui.mode = UI_NETWORKS;
}

static void load_wifi(void)
{
    ui.nitems = 0;
    net_ap_t aps[16];
    int n = net_scan_list(aps, 16);
    if (n < 0) { add_placeholder("（扫描失败）"); return; }
    for (int i = 0; i < n && ui.nitems < UI_MAX_ITEMS; i++) {
        char label[96], val[64];
        snprintf(label, sizeof(label), "%s  %ddBm", aps[i].ssid[0] ? aps[i].ssid : "(隐藏)", aps[i].rssi);
        snprintf(val, sizeof(val), "%s", aps[i].ssid);
        set_item(ui.nitems++, label, val, IK_NORMAL, false, 0);
    }
    if (!n) add_placeholder("（没有扫描到网络）");
    if (ui.sel >= ui.nitems) ui.sel = ui.nitems - 1;
}

static void reload_current_list(void)
{
    switch (ui.app) {
    case APP_FILES: load_files(); break;
    case APP_SETTINGS: load_settings(); break;
    case APP_SCRIPTS: load_scripts(); break;
    case APP_INSTALLER: load_packages(); break;
    case APP_WALLPAPER: load_wallpapers(); break;
    case APP_NOTES: load_notes(); break;
    case APP_APPS: load_apps(); break;
    case APP_FIRMWARE: load_firmware(); break;
    case APP_WIFI: load_wifi(); break;
    default: break;
    }
    if (ui.sel >= ui.nitems) ui.sel = ui.nitems ? ui.nitems - 1 : 0;
    if (ui.sel < 0) ui.sel = 0;
}

static void text_reset(const char *title, ui_mode_t ret_mode, int ret_app)
{
    snprintf(ui.title, sizeof(ui.title), "%s", title ? title : "");
    ui.center_text = false;
    ui.text_scroll = 0;
    ui.return_mode = ret_mode;
    ui.return_app = ret_app;
    ui.mode = UI_TEXT;
}

static void append_text(char *buf, size_t cap, size_t *len, const char *fmt, ...)
{
    if (*len + 1 >= cap) return;
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf + *len, cap - *len, fmt, ap);
    va_end(ap);
    if (n > 0) { *len += (size_t)n; if (*len >= cap) *len = cap - 1; }
}

/* ------------------------------ text apps ------------------------------ */
static const char *reset_reason_label(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON: return "上电/复位";
    case ESP_RST_SW: return "软件重启";
    case ESP_RST_PANIC: return "崩溃";
    case ESP_RST_INT_WDT: return "中断看门狗";
    case ESP_RST_TASK_WDT: return "任务看门狗";
    case ESP_RST_WDT: return "看门狗";
    case ESP_RST_DEEPSLEEP: return "深睡唤醒";
    case ESP_RST_BROWNOUT: return "欠压";
    case ESP_RST_SDIO: return "SDIO";
    default: return "其他";
    }
}

static void open_text_app(int app)
{
    ui.center_text = false;
    snprintf(ui.title, sizeof(ui.title), "%s", app_icon_meta[app].label);
    ui.text[0] = 0;
    ui.text_scroll = 0;
    ui.return_mode = UI_HOME;
    ui.return_app = -1;
    size_t l = 0;
    switch (app) {
    case APP_TERM: {
        if (files_exists("/scripts/terminal.sh")) {
            bool rb = false;
            shell_run_file("/scripts/terminal.sh", ui.text, UI_TEXT_CAP, &rb);
            if (rb) sys_reboot_later(500);
            ui.mode = UI_TEXT;
            snprintf(ui.title, sizeof(ui.title), "%s", "终端");
            if (!ui.text[0]) snprintf(ui.text, UI_TEXT_CAP, "（脚本无输出）\n");
            return;
        }
        append_text(ui.text, UI_TEXT_CAP, &l,
            "终端脚本 /scripts/terminal.sh 不存在。\n"
            "在电脑浏览器打开设备网页，进入“脚本”页粘贴命令，即可保存到 /scripts/terminal.sh 并运行。\n"
            "本机支持：echo ls cd pwd cat rm mkdir touch cp mv df free sh install reboot 等命令；系统命令：sysinfo batt volume bright autolock wifi cfg settime log。\n");
        snprintf(ui.title, sizeof(ui.title), "%s", "终端");
        ui.mode = UI_TEXT;
        return;
    }
    case APP_WEB: {
        char ssid[40], pass[80], apip[24], sip[24]; bool conn; int rssi;
        net_get_ap(ssid, sizeof(ssid), pass, sizeof(pass), apip, sizeof(apip));
        net_get_sta(sip, sizeof(sip), &conn, &rssi);
        const char *webpin = web_admin_pin();
        append_text(ui.text, UI_TEXT_CAP, &l,
            "设备热点：%s\n热点密码：%s\n设备地址：http://%s/\n"
            "网页后台：用户名 admin，密码 %s\n（首次启动随机生成，只在设备上显示）\n\n"
            "电脑连接该热点后，用浏览器打开上面的地址：\n"
            "· 文件页：上传、下载、删除文件，新建文件夹\n"
            "· 脚本页：编辑脚本；网页 Shell 默认禁用，请在设备本机运行\n"
            "· 安装页：上传 .wo 并安装\n\n"
            "局域网：%s\n",
            ssid, pass, apip, webpin, conn ? sip : "未连接（可在网页设置里连路由器 Wi-Fi）");
        ui.mode = UI_TEXT;
        return;
    }
    case APP_SYSTEM: {
        uint64_t total = 0, freeb = 0; files_usage(&total, &freeb);
        esp_chip_info_t chip; esp_chip_info(&chip);
        int64_t sec = esp_timer_get_time() / 1000000;
        char ssid[40], pass[80], apip[24], sip[24]; bool conn; int rssi;
        net_get_ap(ssid, sizeof(ssid), pass, sizeof(pass), apip, sizeof(apip));
        net_get_sta(sip, sizeof(sip), &conn, &rssi);
        append_text(ui.text, UI_TEXT_CAP, &l,
            "AIOS Passport 1.1.1\n"
            "芯片：ESP32-C3（RISC-V，%d 核，160MHz）\n"
            "内存：可用 %u KB，最大连续块 %u KB，本次最低 %u KB\n"
            "上次重启：%s；累计启动 %u 次\n"
            "存储：已用 %.2f MB / 共 %.2f MB，可用 %.2f MB\n"
            "运行时间：%lld 天 %02lld:%02lld:%02lld\n"
            "热点：%s / %s / %s\n"
            "局域网：%s\n"
            "按键：UP / DOWN / OK（ADC GPIO0）\n",
            chip.cores,
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) / 1024),
            (unsigned)(ui.min_heap == 0xFFFFFFFFu ? 0 : ui.min_heap / 1024),
            reset_reason_label(esp_reset_reason()),
            (unsigned)cfg_get_u8("boot_count", 0),
            (double)(total - freeb) / 1048576.0, (double)total / 1048576.0, (double)freeb / 1048576.0,
            (long long)(sec / 86400), (long long)((sec / 3600) % 24), (long long)((sec / 60) % 60), (long long)(sec % 60),
            ssid, pass, apip, conn ? sip : "未连接");
        ui.mode = UI_TEXT;
        return;
    }
    case APP_ABOUT:
        append_text(ui.text, UI_TEXT_CAP, &l,
            "AIOS Passport 1.1.1\n"
            "专为 FoloToy AI Passport 设计的 Phone-style launcher 桌面系统固件。\n"
            "61 个内置应用；主屏两页，包含“工具”“设备”“实用”“游戏”四个文件夹。\n"
            "实用文件夹有 20 个工具（分贝检测、秒表、计算器、换算等），游戏文件夹有 20 个小游戏。\n"
            "设置里可切换已保存 Wi-Fi、屏幕亮度、自动待机锁屏时间。\n"
            "文件系统无 root 权限校验，可自由删除；sh 脚本由内置迷你 Shell 执行；.wo 安装包必须在 olp.sc 中声明 AIPASSPORT。\n"
            "屏幕：240x320 ST7789P3；主控：ESP32-C3；Flash：8MB。\n");
        ui.mode = UI_TEXT;
        return;
    case APP_HELP:
        append_text(ui.text, UI_TEXT_CAP, &l,
            "【按键】\n顶栏会显示时间、电池电量和网络状态。UP / DOWN：选择或滚动；OK：打开/确认；长按 OK：返回/回到主屏。主屏长按 UP 切换页面（两页循环）；主屏长按 DOWN 充当软件电源键，直接熄屏锁定；列表长按 UP 删除当前项；文件夹内 OK 打开应用，长按 OK 返回主屏。\n\n"
            "【自动待机锁屏】\n设置 - 显示 - 自动待机锁屏可选关闭/15秒/30秒/1分钟/2分钟/5分钟，默认1分钟；还有“立即锁屏”。在主屏长按 DOWN 可直接熄屏锁定（软件电源键）。空闲到时自动熄屏锁定；按 OK 点亮屏幕并显示大字时间，再按 OK 进入系统回主屏。语音任务进行时不会自动锁屏。\n\n"
            "【桌面】\n第一页 4x3：文件、设置、终端、脚本、安装、壁纸、网页、笔记、工具、设备、实用、游戏；第二页：重启、应用、无线、日志、DeepSeek。工具/设备/实用/游戏是文件夹：实用含20个工具，游戏含20个小游戏；文件夹内上下选择，长按上下跳6项，OK打开，长按OK返回。\n\n"
            "【网络】\n电脑网页的“设置”页可以连接新的 Wi-Fi，连接后会自动保存（最多 8 个）；设备“设置” - “无线网络（切换已保存）”里可以切换已保存网络，切换后设备热点仍保持可用。\n\n"
            "【DeepSeek】\n在手机网页的 DeepSeek 页保存 API Key，并让设备连上可上网的 Wi-Fi。主屏长按 OK 唤醒并开始录音；DeepSeek 应用内按 OK 开始/停止说话，识别、思考和语音播报自动完成，长按 OK 返回。对话会记住最近几轮，历史记录在手机网页和日志文件里保留。助手可以按指令设置壁纸、安装 /packages 下的 .wo、创建 /scripts 下的 .sh 脚本并运行；还可以控制音量、亮度和自动锁屏，查询系统状态，例如“把音量设置到50”；也能读取设备当前时间，并通过 @@ACTION SH 执行本机单行 Shell 命令。创建脚本使用 @@ACTION WRITE /scripts/名字.sh ... @@END 块格式；脚本只能使用本机迷你 Shell 支持的简单命令，不支持 $(...)、管道、dumpsys、settings 等 Android/Linux 语法。\n\n"
            "【文件】\n网页 http://192.168.4.1/ 的“文件”页可以上传/下载/删除；设备文件根目录为 /，内置目录有 /scripts、/packages、/wallpapers、/notes、/apps。\n\n"
            "【脚本】\n在网页“脚本”页粘贴 sh 脚本，保存到 /scripts 后运行。支持 echo、ls、cd、pwd、cat、rm -rf、mkdir、rmdir、touch、cp、mv、head、tail、wc、df、free、uptime、date、uname、whoami、id、sleep、sh、export、install、reboot、clear、help。系统接口命令：sysinfo/sys、batt/battery、volume/vol、bright/brightness、autolock、wifi/ip、log/dmesg、settime、cfg get/set、heap。autolock 可用值为 0、15、30、60、120、300（0 表示关闭）；brightness 范围 5–100，避免脚本把屏幕设成全黑；cfg set 只允许 volume、brightness、autolock。路径以 / 为根。\n\n"
            "【.wo 安装包】\n.wo 是一个未压缩 ZIP（ZIP_STORED）文件，根目录必须有 olp.sc，并且 olp.sc 必须包含 AIPASSPORT 字样；还需 entry=main.sh（或其它脚本）与可选的 name/id/version；可选 sha256=<入口脚本 SHA-256>，安装时会校验入口脚本。文件管理器和安装应用里选择 .wo 即可安装；网页“安装”页可直接上传安装。\n\n"
            "【壁纸】\n设置 - 壁纸可选择内置壁纸；也可以把 240x320、RGB565 大端原始数据（153600 字节）命名为 .rgb 上传到 /wallpapers，然后在壁纸应用里选择。\n");
        ui.mode = UI_TEXT;
        return;
    case APP_LOGS: {
        const char *lt = log_text();
        append_text(ui.text, UI_TEXT_CAP, &l, "%s", (lt && lt[0]) ? lt : "（暂无日志）\n");
        ui.mode = UI_TEXT;
        return;
    }
    default:
        ui.mode = UI_TEXT;
        return;
    }
}

static void show_result(const char *title, const char *message, ui_mode_t ret_mode, int ret_app)
{
    snprintf(ui.title, sizeof(ui.title), "%s", title);
    snprintf(ui.text, UI_TEXT_CAP, "%s", message);
    text_reset(title, ret_mode, ret_app);
    ui.text_scroll = 0;
}

/* ------------------------------ actions -------------------------------- */
static void ui_open_app(int app);

static void run_script_and_show(const char *logical, const char *title)
{
    bool rb = false;
    ui.text[0] = 0;
    shell_run_file(logical, ui.text, UI_TEXT_CAP, &rb);
    if (!ui.text[0]) snprintf(ui.text, UI_TEXT_CAP, "（无输出）\n");
    text_reset(title, UI_LIST, ui.app);
    if (rb) sys_reboot_later(600);
    aios_log("run %s", logical);
}

static void run_script_and_show_center(const char *logical, const char *title)
{
    bool rb = false;
    ui.text[0] = 0;
    shell_run_file(logical, ui.text, UI_TEXT_CAP, &rb);
    if (!ui.text[0]) snprintf(ui.text, UI_TEXT_CAP, "hello world");
    text_reset(title, UI_LIST, ui.app);
    ui.center_text = true;
    if (rb) sys_reboot_later(600);
    aios_log("run center app %s", logical);
}

static void install_and_show(const char *logical)
{
    char msg[300] = "";
    bool ok = wo_install(logical, msg, sizeof(msg));
    char out[400];
    snprintf(out, sizeof(out), "%s%s\n", ok ? "安装成功：\n" : "安装失败：\n", msg);
    show_result("安装", out, UI_LIST, ui.app);
    aios_log("%s -> %s", ok ? "installed" : "install failed", msg);
}

static void firmware_action(const char *action)
{
    char msg[256] = "";
    esp_err_t err = ESP_OK;
    if (!strcmp(action, "factory_absent") ||
        (!strcmp(action, "factory") && !partition_has_bootable_app(ESP_PARTITION_SUBTYPE_APP_FACTORY))) {
        show_result("固件",
            "当前是 0x0 完整镜像安装，没有原厂系统或固件选择器。\n"
            "当前系统仍在槽 A，可继续使用。\n"
            "如需原厂系统，请用安装前的完整备份恢复。\n",
            UI_LIST, ui.app);
        return;
    }
    if (!strcmp(action, "factory")) {
        const esp_partition_t *ota = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, NULL);
        if (!ota) { snprintf(msg, sizeof(msg), "找不到 otadata 分区"); }
        else {
            err = esp_partition_erase_range(ota, 0, ota->size);
            if (err == ESP_OK) { sys_reboot_later(250); snprintf(msg, sizeof(msg), "正在重启到固件选择器..."); }
            else snprintf(msg, sizeof(msg), "清除 otadata 失败：%s", esp_err_to_name(err));
        }
    } else if (!strcmp(action, "slotb") || !strcmp(action, "slota")) {
        esp_partition_subtype_t sub = !strcmp(action, "slotb") ? ESP_PARTITION_SUBTYPE_APP_OTA_1 : ESP_PARTITION_SUBTYPE_APP_OTA_0;
        const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_APP, sub, NULL);
        if (!p || !partition_has_bootable_app(sub)) {
            snprintf(msg, sizeof(msg), "槽 %c 里没有可启动固件，无法切换。\n当前重启仍回到当前系统，可继续使用。",
                     !strcmp(action, "slotb") ? 'B' : 'A');
        } else {
            err = esp_ota_set_boot_partition(p);
            if (err == ESP_OK) { sys_reboot_later(250); snprintf(msg, sizeof(msg), "正在切换到槽 %c 并重启...", action[4] == 'b' ? 'B' : 'A'); }
            else snprintf(msg, sizeof(msg), "切换启动分区失败：%s", esp_err_to_name(err));
        }
    } else snprintf(msg, sizeof(msg), "未知固件操作");
    show_result("固件", msg, UI_LIST, ui.app);
}

static void ui_activate_item(void)
{
    if (ui.sel < 0 || ui.sel >= ui.nitems) return;
    ui_item_t *it = &ui.items[ui.sel];
    if (it->kind == IK_HEADER) return;
    switch (ui.app) {
    case APP_FILES:
        if (it->kind == IK_PARENT || it->kind == IK_DIR) {
            if (it->value[0]) { snprintf(ui.cwd, sizeof(ui.cwd), "%s", it->value); ui.sel = 0; ui.scroll = 0; load_files(); }
        } else if (it->kind == IK_SH) {
            run_script_and_show(it->value, it->label);
        } else if (it->kind == IK_WO) {
            install_and_show(it->value);
        } else if (it->value[0]) {
            char *buf = malloc(4096);
            if (!buf) return;
            size_t len = 0;
            bool ok = files_read_all(it->value, buf, 4095, &len, 4095);
            char title[64]; snprintf(title, sizeof(title), "%s", it->label);
            show_result(title, ok ? buf : "无法读取文件", UI_LIST, APP_FILES);
            free(buf);
        }
        break;
    case APP_SETTINGS:
        if (!strcmp(it->value, "wallpaper")) ui_open_app(APP_WALLPAPER);
        else if (!strcmp(it->value, "files")) ui_open_app(APP_FILES);
        else if (!strcmp(it->value, "bright")) {
            uint8_t cur = cfg_get_u8("brightness", 100);
            uint8_t next = cur == 100 ? 60 : (cur == 60 ? 30 : 100);
            cfg_set_u8("brightness", next);
            display_set_backlight(next);
            int keep = ui.sel; load_settings(); ui.sel = item_selectable(keep) ? keep : first_selectable();
        } else if (!strcmp(it->value, "networks")) open_networks();
        else if (!strcmp(it->value, "autolock")) {
            uint8_t nxt = (uint8_t)((autolock_index() + 1) % 6);
            cfg_set_u8("autolock", nxt);
            ui.last_active_us = esp_timer_get_time();
            int keep = ui.sel; load_settings(); ui.sel = item_selectable(keep) ? keep : first_selectable();
        }
        else if (!strcmp(it->value, "volume")) { ui.volume_edit = true; return; }
        else if (!strcmp(it->value, "locknow")) ui_lock_now();
        else if (!strcmp(it->value, "deepseek")) ui_open_app(APP_DEEPSEEK);
        else if (!strcmp(it->value, "web")) ui_open_app(APP_WEB);
        else if (!strcmp(it->value, "installer")) ui_open_app(APP_INSTALLER);
        else if (!strcmp(it->value, "system")) ui_open_app(APP_SYSTEM);
        else if (!strcmp(it->value, "about")) ui_open_app(APP_ABOUT);
        else if (!strcmp(it->value, "help")) ui_open_app(APP_HELP);
        else if (!strcmp(it->value, "firmware")) ui_open_app(APP_FIRMWARE);
        break;
    case APP_SCRIPTS:
        if (it->kind == IK_SH) run_script_and_show(it->value, it->label);
        break;
    case APP_INSTALLER:
        if (it->kind == IK_WO) install_and_show(it->value);
        break;
    case APP_WALLPAPER:
        if (it->kind == IK_WALLPAPER) {
            if (it->value[0] == 'f') {
                char wp[300];
                snprintf(wp, sizeof(wp), "/wallpapers/%s", it->value + 2);
                if (files_size(wp) != AIOS_W * AIOS_H * 2) {
                    show_result("壁纸", "壁纸文件必须是 240x320 RGB565 大端原始数据（153600 字节）。", UI_LIST, APP_WALLPAPER);
                    break;
                }
            }
            if (it->value[0] == 'b' || it->value[0] == 'f') {
                cfg_set_str("wallpaper", it->value);
                snprintf(ui.wallpaper, sizeof(ui.wallpaper), "%s", it->value);
                ui.mode = UI_HOME;
                ui.app = -1;
                aios_log("wallpaper -> %s", ui.wallpaper);
            }
        }
        break;
    case APP_NOTES:
        if (it->value[0]) {
            char *buf = malloc(8192);
            if (!buf) return;
            size_t len = 0;
            bool ok = files_read_all(it->value, buf, 8191, &len, 8191);
            show_result(it->label, ok ? buf : "无法读取", UI_LIST, APP_NOTES);
            free(buf);
        }
        break;
    case APP_APPS:
        if (it->kind == IK_APP && it->value[0]) {
            wo_app_t *apps = malloc(sizeof(wo_app_t) * 32);
            if (!apps) { show_result("应用", "内存不足。", UI_LIST, APP_APPS); break; }
            int n = wo_scan_installed(apps, 32);
            for (int i = 0; i < n; i++) if (!strcmp(apps[i].id, it->value)) {
                char path[300], title[64];
                bool center = apps[i].center;
                snprintf(path, sizeof(path), "/apps/%s/%s", apps[i].id, apps[i].entry);
                snprintf(title, sizeof(title), "%s", apps[i].name);
                free(apps); apps = NULL;
                if (files_exists(path)) {
                    if (center) run_script_and_show_center(path, title);
                    else run_script_and_show(path, title);
                } else show_result("应用", "应用入口脚本不存在。", UI_LIST, APP_APPS);
                break;
            }
            free(apps);
        }
        break;
    case APP_FIRMWARE:
        if (it->kind == IK_SETTING) firmware_action(it->value);
        break;
    case APP_WIFI:
        load_wifi();
        break;
    default:
        break;
    }
}

static void ui_delete_selected(void)
{
    if (ui.sel < 0 || ui.sel >= ui.nitems) return;
    ui_item_t *it = &ui.items[ui.sel];
    if (it->kind == IK_HEADER) return;
    bool supports = true;
    switch (ui.app) {
    case APP_FILES:
        if (it->kind == IK_PARENT || !it->value[0]) supports = false;
        else if (files_delete(it->value)) { aios_log("deleted %s", it->value); load_files(); }
        break;
    case APP_SCRIPTS:
    case APP_INSTALLER:
    case APP_NOTES:
        if (it->value[0] && files_delete(it->value)) { aios_log("deleted %s", it->value); reload_current_list(); }
        break;
    case APP_APPS:
        if (it->value[0]) {
            char dir[300]; snprintf(dir, sizeof(dir), "/apps/%s", it->value);
            if (files_delete(dir)) { aios_log("uninstalled %s", it->value); load_apps(); }
        }
        break;
    case APP_WALLPAPER:
        if (it->value[0] == 'f') {
            char path[300]; snprintf(path, sizeof(path), "/wallpapers/%s", it->value + 2);
            if (files_delete(path)) { aios_log("deleted %s", path); load_wallpapers(); }
        }
        break;
    default:
        supports = false;
        break;
    }
    (void)supports;
    if (ui.sel >= ui.nitems) ui.sel = ui.nitems ? ui.nitems - 1 : 0;
}

#include "mini_tools.inc"
#include "mini_games.inc"

static void mini_enter(int app)
{
    if (app >= APP_TOOL_FIRST && app <= APP_TOOL_LAST) tool_enter(app);
    else if (app >= APP_GAME_FIRST && app <= APP_GAME_LAST) game_enter(app);
}
static void mini_draw(int app, Canvas *c)
{
    if (app >= APP_TOOL_FIRST && app <= APP_TOOL_LAST) tool_draw(app, c);
    else if (app >= APP_GAME_FIRST && app <= APP_GAME_LAST) game_draw(app, c);
}
static bool mini_event(int app, input_event_t ev)
{
    if (app >= APP_TOOL_FIRST && app <= APP_TOOL_LAST) return tool_event(app, ev);
    if (app >= APP_GAME_FIRST && app <= APP_GAME_LAST) return game_event(app, ev);
    return false;
}
static int mini_refresh_ms(int app)
{
    if (app >= APP_TOOL_FIRST && app <= APP_TOOL_LAST) return tool_refresh_ms(app);
    if (app >= APP_GAME_FIRST && app <= APP_GAME_LAST) return game_refresh_ms(app);
    return 0;
}
static void mini_tick(int app)
{
    if (app >= APP_TOOL_FIRST && app <= APP_TOOL_LAST) tool_tick(app);
    else if (app >= APP_GAME_FIRST && app <= APP_GAME_LAST) game_tick(app);
}
static void mini_exit(int app)
{
    if (app == APP_T_DECIBEL || app == APP_T_AUDIOTEST) bsp_audio_deinit();
}

static void ui_open_app(int app)
{
    ui.app = app;
    ui.sel = 0; ui.scroll = 0;
    ui.text_scroll = 0;
    switch (app) {
    case APP_FILES:
        snprintf(ui.cwd, sizeof(ui.cwd), "/");
        load_files(); ui.mode = UI_LIST; break;
    case APP_SETTINGS:
        ui.volume_edit = false;
        load_settings(); ui.mode = UI_LIST; break;
    case APP_TERM:
        open_text_app(APP_TERM); break;
    case APP_SCRIPTS:
        load_scripts(); ui.mode = UI_LIST; break;
    case APP_INSTALLER:
        load_packages(); ui.mode = UI_LIST; break;
    case APP_WALLPAPER:
        load_wallpapers(); ui.mode = UI_LIST; break;
    case APP_WEB:
        open_text_app(APP_WEB); break;
    case APP_NOTES:
        load_notes(); ui.mode = UI_LIST; break;
    case APP_CLOCK:
        ui.mode = UI_CLOCK; break;
    case APP_TIMER:
        ui.mode = UI_TIMER; break;
    case APP_CALENDAR:
        ui.month_offset = 0; ui.mode = UI_CALENDAR; break;
    case APP_SYSTEM:
        open_text_app(APP_SYSTEM); break;
    case APP_ABOUT:
        open_text_app(APP_ABOUT); break;
    case APP_HELP:
        open_text_app(APP_HELP); break;
    case APP_REBOOT:
        ui.mode = UI_REBOOT; break;
    case APP_FIRMWARE:
        load_firmware(); ui.mode = UI_LIST; break;
    case APP_APPS:
        load_apps(); ui.mode = UI_LIST; break;
    case APP_WIFI:
        ui.sel = 0; load_wifi(); ui.mode = UI_LIST; break;
    case APP_SCREEN:
        ui.screen_idx = 0; ui.mode = UI_SCREEN; break;
    case APP_LOGS:
        open_text_app(APP_LOGS); break;
    case APP_DEEPSEEK:
        ui.mode = UI_DEEPSEEK; ui.ds_scroll = 0; break;
    default:
        if (app >= APP_TOOL_FIRST && app <= APP_GAME_LAST) {
            mini_enter(app);
            ui.mode = UI_MINIAPP;
        }
        break;
    }
}

static void ui_return_from_text(void)
{
    ui.center_text = false;
    if (ui.return_mode == UI_DEEPSEEK) {
        ui.app = APP_DEEPSEEK;
        ui.mode = UI_DEEPSEEK;
        ui.ds_scroll = 0;
        return;
    }
    if (ui.return_mode == UI_LIST && ui.return_app >= 0 && ui.return_app < APP_COUNT) {
        int app = ui.return_app;
        ui.app = app;
        ui.mode = UI_LIST;
        reload_current_list();
    } else {
        ui.mode = UI_HOME; ui.app = -1;
    }
}

/* ------------------------------ drawing -------------------------------- */
static void draw_home(Canvas *c)
{
    fill_wallpaper(c, c->y0, c->h);
    draw_status_bar(c);
    int page = ui.home_page;
    if (page < 0 || page >= HOME_PAGE_COUNT) page = 0;
    int count = home_page_counts[page];
    for (int i = 0; i < count; i++) {
        const home_cell_t *cell = &home_page_items[page][i];
        int col = i % 4, row = i / 4;
        int cx = col * 60 + 30;
        int y = 40 + row * 72;
        if (c->y0 >= y + 56 || c->y0 + c->h <= y - 8) continue;
        if (i == ui.home_sel) {
            fill_round_rect(c, col * 60 + 6, y - 6, 48, 60, 13, C_SEL);
            outline_round_rect(c, col * 60 + 6, y - 6, 48, 60, 13, 1, C_ACCENT);
        }
        const char *label;
        if (cell->folder >= 0) {
            draw_folder_icon(c, cell->folder, cx - 16, y, 32);
            label = folder_names[cell->folder];
        } else {
            int app = cell->app;
            draw_mini_icon(c, app, cx - 16, y, 32);
            label = app_icon_meta[app].label;
        }
        draw_text_center(c, cx, y + 34, label, i == ui.home_sel ? C_WHITE : C_TEXT, 1);
    }
    int dot_x = AIOS_W / 2 - 17;
    for (int p = 0; p < HOME_PAGE_COUNT; p++) {
        int w = p == page ? 18 : 6;
        fill_round_rect(c, dot_x, 270, w, 5, 2, p == page ? C_TEXT : RGB565(80,95,120));
        dot_x += w + 8;
    }
    fill_round_rect(c, 88, 310, 64, 4, 2, RGB565(150,162,185));
}

static void draw_folder(Canvas *c)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG);
    draw_status_bar(c);
    int folder = (ui.folder >= 0 && ui.folder < HOME_FOLDER_COUNT) ? ui.folder : 0;
    int count = folder_counts[folder];
    char cnt[24]; snprintf(cnt, sizeof(cnt), "%d/%d", (count ? (ui.folder_sel % count) + 1 : 0), count);
    draw_page_title(c, folder_names[folder], cnt);
    if (ui.folder_sel < 0 || ui.folder_sel >= count) ui.folder_sel = 0;
    const int top = 48, row_h = 40, visible = 6;
    if (ui.folder_sel < ui.folder_scroll) ui.folder_scroll = ui.folder_sel;
    if (ui.folder_sel >= ui.folder_scroll + visible) ui.folder_scroll = ui.folder_sel - visible + 1;
    if (ui.folder_scroll < 0) ui.folder_scroll = 0;
    if (ui.folder_scroll > count - visible) ui.folder_scroll = count > visible ? count - visible : 0;
    for (int row = 0; row < visible; row++) {
        int idx = ui.folder_scroll + row;
        if (idx >= count) break;
        int app = folder_apps[folder][idx];
        int y = top + row * row_h;
        if (idx == ui.folder_sel) fill_round_rect(c, 5, y - 1, AIOS_W - 10, 38, 9, C_SEL);
        draw_mini_icon(c, app, 12, y + 2, 32);
        draw_text(c, 54, y + 10, app_icon_meta[app].label, idx == ui.folder_sel ? C_WHITE : C_TEXT, 1);
    }
    draw_text_center(c, AIOS_W / 2, 301, "上下选择  OK打开  长OK返回", C_DIM, 1);
}

static void draw_networks(Canvas *c)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG);
    draw_status_bar(c);
    draw_page_title(c, "无线网络", NULL);
    if (ui.nitems == 0) {
        draw_wrapped(c, 8, 62, AIOS_W - 16,
            "还没有已保存的网络。\n先用电脑连接设备热点，打开 http://192.168.4.1/ ，在网页的“设置”里连接一次 Wi-Fi；以后就可以在这里切换。",
            C_TEXT, 1, 16, 0, 13);
    } else {
        int top = 52, line_h = 24, visible = (300 - top) / line_h;
        if (ui.sel < ui.scroll) ui.scroll = ui.sel;
        if (ui.sel >= ui.scroll + visible) ui.scroll = ui.sel - visible + 1;
        if (ui.scroll < 0) ui.scroll = 0;
        if (ui.scroll > ui.nitems - visible) ui.scroll = ui.nitems > visible ? ui.nitems - visible : 0;
        for (int row = 0; row < visible; row++) {
            int idx = ui.scroll + row;
            if (idx >= ui.nitems) break;
            int y = top + row * line_h;
            if (idx == ui.sel) fill_round_rect(c, 5, y - 3, AIOS_W - 10, 23, 8, C_SEL);
            draw_text(c, 15, y + 1, ui.items[idx].label, idx == ui.sel ? C_WHITE : C_TEXT, 1);
        }
    }
    draw_text(c, 6, 301, "上下选择  OK连接  长OK返回", C_DIM, 1);
}

static void draw_list(Canvas *c)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG);
    draw_status_bar(c);
    const char *label = (ui.app >= 0 && ui.app < APP_COUNT) ? app_icon_meta[ui.app].label : "";
    draw_page_title(c, label, NULL);
    if (ui.app == APP_FILES) {
        int tx = 15 + text_width(label, 1) + 8;
        if (tx < AIOS_W - 20) draw_text(c, tx, 20, ui.cwd, C_DIM, 1);
    }
    int top = 52, line_h = 24, visible = (300 - top) / line_h;
    if (ui.volume_edit) visible = 8;
    if (visible < 1) visible = 1;
    if (ui.sel < ui.scroll) ui.scroll = ui.sel;
    if (ui.sel >= ui.scroll + visible) ui.scroll = ui.sel - visible + 1;
    if (ui.scroll < 0) ui.scroll = 0;
    if (ui.scroll > ui.nitems - visible) ui.scroll = ui.nitems > visible ? ui.nitems - visible : 0;
    for (int row = 0; row < visible; row++) {
        int idx = ui.scroll + row;
        if (idx >= ui.nitems) break;
        int y = top + row * line_h;
        if (ui.items[idx].kind == IK_HEADER) {
            draw_text(c, 15, y + 1, ui.items[idx].label, C_ACCENT, 1);
            continue;
        }
        if (idx == ui.sel) {
            fill_round_rect(c, 5, y - 3, AIOS_W - 10, 23, 8, C_SEL);
            fill_round_rect(c, 8, y + 4, 2, 10, 1, C_ACCENT);
        }
        uint16_t col = (idx == ui.sel) ? C_WHITE : C_TEXT;
        if (ui.items[idx].value[0] == 0) col = C_DIM;
        draw_text(c, 15, y + 1, ui.items[idx].label, col, 1);
    }
    if (ui.volume_edit) {
        int v = cfg_get_u8("volume", 70);
        if (v > 100) v = 100;
        fill_round_rect(c, 14, 272, 212, 10, 5, C_BAR);
        fill_round_rect(c, 14, 272, (212 * v) / 100, 10, 5, C_ACCENT);
        draw_text(c, 6, 301, "上下调节音量  OK完成", C_DIM, 1);
    } else {
        draw_text(c, 6, 301, "上下选择  OK进入  长OK返回", C_DIM, 1);
    }
}

static void ui_ds_build_text(char *buf, size_t cap)
{
    char st[128], u[512], r[2048];
    ds_voice_snapshot(st, sizeof(st), u, sizeof(u), r, sizeof(r));
    if (!u[0] && !r[0]) {
        snprintf(buf, cap,
            "DeepSeek 语音助手\n\n"
            "在主屏长按 OK 可以直接唤醒并开始说话。\n"
            "按 OK 开始说话，说完再按 OK；识别、思考、播报自动进行，回复会朗读。\n\n"
            "请先在手机浏览器打开 http://192.168.4.1/ 的 DeepSeek 页保存 API Key，并让设备连上可上网的 Wi-Fi。\n");
    } else {
        snprintf(buf, cap, "你：%s\n\nDeepSeek：%s", u, r);
    }
}

static void draw_deepseek(Canvas *c)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG);
    draw_status_bar(c);
    draw_page_title(c, "DeepSeek", NULL);
    char st[128], u[512], r[2048];
    ds_voice_snapshot(st, sizeof(st), u, sizeof(u), r, sizeof(r));
    ds_voice_state_t vst = ds_voice_state();
    uint16_t scol = vst == DS_VOICE_ERROR ? RGB565(255,90,100) :
                    (vst == DS_VOICE_RECORDING ? RGB565(90,220,130) : C_DIM);
    draw_text(c, 10, 44, st[0] ? st : "按 OK 开始说话", scol, 1);
    fill_rect(c, 0, 64, AIOS_W, 1, RGB565(32,42,58));
    ui_ds_build_text(ui.text, sizeof(ui.text));
    int total = wrap_line_count(ui.text, AIOS_W - 12, 1);
    int visible = (298 - 70) / 16;
    if (visible < 1) visible = 1;
    int max_scroll = total > visible ? total - visible : 0;
    if (ui.ds_scroll > max_scroll) ui.ds_scroll = max_scroll;
    if (ui.ds_scroll < 0) ui.ds_scroll = 0;
    draw_wrapped(c, 6, 70, AIOS_W - 12, ui.text, C_TEXT, 1, 16, ui.ds_scroll, visible);
    draw_text(c, 6, 301, "OK说话  长上历史  长OK返回", C_DIM, 1);
}

static void draw_text_screen(Canvas *c)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG);
    draw_status_bar(c);
    if (ui.center_text) {
        char tmp[512];
        snprintf(tmp, sizeof(tmp), "%s", ui.text);
        int lines = 1, maxw = 0, curw = 0;
        for (const char *p = tmp; *p; p++) {
            if (*p == '\n') { if (curw > maxw) maxw = curw; lines++; curw = 0; }
            else curw += ((unsigned char)*p < 0x80) ? 8 : 16;
        }
        if (curw > maxw) maxw = curw;
        int scale = (lines <= 3 && maxw * 2 <= AIOS_W - 20) ? 2 : 1;
        int line_h = (scale == 2 ? 32 : 16) + 8;
        int total_h = lines * line_h;
        int y = 18 + (AIOS_H - 18 - total_h) / 2;
        if (y < 24) y = 24;
        char *save = NULL;
        for (char *ln = strtok_r(tmp, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
            draw_text_center(c, AIOS_W / 2, y, ln, C_TEXT, scale);
            y += line_h;
        }
        draw_text_center(c, AIOS_W / 2, 301, "OK 返回", C_DIM, 1);
        return;
    }
    draw_page_title(c, ui.title, NULL);
    fill_round_rect(c, 8, 52, AIOS_W - 16, 238, 12, C_CARD);
    int width = AIOS_W - 28;
    int total = wrap_line_count(ui.text, width, 1);
    int visible = (282 - 58) / 20;
    if (visible < 1) visible = 1;
    int max_scroll = total > visible ? total - visible : 0;
    if (ui.text_scroll > max_scroll) ui.text_scroll = max_scroll;
    if (ui.text_scroll < 0) ui.text_scroll = 0;
    draw_wrapped(c, 14, 58, width, ui.text, C_TEXT, 1, 20, ui.text_scroll, visible);
    draw_text(c, 6, 301, "上下滚动  OK返回", C_DIM, 1);
}


static void draw_lock_screen(Canvas *c)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, RGB565(3, 5, 10));
    char tbuf[16], dbuf[32];
    if (time_is_set()) {
        time_fmt(tbuf, sizeof(tbuf), "%H:%M");
        time_fmt(dbuf, sizeof(dbuf), "%Y-%m-%d");
    } else { snprintf(tbuf, sizeof(tbuf), "--:--"); snprintf(dbuf, sizeof(dbuf), "--"); }
    draw_text_center(c, AIOS_W / 2, 28, "AIOS Passport", C_DIM, 1);
    draw_text_center(c, AIOS_W / 2, 104, tbuf, C_WHITE, 3);
    draw_text_center(c, AIOS_W / 2, 166, dbuf, C_DIM, 1);
    draw_text_center(c, AIOS_W / 2, 242, "已锁定", RGB565(120, 160, 220), 1);
    draw_text_center(c, AIOS_W / 2, 284, "按 OK 进入系统", C_DIM, 1);
}

static void draw_clock(Canvas *c)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG);
    draw_status_bar(c);
    draw_text_center(c, AIOS_W / 2, 26, "时钟", C_TEXT, 1);
    char tbuf[16], dbuf[32];
    if (time_is_set()) {
        time_fmt(tbuf, sizeof(tbuf), "%H:%M:%S");
        time_fmt(dbuf, sizeof(dbuf), "%Y-%m-%d");
    } else { snprintf(tbuf, sizeof(tbuf), "--:--:--"); snprintf(dbuf, sizeof(dbuf), "--"); }
    draw_text_center(c, AIOS_W / 2, 110, tbuf, C_WHITE, 3);
    draw_text_center(c, AIOS_W / 2, 175, dbuf, C_DIM, 1);
    if (!time_is_set()) {
        draw_text_center(c, AIOS_W / 2, 210, "时间未同步：打开网页后自动同步", C_DIM, 1);
    }
    draw_text_center(c, AIOS_W / 2, 245, "长OK返回", C_DIM, 1);
}

static void format_elapsed(int64_t us, char *buf, size_t n)
{
    int total_cs = (int)(us / 10000);
    int cs = total_cs % 100;
    int sec = (total_cs / 100) % 60;
    int min = (total_cs / 6000) % 100;
    snprintf(buf, n, "%02d:%02d.%02d", min, sec, cs);
}

static void draw_timer(Canvas *c)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG);
    draw_status_bar(c);
    draw_text_center(c, AIOS_W / 2, 26, "计时", C_TEXT, 1);
    int64_t us = ui.timer_acc_us + (ui.timer_running ? esp_timer_get_time() - ui.timer_start_us : 0);
    char buf[24]; format_elapsed(us, buf, sizeof(buf));
    draw_text_center(c, AIOS_W / 2, 110, buf, C_WHITE, 3);
    draw_text_center(c, AIOS_W / 2, 170, ui.timer_running ? "RUNNING" : "STOPPED", ui.timer_running ? RGB565(80,220,130) : C_DIM, 1);
    draw_text_center(c, AIOS_W / 2, 215, "OK开始/停止  UP重置", C_TEXT, 1);
    draw_text_center(c, AIOS_W / 2, 245, "长OK返回", C_DIM, 1);
}

static bool is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int days_in_month(int y, int m) { static const int d[] = {31,28,31,30,31,30,31,31,30,31,30,31}; if (m == 2 && is_leap(y)) return 29; return d[(m - 1) % 12]; }

static void draw_calendar(Canvas *c)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG);
    draw_status_bar(c);
    draw_text_center(c, AIOS_W / 2, 22, "日历", C_TEXT, 1);
    time_t now = time(NULL); struct tm base;
    if (time_is_set()) localtime_r(&now, &base);
    else { memset(&base, 0, sizeof(base)); base.tm_year = 126; base.tm_mon = 0; base.tm_mday = 1; base.tm_hour = 12; }
    base.tm_mon += ui.month_offset;
    base.tm_mday = 1; base.tm_hour = 12;
    mktime(&base);
    int year = base.tm_year + 1900, month = base.tm_mon + 1;
    char mstr[24]; snprintf(mstr, sizeof(mstr), "%04d-%02d", year, month);
    draw_text_center(c, AIOS_W / 2, 48, mstr, C_WHITE, 2);
    static const char *wd = "Mo Tu We Th Fr Sa Su";
    int cell = 30, x0 = (AIOS_W - 7 * cell) / 2;
    for (int i = 0; i < 7; i++) {
        char s[3] = { wd[i*3], wd[i*3+1], 0 };
        draw_text_center(c, x0 + i * cell + cell / 2, 82, s, C_DIM, 1);
    }
    int first_col = (base.tm_wday + 6) % 7;
    int days = days_in_month(year, month);
    int row = 0, col = first_col;
    for (int d = 1; d <= days; d++) {
        int cx = x0 + col * cell + cell / 2;
        int y = 102 + row * 24;
        if (ui.month_offset == 0 && time_is_set()) {
            struct tm nowm; localtime_r(&now, &nowm);
            if (d == nowm.tm_mday && month == nowm.tm_mon + 1 && year == nowm.tm_year + 1900) {
                fill_rect(c, cx - 11, y - 2, 22, 17, C_ACCENT);
            }
        }
        char ds[4]; snprintf(ds, sizeof(ds), "%d", d);
        draw_text_center(c, cx, y, ds, C_WHITE, 1);
        col++; if (col >= 7) { col = 0; row++; }
    }
    draw_text_center(c, AIOS_W / 2, 270, "上下切换月份  OK今天", C_DIM, 1);
    draw_text_center(c, AIOS_W / 2, 294, "长OK返回", C_DIM, 1);
}

static void draw_reboot(Canvas *c)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG);
    draw_status_bar(c);
    draw_text_center(c, AIOS_W / 2, 40, "重启", C_TEXT, 1);
    draw_text_center(c, AIOS_W / 2, 110, "重启设备？", C_WHITE, 1);
    draw_text_center(c, AIOS_W / 2, 150, "OK 确认重启", C_TEXT, 1);
    draw_text_center(c, AIOS_W / 2, 176, "DOWN 取消", C_DIM, 1);
    draw_text_center(c, AIOS_W / 2, 220, "长OK返回", C_DIM, 1);
}

static void draw_screen(Canvas *c)
{
    static const uint16_t cols[] = { RGB565(255,255,255), RGB565(255,0,0), RGB565(0,220,60), RGB565(0,90,255), RGB565(0,0,0) };
    uint16_t col = cols[ui.screen_idx % 5];
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, col);
    uint16_t tc = (ui.screen_idx % 5 == 0) ? C_BLACK : C_WHITE;
    draw_text_center(c, AIOS_W / 2, 12, "OK换色  长OK返回", tc, 1);
}

static void render_strip(Canvas *c)
{
    switch (ui.mode) {
    case UI_HOME: draw_home(c); break;
    case UI_LIST: draw_list(c); break;
    case UI_TEXT: draw_text_screen(c); break;
    case UI_CLOCK: draw_clock(c); break;
    case UI_TIMER: draw_timer(c); break;
    case UI_CALENDAR: draw_calendar(c); break;
    case UI_REBOOT: draw_reboot(c); break;
    case UI_SCREEN: draw_screen(c); break;
    case UI_FOLDER: draw_folder(c); break;
    case UI_NETWORKS: draw_networks(c); break;
    case UI_DEEPSEEK: draw_deepseek(c); break;
    case UI_LOCK: draw_lock_screen(c); break;
    case UI_MINIAPP: mini_draw(ui.app, c); break;
    default: fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG); break;
    }
}

static void ui_render_region(int want_y0, int want_y1)
{
    if (ui.mode == UI_LOCK && !ui.lock_clock) return;
    int y0 = want_y0 < 0 ? 0 : want_y0;
    int y1 = want_y1 > AIOS_H ? AIOS_H : want_y1;
    if (y1 <= y0) return;
    int start = (y0 / AIOS_STRIP_H) * AIOS_STRIP_H;
    int bi = 0;
    for (int y = start; y < y1; y += AIOS_STRIP_H) {
        int h = AIOS_H - y < AIOS_STRIP_H ? AIOS_H - y : AIOS_STRIP_H;
        display_acquire_buffer();
        Canvas c = { .buf = s_strip[bi], .y0 = y, .h = h };
        render_strip(&c);
        display_submit_async(y, h, s_strip[bi]);
        bi ^= 1;
    }
    display_wait_idle();
}

static void ui_render_display(void)
{
    ui_render_region(0, AIOS_H);
}

/* ------------------------------ input ---------------------------------- */
static bool handle_event_list(input_event_t ev)
{
    if (ui.app == APP_SETTINGS && ui.volume_edit) {
        bool up = ev == INPUT_UP || ev == INPUT_UP_LONG;
        bool down = ev == INPUT_DOWN || ev == INPUT_DOWN_LONG;
        if (up || down) {
            int v = cfg_get_u8("volume", 70);
            int step = (ev == INPUT_UP_LONG || ev == INPUT_DOWN_LONG) ? 20 : 5;
            v += up ? step : -step;
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            cfg_set_u8("volume", (uint8_t)v);
            bsp_audio_set_volume((uint8_t)v);
            int keep = ui.sel;
            load_settings();
            ui.sel = item_selectable(keep) ? keep : first_selectable();
            return true;
        }
        if (ev == INPUT_OK || ev == INPUT_OK_LONG) {
            ui.volume_edit = false;
            int keep = ui.sel;
            load_settings();
            ui.sel = item_selectable(keep) ? keep : first_selectable();
            return true;
        }
        return true;
    }
    if (ev == INPUT_UP) { int n = move_selectable(ui.sel, -1); if (n != ui.sel) { ui.sel = n; return true; } return false; }
    if (ev == INPUT_DOWN) { int n = move_selectable(ui.sel, 1); if (n != ui.sel) { ui.sel = n; return true; } return false; }
    if (ev == INPUT_OK) { ui_activate_item(); return true; }
    if (ev == INPUT_UP_LONG) { ui_delete_selected(); return true; }
    if (ev == INPUT_OK_LONG || ev == INPUT_HOME) { ui.mode = UI_HOME; ui.app = -1; return true; }
    return false;
}

static bool ui_handle_event(input_event_t ev)
{
    int64_t now = esp_timer_get_time();
    if (ui.mode == UI_LOCK) {
        if (!ui.lock_clock) {
            if (ev == INPUT_OK || ev == INPUT_OK_LONG) {
                display_set_backlight(cfg_get_u8("brightness", 100));
                ui.lock_clock = true;
                ui.last_active_us = now;
            }
        } else if (ev == INPUT_OK || ev == INPUT_OK_LONG) {
            ui.mode = UI_HOME;
            ui.app = -1;
            ui.lock_clock = false;
            ui.last_active_us = now;
        }
        return true;
    }
    ui.last_active_us = now;
    if (ev == INPUT_HOME) {
        if (ui.mode == UI_DEEPSEEK) ds_voice_abort();
        if (ui.mode == UI_MINIAPP) mini_exit(ui.app);
        ui.volume_edit = false;
        ui.mode = UI_HOME; ui.app = -1; return true;
    }
    switch (ui.mode) {
    case UI_HOME: {
        int page = ui.home_page;
        if (page < 0 || page >= HOME_PAGE_COUNT) { page = 0; ui.home_page = 0; }
        int count = home_page_counts[page];
        if (ev == INPUT_UP) { ui.home_sel = (ui.home_sel + count - 1) % count; return true; }
        if (ev == INPUT_DOWN) { ui.home_sel = (ui.home_sel + 1) % count; return true; }
        if (ev == INPUT_UP_LONG) {
            ui.home_page = (page + 1) % HOME_PAGE_COUNT;
            ui.home_sel = 0;
            return true;
        }
        if (ev == INPUT_DOWN_LONG) { ui_lock_now(); return true; }
        if (ev == INPUT_OK) {
            const home_cell_t *cell = &home_page_items[page][ui.home_sel];
            if (cell->folder >= 0) {
                ui.folder = cell->folder;
                ui.folder_sel = 0;
                ui.folder_scroll = 0;
                ui.mode = UI_FOLDER;
            } else {
                ui_open_app(cell->app);
            }
            return true;
        }
        if (ev == INPUT_OK_LONG) {
            ui_open_app(APP_DEEPSEEK);
            ds_voice_start();
            return true;
        }
        return false;
    }
    case UI_LIST: return handle_event_list(ev);
    case UI_FOLDER: {
        int folder = (ui.folder >= 0 && ui.folder < HOME_FOLDER_COUNT) ? ui.folder : 0;
        int count = folder_counts[folder];
        if (count < 1) return false;
        if (ev == INPUT_UP) { ui.folder_sel = (ui.folder_sel + count - 1) % count; return true; }
        if (ev == INPUT_DOWN) { ui.folder_sel = (ui.folder_sel + 1) % count; return true; }
        if (ev == INPUT_UP_LONG) { ui.folder_sel = (ui.folder_sel + count - 6) % count; return true; }
        if (ev == INPUT_DOWN_LONG) { ui.folder_sel = (ui.folder_sel + 6) % count; return true; }
        if (ev == INPUT_OK) { ui_open_app(folder_apps[folder][ui.folder_sel]); return true; }
        if (ev == INPUT_OK_LONG) { ui.mode = UI_HOME; ui.app = -1; return true; }
        return false;
    }
    case UI_NETWORKS:
        if (ev == INPUT_UP) { if (ui.sel > 0) { ui.sel--; return true; } return false; }
        if (ev == INPUT_DOWN) { if (ui.sel + 1 < ui.nitems) { ui.sel++; return true; } return false; }
        if (ev == INPUT_OK) {
            if (ui.sel >= 0 && ui.sel < ui.nitems) {
                int idx = atoi(ui.items[ui.sel].value);
                if (net_saved_connect(idx)) {
                    load_networks();
                    if (ui.sel >= ui.nitems) ui.sel = ui.nitems ? ui.nitems - 1 : 0;
                    aios_log("saved network switch -> %s", ui.items[ui.sel].label);
                    return true;
                }
            }
            return false;
        }
        if (ev == INPUT_OK_LONG) { ui_open_app(APP_SETTINGS); return true; }
        return false;
    case UI_DEEPSEEK: {
        if (ev == INPUT_OK) { ds_voice_toggle(); return true; }
        if (ev == INPUT_UP || ev == INPUT_DOWN) {
            ui_ds_build_text(ui.text, sizeof(ui.text));
            int total = wrap_line_count(ui.text, AIOS_W - 12, 1);
            int visible = (298 - 70) / 16;
            int maxs = total > visible ? total - visible : 0;
            if (ev == INPUT_UP && ui.ds_scroll > 0) ui.ds_scroll--;
            if (ev == INPUT_DOWN && ui.ds_scroll < maxs) ui.ds_scroll++;
            return true;
        }
        if (ev == INPUT_UP_LONG) {
            if (!ds_history_pretty(ui.text, UI_TEXT_CAP)) snprintf(ui.text, UI_TEXT_CAP, "（暂无历史对话）\n");
            snprintf(ui.title, sizeof(ui.title), "%s", "历史");
            ui.text_scroll = 0;
            ui.return_mode = UI_DEEPSEEK;
            ui.return_app = APP_DEEPSEEK;
            ui.mode = UI_TEXT;
            return true;
        }
        if (ev == INPUT_OK_LONG) { ds_voice_abort(); ui.mode = UI_HOME; ui.app = -1; return true; }
        return false;
    }
    case UI_MINIAPP:
        if (mini_event(ui.app, ev)) return true;
        if (ev == INPUT_OK_LONG) { mini_exit(ui.app); ui.mode = UI_HOME; ui.app = -1; return true; }
        return false;
    case UI_TEXT: {
        if (ui.center_text) {
            if (ev == INPUT_OK || ev == INPUT_OK_LONG) { ui_return_from_text(); return true; }
            return true;
        }
        int total = wrap_line_count(ui.text, AIOS_W - 12, 1);
        int visible = (298 - 46) / 16;
        int maxs = total > visible ? total - visible : 0;
        if (ev == INPUT_UP) { if (ui.text_scroll > 0) { ui.text_scroll--; return true; } return false; }
        if (ev == INPUT_DOWN) { if (ui.text_scroll < maxs) { ui.text_scroll++; return true; } return false; }
        if (ev == INPUT_OK || ev == INPUT_OK_LONG) { ui_return_from_text(); return true; }
        return false;
    }
    case UI_CLOCK:
        if (ev == INPUT_OK_LONG || ev == INPUT_OK) { ui.mode = UI_HOME; ui.app = -1; return true; }
        return false;
    case UI_TIMER:
        if (ev == INPUT_OK) {
            if (ui.timer_running) { ui.timer_acc_us += esp_timer_get_time() - ui.timer_start_us; ui.timer_running = false; }
            else { ui.timer_start_us = esp_timer_get_time(); ui.timer_running = true; }
            s_last_periodic = 0;
            return true;
        }
        if (ev == INPUT_UP) { ui.timer_acc_us = 0; ui.timer_start_us = esp_timer_get_time(); return true; }
        if (ev == INPUT_OK_LONG || ev == INPUT_HOME) { ui.timer_running = false; ui.mode = UI_HOME; ui.app = -1; return true; }
        return false;
    case UI_CALENDAR:
        if (ev == INPUT_UP) { ui.month_offset--; return true; }
        if (ev == INPUT_DOWN) { ui.month_offset++; return true; }
        if (ev == INPUT_OK) { ui.month_offset = 0; return true; }
        if (ev == INPUT_OK_LONG) { ui.mode = UI_HOME; ui.app = -1; return true; }
        return false;
    case UI_REBOOT:
        if (ev == INPUT_OK) { sys_reboot_later(200); return true; }
        if (ev == INPUT_DOWN || ev == INPUT_OK_LONG) { ui.mode = UI_HOME; ui.app = -1; return true; }
        return false;
    case UI_SCREEN:
        if (ev == INPUT_OK || ev == INPUT_DOWN) { ui.screen_idx = (ui.screen_idx + 1) % 5; return true; }
        if (ev == INPUT_UP) { ui.screen_idx = (ui.screen_idx + 4) % 5; return true; }
        if (ev == INPUT_OK_LONG) { ui.mode = UI_HOME; ui.app = -1; return true; }
        return false;
    default: return false;
    }
}

static volatile uint32_t s_ui_heartbeat;
static volatile uint32_t s_last_render_us;
uint32_t ui_heartbeat_count(void) { return s_ui_heartbeat; }
uint32_t ui_last_render_ms(void) { return s_last_render_us / 1000; }

static void ui_task(void *arg)
{
    (void)arg;
    for (;;) {
        s_ui_heartbeat++;
        uint32_t hf = heap_caps_get_free_size(MALLOC_CAP_8BIT);
        if (hf < ui.min_heap) ui.min_heap = hf;
        input_event_t ev;
        QueueHandle_t q = input_queue();
        int wait_ms = (ui.mode == UI_MINIAPP) ? 80 : 150;
        BaseType_t got = q ? xQueueReceive(q, &ev, pdMS_TO_TICKS(wait_ms)) : pdFALSE;
        if (!q) vTaskDelay(pdMS_TO_TICKS(wait_ms));
        xSemaphoreTake(s_ui_lock, portMAX_DELAY);
        ui_mode_t prev_mode = ui.mode;
        int prev_app = ui.app, prev_sel = ui.sel, prev_scroll = ui.scroll;
        int prev_home_sel = ui.home_sel, prev_home_page = ui.home_page;
        bool event_changed = false, aux_changed = false;
        bool nav_only = got == pdTRUE && (ev == INPUT_UP || ev == INPUT_DOWN);
        if (got == pdTRUE) event_changed = ui_handle_event(ev);
        int64_t now = esp_timer_get_time();
        static int64_t s_last_batt_us = 0;
        if (now - s_last_batt_us >= 5000000) {
            s_last_batt_us = now;
            int bs = battery_soc();
            if (bs != ui.bat_soc) { ui.bat_soc = bs; aux_changed = true; }
        }
        if (ui.mode == UI_MINIAPP) {
            int ms = mini_refresh_ms(ui.app);
            if (ms > 0 && now - s_last_periodic >= (int64_t)ms * 1000) {
                s_last_periodic = now;
                mini_tick(ui.app);
                aux_changed = true;
            }
        } else if (ui.mode == UI_CLOCK || ui.mode == UI_DEEPSEEK || (ui.mode == UI_TIMER && ui.timer_running) || (ui.mode == UI_LOCK && ui.lock_clock)) {
            if (now - s_last_periodic >= 200000) { s_last_periodic = now; aux_changed = true; }
        } else {
            int minute = (int)(time(NULL) / 60);
            if (minute != ui.last_minute) { ui.last_minute = minute; aux_changed = true; }
        }
        if (ui.mode != UI_LOCK) {
            ds_voice_state_t vst = ds_voice_state();
            bool vbusy = vst == DS_VOICE_RECORDING || vst == DS_VOICE_ASR || vst == DS_VOICE_CHAT || vst == DS_VOICE_TTS;
            if (vbusy) {
                ui.last_active_us = now;
            } else {
                int alc = autolock_seconds();
                if (alc > 0 && ui.last_active_us > 0 && now - ui.last_active_us >= (int64_t)alc * 1000000) {
                    ui_lock_now();
                    event_changed = false;
                    aux_changed = false;
                }
            }
        }
        bool changed = event_changed || aux_changed;
        if (changed) {
            bool partial = false;
            int dy0 = 0, dy1 = AIOS_H;
            if (nav_only && event_changed && !aux_changed && prev_mode == ui.mode) {
                if (ui.mode == UI_HOME && ui.home_page == prev_home_page && ui.home_sel != prev_home_sel) {
                    int a = prev_home_sel / 4, b = ui.home_sel / 4;
                    if (a > b) { int t = a; a = b; b = t; }
                    dy0 = 40 + a * 72 - 8;
                    dy1 = 40 + b * 72 + 56;
                    partial = true;
                } else if (ui.mode == UI_LIST && ui.app == prev_app && ui.scroll == prev_scroll && ui.sel != prev_sel) {
                    int a = prev_sel - ui.scroll, b = ui.sel - ui.scroll;
                    if (a >= 0 && b >= 0 && a < 10 && b < 10) {
                        if (a > b) { int t = a; a = b; b = t; }
                        dy0 = 52 + a * 24 - 5;
                        dy1 = 52 + b * 24 + 24;
                        partial = true;
                    }
                }
            }
            int64_t rt0 = esp_timer_get_time();
            if (partial) ui_render_region(dy0, dy1);
            else ui_render_display();
            s_last_render_us = (uint32_t)(esp_timer_get_time() - rt0);
        }
        xSemaphoreGive(s_ui_lock);
    }
}

void ui_open_deepseek_external(void)
{
    if (!s_ui_lock) return;
    xSemaphoreTake(s_ui_lock, portMAX_DELAY);
    ui.app = APP_DEEPSEEK;
    ui.mode = UI_DEEPSEEK;
    ui.ds_scroll = 0;
    xSemaphoreGive(s_ui_lock);
}

void ui_set_wallpaper_external(const char *value)
{
    if (!s_ui_lock) return;
    xSemaphoreTake(s_ui_lock, portMAX_DELAY);
    snprintf(ui.wallpaper, sizeof(ui.wallpaper), "%s", (value && value[0]) ? value : "b0");
    if (ui.mode == UI_HOME) ui_render_display();
    xSemaphoreGive(s_ui_lock);
}

bool ui_capture_screen_to_file(const char *logical_path)
{
    if (!s_ui_lock) return false;
    xSemaphoreTake(s_ui_lock, portMAX_DELAY);
    char vp[600]; bool ok = false;
    if (files_path(logical_path, vp, sizeof(vp))) {
        FILE *f = fopen(vp, "wb");
        if (f) {
            ok = true;
            for (int y = 0; y < AIOS_H; y += AIOS_STRIP_H) {
                int h = AIOS_H - y < AIOS_STRIP_H ? AIOS_H - y : AIOS_STRIP_H;
                Canvas c = { .buf = s_strip[0], .y0 = y, .h = h };
                render_strip(&c);
                if (fwrite(s_strip[0], 1, (size_t)AIOS_W * h * 2, f) != (size_t)AIOS_W * h * 2) { ok = false; break; }
            }
            fclose(f);
        }
    }
    xSemaphoreGive(s_ui_lock);
    return ok;
}

void ui_start(void)
{
    if (s_ui_ready) return;
    s_ui_lock = xSemaphoreCreateMutex();
    memset(&ui, 0, sizeof(ui));
    ui.mode = UI_HOME; ui.app = -1; ui.home_sel = 0;
    ui.home_page = 0; ui.folder = 0; ui.folder_sel = 0;
    cfg_get_str("wallpaper", "b0", ui.wallpaper, sizeof(ui.wallpaper));
    ui.last_minute = -1;
    ui.last_active_us = esp_timer_get_time();
    ui.lock_clock = false;
    ui.volume_edit = false;
    ui.center_text = false;
    ui.bat_soc = -1;
    ui.min_heap = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    s_ui_ready = true;
    xTaskCreate(ui_task, "ui", 16384, NULL, 5, NULL);
    ESP_LOGI(TAG, "UI ready");
}
