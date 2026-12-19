#!/usr/bin/env python3
"""Generate the pixel fonts and app icons for AIOS Passport.

Requires Pillow and the Noto fonts (SIL Open Font License) in tools/fonts/.
Run tools/fetch_fonts.sh first, then:
    python3 tools/gen_assets.py
Outputs main/fonts.c/h and main/icons.c/h.
"""
from PIL import Image, ImageDraw, ImageFont
from pathlib import Path
import struct, math, sys, os

ROOT = Path(__file__).resolve().parent.parent
MAIN = ROOT / 'main'
FONT_DIR = Path(os.environ.get('AIOS_FONT_DIR', str(Path(__file__).resolve().parent / 'fonts')))
CN_FONT = os.environ.get('AIOS_CN_FONT', str(FONT_DIR / 'NotoSansCJKsc-Regular.otf'))
MONO_FONT = os.environ.get('AIOS_MONO_FONT', str(FONT_DIR / 'NotoSansMono-Regular.ttf'))
for _font in (CN_FONT, MONO_FONT):
    if not Path(_font).is_file():
        sys.exit('Missing font: %s\nRun tools/fetch_fonts.sh first.' % _font)

# ---------------------------------------------------------------------------
# 8x12 ASCII font (codepoints 32..126), 1 byte per row (bit7 = leftmost pixel)
# ---------------------------------------------------------------------------
GLYPH_THRESHOLD = 64

def make_ascii():
    # Keep a shared baseline across all ASCII glyphs, but center the glyph box
    # vertically inside the 8x12 cell. Menlo and Noto Sans Mono have different
    # ascender/descender metrics, so using a hard-coded y offset clips descenders.
    size = 11
    while True:
        f = ImageFont.truetype(MONO_FONT, size)
        boxes = {}
        for cp in range(32, 127):
            ch = chr(cp)
            bb = f.getbbox(ch)
            if bb:
                boxes[cp] = bb
        min_top = min(bb[1] for bb in boxes.values())
        max_bottom = max(bb[3] for bb in boxes.values())
        max_width = max(bb[2] - bb[0] for bb in boxes.values())
        if max_bottom - min_top <= 12 and max_width <= 8:
            break
        size -= 1
        if size < 8:
            sys.exit('ASCII font does not fit in 8x12')
    yoff = (12 - (max_bottom - min_top)) // 2 - min_top
    glyphs = []
    for cp in range(32, 127):
        ch = chr(cp)
        im = Image.new('L', (8, 12), 0)
        d = ImageDraw.Draw(im)
        bb = boxes.get(cp)
        if bb:
            xoff = (8 - (bb[2] - bb[0])) // 2 - bb[0]
            d.text((xoff, yoff), ch, font=f, fill=255)
        rows = []
        for y in range(12):
            b = 0
            for x in range(8):
                if im.getpixel((x, y)) >= GLYPH_THRESHOLD:
                    b |= 1 << (7 - x)
            rows.append(b)
        glyphs.append(rows)
    return glyphs

# ---------------------------------------------------------------------------
# 16x16 CJK font: GB2312 level-1 (3755 chars) + a few punctuation marks
# ---------------------------------------------------------------------------
def gb2312_level1():
    chars = set()
    for hi in range(0xB0, 0xF8):
        for lo in range(0xA1, 0xFF):
            try:
                ch = bytes((hi, lo)).decode('gb2312')
            except UnicodeDecodeError:
                continue
            if '\u4e00' <= ch <= '\u9fff':
                chars.add(ch)
    # common symbols/full-width punctuation used in filenames or UI
    for ch in '，。：；！？（）【】《》、“”‘’—…·￥':
        chars.add(ch)
    return sorted(chars, key=ord)

def make_cjk():
    chars = gb2312_level1()
    size = 15
    while True:
        f = ImageFont.truetype(CN_FONT, size)
        boxes = {}
        for ch in chars:
            bb = f.getbbox(ch)
            if bb:
                boxes[ch] = bb
        min_top = min(bb[1] for bb in boxes.values())
        max_bottom = max(bb[3] for bb in boxes.values())
        max_width = max(bb[2] - bb[0] for bb in boxes.values())
        if max_bottom - min_top <= 16 and max_width <= 16:
            break
        size -= 1
        if size < 10:
            sys.exit('CJK font does not fit in 16x16')
    yoff = (16 - (max_bottom - min_top)) // 2 - min_top
    entries = []
    for ch in chars:
        im = Image.new('L', (16, 16), 0)
        d = ImageDraw.Draw(im)
        bb = boxes.get(ch)
        if bb:
            xoff = (16 - (bb[2] - bb[0])) // 2 - bb[0]
            d.text((xoff, yoff), ch, font=f, fill=255)
        bits = bytearray()
        for y in range(16):
            row = 0
            for x in range(16):
                if im.getpixel((x, y)) >= GLYPH_THRESHOLD:
                    row |= 1 << (15 - x)
            bits += struct.pack('>H', row)
        entries.append((ord(ch), bytes(bits)))
    return entries

# ---------------------------------------------------------------------------
# App icons 32x32 RGB565 + 1bpp alpha mask
# ---------------------------------------------------------------------------
APPS = [
    # (key, label, icon_char, top color, bottom color)
    ('files',      '文件', '文', (64, 156, 255), (20, 90, 210)),
    ('settings',   '设置', '设', (150, 160, 175), (70, 78, 92)),
    ('terminal',   '终端', '终', (40, 44, 54), (8, 10, 14)),
    ('scripts',    '脚本', '脚', (255, 160, 64), (205, 90, 20)),
    ('installer',  '安装', '装', (52, 199, 125), (20, 125, 75)),
    ('wallpapers', '壁纸', '壁', (255, 120, 160), (185, 40, 110)),
    ('web',        '网页', '网', (40, 170, 210), (15, 105, 150)),
    ('notes',      '笔记', '笔', (255, 205, 70), (215, 150, 20)),
    ('clock',      '时钟', '时', (45, 50, 70), (15, 18, 30)),
    ('timer',      '计时', '计', (240, 90, 90), (180, 35, 45)),
    ('calendar',   '日历', '历', (250, 80, 70), (190, 35, 35)),
    ('system',     '系统', '系', (110, 125, 145), (45, 55, 75)),
    ('about',      '关于', '关', (90, 130, 250), (45, 70, 190)),
    ('help',       '帮助', '助', (120, 200, 80), (55, 130, 35)),
    ('reboot',     '重启', '重', (255, 150, 60), (195, 75, 20)),
    ('firmware',   '固件', '固', (110, 90, 230), (55, 35, 160)),
    ('apps',       '应用', '用', (170, 110, 250), (95, 45, 190)),
    ('wifi',       '无线', '无', (60, 190, 190), (15, 115, 130)),
    ('screen',     '屏幕', '屏', (245, 245, 245), (180, 185, 195)),
    ('logs',       '日志', '日', (140, 145, 150), (75, 80, 88)),
    ('deepseek',   'DeepSeek', 'D', (74, 122, 255), (35, 52, 172)),
    # 实用工具（顺序必须与 ui.c 的 APP_T_* 一致）
    ('t_decibel',    '分贝检测', '分', (90, 200, 220), (20, 110, 140)),
    ('t_stopwatch',  '秒表', '秒', (120, 150, 255), (50, 70, 180)),
    ('t_calc',       '计算器', '算', (170, 180, 200), (70, 80, 105)),
    ('t_unit',       '单位换算', '换', (100, 210, 160), (30, 120, 85)),
    ('t_random',     '随机数', '随', (250, 180, 80), (180, 90, 25)),
    ('t_password',   '密码生成', '密', (230, 110, 130), (150, 40, 70)),
    ('t_days',       '倒数日', '倒', (250, 140, 100), (175, 70, 30)),
    ('t_world',      '世界时钟', '世', (80, 160, 230), (30, 80, 160)),
    ('t_pomodoro',   '番茄钟', '番', (250, 90, 80), (160, 35, 40)),
    ('t_heap',       '内存信息', '内', (130, 170, 190), (55, 95, 120)),
    ('t_storage',    '存储信息', '存', (110, 190, 110), (45, 120, 55)),
    ('t_keytest',    '按键测试', '键', (180, 160, 230), (85, 60, 150)),
    ('t_screentest', '屏幕测试', '屏', (230, 230, 230), (150, 160, 180)),
    ('t_audiotest',  '音频测试', '音', (250, 160, 200), (170, 75, 135)),
    ('t_palette',    '调色板', '色', (240, 120, 180), (140, 40, 110)),
    ('t_network',    '网络信息', '网', (60, 190, 190), (15, 115, 130)),
    ('t_runtime',    '运行信息', '运', (140, 170, 210), (60, 90, 130)),
    ('t_filestat',   '文件统计', '数', (180, 150, 110), (95, 70, 35)),
    ('t_clean',      '清理缓存', '清', (160, 200, 120), (70, 120, 45)),
    ('t_diag',       '系统自检', '检', (180, 150, 250), (80, 55, 165)),
    # 小游戏（顺序必须与 ui.c 的 APP_G_* 一致）
    ('g_snake',      '贪吃蛇', '蛇', (80, 200, 110), (25, 110, 50)),
    ('g_2048',       '2048', '2', (250, 190, 80), (175, 100, 30)),
    ('g_breakout',   '打砖块', '砖', (230, 130, 90), (150, 60, 30)),
    ('g_guess',      '猜数字', '猜', (120, 160, 240), (45, 75, 165)),
    ('g_rps',        '猜拳', '拳', (250, 150, 180), (160, 65, 100)),
    ('g_tictactoe',  '井字棋', '井', (100, 200, 220), (25, 110, 140)),
    ('g_mines',      '扫雷', '雷', (180, 180, 190), (80, 85, 100)),
    ('g_tetris',     '俄罗斯方块', '俄', (140, 120, 240), (65, 45, 150)),
    ('g_shooter',    '打飞机', '机', (80, 180, 250), (25, 90, 170)),
    ('g_pong',       '弹球', '弹', (250, 200, 90), (165, 110, 25)),
    ('g_memory',     '记忆翻牌', '牌', (120, 210, 170), (40, 120, 85)),
    ('g_slide',      '数字华容', '华', (240, 150, 100), (160, 75, 35)),
    ('g_reaction',   '反应测试', '反', (255, 110, 110), (160, 40, 50)),
    ('g_whack',      '打地鼠', '鼠', (170, 140, 100), (90, 65, 35)),
    ('g_gomoku',     '五子棋', '五', (220, 190, 140), (130, 95, 45)),
    ('g_highlow',    '猜大小', '大', (120, 170, 230), (45, 85, 150)),
    ('g_wheel',      '幸运转盘', '转', (240, 150, 220), (150, 55, 130)),
    ('g_rhythm',     '节奏点击', '节', (100, 210, 200), (30, 115, 115)),
    ('g_catch',      '接苹果', '苹', (250, 90, 90), (160, 35, 40)),
    ('g_dodge',      '躲避陨石', '陨', (130, 130, 160), (60, 60, 95)),
]

def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)

def gradient_icon(c1, c2, glyph):
    S = 4
    W = 32 * S
    im = Image.new('RGBA', (W, W), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    mask = Image.new('L', (W, W), 0)
    dm = ImageDraw.Draw(mask)
    r = 7 * S
    dm.rounded_rectangle((0, 0, W - 1, W - 1), radius=r, fill=255)
    # vertical gradient inside rounded rect
    grad = Image.new('RGB', (W, W), c1)
    gd = ImageDraw.Draw(grad)
    for y in range(W):
        t = y / max(1, W - 1)
        col = tuple(int(c1[i] * (1 - t) + c2[i] * t) for i in range(3))
        gd.line((0, y, W, y), fill=col)
    im = grad.convert('RGBA')
    im.putalpha(mask)
    # top glossy highlight
    hi = Image.new('RGBA', (W, W), (0, 0, 0, 0))
    dh = ImageDraw.Draw(hi)
    dh.rounded_rectangle((2 * S, 2 * S, W - 2 * S, int(W * 0.42)), radius=5 * S, fill=(255, 255, 255, 34))
    im = Image.alpha_composite(im, hi)
    # white glyph
    f = ImageFont.truetype(CN_FONT, 19 * S)
    d = ImageDraw.Draw(im)
    bbox = d.textbbox((0, 0), glyph, font=f)
    gw, gh = bbox[2] - bbox[0], bbox[3] - bbox[1]
    d.text(((W - gw) / 2 - bbox[0], (W - gh) / 2 - bbox[1]), glyph, font=f, fill=(255, 255, 255, 255))
    im = im.resize((32, 32), Image.Resampling.LANCZOS)
    # use a crisp rounded mask at 32px
    m = Image.new('L', (32, 32), 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, 31, 31), radius=7, fill=255)
    rgb = []
    mask_rows = []
    for y in range(32):
        mrow = 0
        for x in range(32):
            r_, g_, b_, a_ = im.getpixel((x, y))
            # composite on transparent; keep color even where alpha low, mask handles shape
            rgb.append(rgb565(r_, g_, b_))
            if m.getpixel((x, y)) >= 128:
                mrow |= 1 << (31 - x)
        mask_rows.append(mrow)
    return rgb, mask_rows

def emit_assets():
    asc = make_ascii()
    cjk = make_cjk()
    print('ASCII glyphs', len(asc), 'CJK glyphs', len(cjk))
    # fonts.c/h
    with (MAIN / 'fonts.h').open('w') as f:
        f.write('''#pragma once
#include <stdint.h>
#include <stddef.h>
#define FONT_ASCII_W 8
#define FONT_ASCII_H 12
#define FONT_CJK_W 16
#define FONT_CJK_H 16
extern const uint8_t font_ascii_8x12[95][12];
extern const uint32_t font_cjk_cp[];
extern const uint8_t font_cjk_bits[][32];
extern const int font_cjk_count;
int font_cjk_lookup(uint32_t cp);
''')
    with (MAIN / 'fonts.c').open('w') as f:
        f.write('// Generated by tools/gen_assets.py from Noto Sans CJK SC / Noto Sans Mono (SIL OFL 1.1).\n// See licenses/ for font licenses.\n#include "fonts.h"\n\n')
        f.write('const uint8_t font_ascii_8x12[95][12] = {\n')
        for rows in asc:
            f.write('  {' + ','.join('0x%02x' % b for b in rows) + '},\n')
        f.write('};\n\n')
        f.write('const uint32_t font_cjk_cp[] = {\n')
        for i in range(0, len(cjk), 16):
            f.write('  ' + ', '.join('0x%04x' % cp for cp, _ in cjk[i:i+16]) + ',\n')
        f.write('};\n')
        f.write('const uint8_t font_cjk_bits[][32] = {\n')
        for cp, bits in cjk:
            f.write('  {' + ','.join('0x%02x' % b for b in bits) + '}, // U+%04X\n' % cp)
        f.write('};\n')
        f.write('const int font_cjk_count = %d;\n\n' % len(cjk))
        f.write('int font_cjk_lookup(uint32_t cp) {\n'
                '    int lo = 0, hi = font_cjk_count - 1;\n'
                '    while (lo <= hi) {\n'
                '        int mid = (lo + hi) >> 1;\n'
                '        uint32_t v = font_cjk_cp[mid];\n'
                '        if (v == cp) return mid;\n'
                '        if (v < cp) lo = mid + 1; else hi = mid - 1;\n'
                '    }\n'
                '    return -1;\n'
                '}\n')
    # icons
    icondata = []
    for key, label, glyph, c1, c2 in APPS:
        rgb, mask = gradient_icon(c1, c2, glyph)
        icondata.append((key, label, rgb, mask))
    with (MAIN / 'icons.h').open('w') as f:
        f.write('''#pragma once
#include <stdint.h>
#define APP_ICON_COUNT %d
#define APP_ICON_SIZE 32
typedef struct { const char *key; const char *label; } app_icon_meta_t;
extern const uint16_t app_icon_rgb[APP_ICON_COUNT][APP_ICON_SIZE*APP_ICON_SIZE];
extern const uint32_t app_icon_mask[APP_ICON_COUNT][APP_ICON_SIZE];
extern const app_icon_meta_t app_icon_meta[APP_ICON_COUNT];
''' % len(APPS))
    with (MAIN / 'icons.c').open('w') as f:
        f.write('// Generated by tools/gen_assets.py; glyphs rasterized from Noto fonts (SIL OFL 1.1).\n// See licenses/ for font licenses.\n#include "icons.h"\n\n')
        f.write('const app_icon_meta_t app_icon_meta[APP_ICON_COUNT] = {\n')
        for key, label, _, _ in icondata:
            f.write('  {"%s", "%s"},\n' % (key, label))
        f.write('};\n\nconst uint16_t app_icon_rgb[APP_ICON_COUNT][APP_ICON_SIZE*APP_ICON_SIZE] = {\n')
        for key, label, rgb, _ in icondata:
            f.write('  { // %s\n' % key)
            for i in range(0, len(rgb), 16):
                f.write('    ' + ','.join('0x%04x' % v for v in rgb[i:i+16]) + ',\n')
            f.write('  },\n')
        f.write('};\n\nconst uint32_t app_icon_mask[APP_ICON_COUNT][APP_ICON_SIZE] = {\n')
        for key, label, _, mask in icondata:
            f.write('  { // %s\n' % key)
            for i in range(0, len(mask), 8):
                f.write('    ' + ','.join('0x%08x' % v for v in mask[i:i+8]) + ',\n')
            f.write('  },\n')
        f.write('};\n')
    print('generated fonts.c/h icons.c/h')

if __name__ == '__main__':
    emit_assets()
