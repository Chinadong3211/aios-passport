/* Included by ui.c: 20 practical tools (APP_T_*). */
#include <math.h>

static struct {
    int db_off, db_tenths, db_peak; bool db_ok, db_read_err;
    int64_t sw_start, sw_acc; bool sw_run;
    int calc_sel, calc_op; double calc_a, calc_b;
    int unit_cat, unit_i; double unit_val;
    int rnd_max, rnd_val;
    int pwd_len; char pwd[24];
    int64_t days_target;
    int world_i;
    int pomo_total, pomo_rem; bool pomo_run; int64_t pomo_end;
    char key_last[32]; int key_count;
    int st_idx;
    bool tone_on, tone_ok; int tone_freq; float tone_phase;
    int pal_sel, pal_r, pal_g, pal_b;
    int fs_scripts, fs_packages, fs_notes, fs_wall, fs_apps; uint64_t fs_bytes;
    uint64_t cache_freed; bool cache_done;
    char diag[512];
} ts;
static int16_t tone_buf[1600];

static const char *tool_unit_cats[] = { "长度", "重量", "温度" };
static const char *tool_units[] = { "米", "厘米", "毫米", "英寸", "英尺", "千克", "克", "磅", "盎司", "摄氏度", "华氏度", "开尔文" };
static const int tool_unit_base[] = { 0, 0, 0, 0, 0, 5, 5, 5, 5, 9, 9, 9 };
static const char *tool_city_names[] = { "北京", "东京", "伦敦", "巴黎", "纽约", "洛杉矶", "悉尼", "莫斯科", "新德里" };
static const int tool_city_off[] = { 480, 540, 0, 60, -300, -480, 660, 180, 330 };

static void tool_frame(Canvas *c, const char *title, const char *foot)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG);
    draw_status_bar(c);
    draw_text(c, 10, 20, title, C_TEXT, 1);
    fill_rect(c, 0, 42, AIOS_W, 1, RGB565(32, 42, 58));
    if (foot) draw_text(c, 6, 301, foot, C_DIM, 1);
}

static void tool_fixed(char *out, size_t n, double v)
{
    if (v != v || v > 1e12 || v < -1e12) { snprintf(out, n, "错误"); return; }
    long long iv = (long long)(v * 100.0 + (v < 0 ? -0.5 : 0.5));
    long long a = iv < 0 ? -iv : iv;
    snprintf(out, n, "%s%lld.%02lld", iv < 0 ? "-" : "", a / 100, a % 100);
}

static void tool_hms(char *out, size_t n, int64_t sec)
{
    if (sec < 0) sec = 0;
    int h = (int)(sec / 3600), m = (int)((sec / 60) % 60), s = (int)(sec % 60);
    snprintf(out, n, "%02d:%02d:%02d", h, m, s);
}

static const char *tool_evname(input_event_t ev)
{
    switch (ev) {
    case INPUT_UP: return "UP";
    case INPUT_DOWN: return "DOWN";
    case INPUT_OK: return "OK";
    case INPUT_UP_LONG: return "长UP";
    case INPUT_DOWN_LONG: return "长DOWN";
    case INPUT_OK_LONG: return "长OK";
    case INPUT_HOME: return "HOME";
    default: return "?";
    }
}

static double tool_unit_to_base(int cat, int i, double v)
{
    if (cat == 0) {
        static const double f[] = { 1.0, 0.01, 0.001, 0.0254, 0.3048 };
        return v * f[i];
    }
    if (cat == 1) {
        static const double f[] = { 1.0, 0.001, 0.45359237, 0.028349523 };
        return v * f[i];
    }
    if (i == 0) return v;
    if (i == 1) return (v - 32.0) * 5.0 / 9.0;
    return v - 273.15;
}

static double tool_unit_from_base(int cat, int i, double v)
{
    if (cat == 0) {
        static const double f[] = { 1.0, 0.01, 0.001, 0.0254, 0.3048 };
        return v / f[i];
    }
    if (cat == 1) {
        static const double f[] = { 1.0, 0.001, 0.45359237, 0.028349523 };
        return v / f[i];
    }
    if (i == 0) return v;
    if (i == 1) return v * 9.0 / 5.0 + 32.0;
    return v + 273.15;
}

static void tool_pwd_gen(void)
{
    static const char cs[] = "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789!@#$%";
    int len = ts.pwd_len;
    if (len < 8) len = 8;
    if (len > 20) len = 20;
    for (int i = 0; i < len; i++) ts.pwd[i] = cs[esp_random() % (sizeof(cs) - 1)];
    ts.pwd[len] = 0;
}

static int tool_count_dir(const char *dir, uint64_t *bytes)
{
    file_entry_t *ents = malloc(sizeof(file_entry_t) * 24);
    if (!ents) return -1;
    int n = files_list(dir, ents, 24), cnt = 0;
    for (int i = 0; i < n; i++) {
        if (ents[i].is_dir) continue;
        cnt++;
        if (bytes) *bytes += ents[i].size;
    }
    free(ents);
    return cnt;
}

static void tool_file_stats(void)
{
    uint64_t b = 0;
    ts.fs_scripts = tool_count_dir("/scripts", &b);
    ts.fs_packages = tool_count_dir("/packages", &b);
    ts.fs_notes = tool_count_dir("/notes", &b);
    ts.fs_wall = tool_count_dir("/wallpapers", &b);
    ts.fs_apps = tool_count_dir("/apps", &b);
    ts.fs_bytes = b;
}

static void tool_diag_run(void)
{
    uint64_t total = 0, freeb = 0; files_usage(&total, &freeb);
    bool conn = false; int rssi = 0; char ip[24] = "";
    net_get_sta(ip, sizeof(ip), &conn, &rssi);
    snprintf(ts.diag, sizeof(ts.diag),
        "系统自检结果：\n"
        "Wi-Fi：%s%s\n"
        "可用内存：%u KB\n"
        "存储：%llu / %llu KB 可用\n"
        "DeepSeek Key：%s\n"
        "音频：%s\n"
        "提示：结果仅作本机检查，不代替专业仪器。",
        conn ? "已连接 " : "未连接", conn ? ip : "",
        (unsigned)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024),
        (unsigned long long)(freeb / 1024), (unsigned long long)(total / 1024),
        ds_has_key() ? "已设置" : "未设置",
        (bsp_audio_init() == ESP_OK) ? "可用" : "初始化失败");
}

static void tool_enter(int app)
{
    switch (app) {
    case APP_T_DECIBEL:
        ts.db_off = 94; ts.db_tenths = 0; ts.db_peak = 0; ts.db_read_err = false;
        ts.db_ok = (bsp_audio_init() == ESP_OK && bsp_audio_set_format(16000, 16, 1) == ESP_OK);
        break;
    case APP_T_STOPWATCH:
        ts.sw_acc = 0; ts.sw_start = 0; ts.sw_run = false; break;
    case APP_T_CALC:
        ts.calc_a = 12.0; ts.calc_b = 7.0; ts.calc_op = 0; ts.calc_sel = 0; break;
    case APP_T_UNIT:
        ts.unit_cat = 0; ts.unit_i = 0; ts.unit_val = 100.0; break;
    case APP_T_RANDOM:
        ts.rnd_max = 100; ts.rnd_val = (int)(esp_random() % 100) + 1; break;
    case APP_T_PASSWORD:
        ts.pwd_len = 12; tool_pwd_gen(); break;
    case APP_T_DAYS:
        ts.days_target = time(NULL) + 30 * 86400; break;
    case APP_T_WORLD:
        ts.world_i = 0; break;
    case APP_T_POMODORO:
        ts.pomo_total = 25 * 60; ts.pomo_rem = ts.pomo_total; ts.pomo_run = false; ts.pomo_end = 0; break;
    case APP_T_KEYTEST:
        snprintf(ts.key_last, sizeof(ts.key_last), "无"); ts.key_count = 0; break;
    case APP_T_SCREENTEST:
        ts.st_idx = 0; break;
    case APP_T_AUDIOTEST:
        ts.tone_on = false; ts.tone_freq = 440; ts.tone_phase = 0;
        ts.tone_ok = (bsp_audio_init() == ESP_OK && bsp_audio_set_format(16000, 16, 1) == ESP_OK);
        if (ts.tone_ok) bsp_audio_set_volume(cfg_get_u8("volume", 70));
        break;
    case APP_T_PALETTE:
        ts.pal_sel = 0; ts.pal_r = 80; ts.pal_g = 140; ts.pal_b = 240; break;
    case APP_T_FILESTAT:
        tool_file_stats(); break;
    case APP_T_CLEAN:
        ts.cache_freed = 0; ts.cache_done = false; break;
    case APP_T_DIAG:
        tool_diag_run(); break;
    default: break;
    }
}

static int tool_refresh_ms(int app)
{
    switch (app) {
    case APP_T_DECIBEL: return 150;
    case APP_T_STOPWATCH: return 100;
    case APP_T_WORLD: return 1000;
    case APP_T_POMODORO: return 250;
    case APP_T_HEAP: return 2000;
    case APP_T_STORAGE: return 2000;
    case APP_T_NETWORK: return 1000;
    case APP_T_RUNTIME: return 1000;
    case APP_T_AUDIOTEST: return ts.tone_on ? 100 : 0;
    case APP_T_DIAG: return 3000;
    default: return 0;
    }
}

static void tool_tick(int app)
{
    if (app == APP_T_DECIBEL) {
        if (!ts.db_ok) return;
        int16_t b[256];
        if (bsp_audio_read(b, sizeof(b)) == ESP_OK) {
            double sum = 0; int peak = 0;
            for (int i = 0; i < 256; i++) {
                int v = b[i] < 0 ? -b[i] : b[i];
                if (v > 32767) v = 32767;
                if (v > peak) peak = v;
                sum += (double)b[i] * b[i];
            }
            double rms = sqrt(sum / 256.0);
            if (rms < 1.0) rms = 1.0;
            double db = 20.0 * log10(rms / 32768.0) + ts.db_off;
            ts.db_tenths = (int)((db + 0.05) * 10.0);
            if (ts.db_tenths < 0) ts.db_tenths = 0;
            if (ts.db_tenths > 1400) ts.db_tenths = 1400;
            ts.db_peak = peak * 100 / 32768;
        } else ts.db_read_err = true;
    } else if (app == APP_T_POMODORO) {
        if (ts.pomo_run) {
            int64_t left = ts.pomo_end - esp_timer_get_time();
            int sec = (int)((left + 999999) / 1000000);
            if (sec <= 0) { ts.pomo_rem = 0; ts.pomo_run = false; }
            else ts.pomo_rem = sec;
        }
    } else if (app == APP_T_AUDIOTEST && ts.tone_on && ts.tone_ok) {
        const double pi = 3.14159265;
        for (int i = 0; i < (int)(sizeof(tone_buf) / sizeof(tone_buf[0])); i++) {
            tone_buf[i] = (int16_t)(sinf(ts.tone_phase) * 5000.0f);
            ts.tone_phase += 2.0f * (float)pi * (float)ts.tone_freq / 16000.0f;
            if (ts.tone_phase > 2.0f * (float)pi) ts.tone_phase -= 2.0f * (float)pi;
        }
        bsp_audio_write(tone_buf, sizeof(tone_buf));
    }
}

static void tool_draw(int app, Canvas *c)
{
    char b[80], b2[80];
    switch (app) {
    case APP_T_DECIBEL: {
        tool_frame(c, "分贝检测", "OK校准复位  上下校准");
        if (!ts.db_ok) { draw_text_center(c, AIOS_W / 2, 130, "麦克风初始化失败", C_DIM, 1); break; }
        snprintf(b, sizeof(b), "%d.%d", ts.db_tenths / 10, ts.db_tenths % 10);
        draw_text_center(c, AIOS_W / 2, 86, b, C_WHITE, 3);
        draw_text_center(c, AIOS_W / 2, 140, "约 dB（未校准）", C_DIM, 1);
        int bar = (ts.db_tenths - 300) / 8; if (bar < 0) bar = 0; if (bar > 100) bar = 100;
        outline_round_rect(c, 24, 175, 192, 20, 6, 1, RGB565(80, 95, 120));
        fill_round_rect(c, 27, 178, bar * 186 / 100, 14, 4, RGB565(80, 200, 160));
        snprintf(b, sizeof(b), "校准 +%d dB  峰值 %d%%", ts.db_off, ts.db_peak);
        draw_text_center(c, AIOS_W / 2, 214, b, C_DIM, 1);
        draw_text_center(c, AIOS_W / 2, 246, ts.db_read_err ? "读取异常" : "正在采样…", C_DIM, 1);
        break;
    }
    case APP_T_STOPWATCH: {
        tool_frame(c, "秒表", "OK开始/暂停  长下归零");
        int64_t acc = ts.sw_acc + (ts.sw_run ? esp_timer_get_time() - ts.sw_start : 0);
        int cs = (int)((acc / 10000) % 100), sec = (int)((acc / 1000000) % 60), min = (int)((acc / 60000000) % 100);
        snprintf(b, sizeof(b), "%02d:%02d.%02d", min, sec, cs);
        draw_text_center(c, AIOS_W / 2, 110, b, C_WHITE, 3);
        draw_text_center(c, AIOS_W / 2, 180, ts.sw_run ? "计时中" : "已暂停", C_DIM, 1);
        break;
    }
    case APP_T_CALC: {
        tool_frame(c, "计算器", "OK换项 上下调值 长上重置");
        static const char *ops[] = { "+", "-", "*", "/" };
        char sa[32], sb[32], sr[32];
        tool_fixed(sa, sizeof(sa), ts.calc_a); tool_fixed(sb, sizeof(sb), ts.calc_b);
        double r = 0; bool err = false;
        if (ts.calc_op == 0) r = ts.calc_a + ts.calc_b;
        else if (ts.calc_op == 1) r = ts.calc_a - ts.calc_b;
        else if (ts.calc_op == 2) r = ts.calc_a * ts.calc_b;
        else if (fabs(ts.calc_b) < 1e-9) err = true; else r = ts.calc_a / ts.calc_b;
        if (err) snprintf(sr, sizeof(sr), "错误"); else tool_fixed(sr, sizeof(sr), r);
        snprintf(b, sizeof(b), "%s %s %s = %s", sa, ops[ts.calc_op], sb, sr);
        draw_text_center(c, AIOS_W / 2, 96, b, C_WHITE, 1);
        snprintf(b, sizeof(b), "当前项：%s", ts.calc_sel == 0 ? "A" : ts.calc_sel == 1 ? "运算符" : ts.calc_sel == 2 ? "B" : "结果");
        draw_text_center(c, AIOS_W / 2, 140, b, C_DIM, 1);
        draw_text_center(c, AIOS_W / 2, 185, "A 和 B 用上下键 +/-1", C_DIM, 1);
        break;
    }
    case APP_T_UNIT: {
        tool_frame(c, "单位换算", "OK单位 长下换类 上下调值");
        int base = tool_unit_base[ts.unit_cat == 0 ? ts.unit_i : 4 + ts.unit_i];
        (void)base;
        int idx = (ts.unit_cat == 0) ? ts.unit_i : (ts.unit_cat == 1 ? 5 + ts.unit_i : 9 + ts.unit_i);
        tool_fixed(b, sizeof(b), ts.unit_val);
        snprintf(b2, sizeof(b2), "%s %s", b, tool_units[idx]);
        draw_text_center(c, AIOS_W / 2, 95, tool_unit_cats[ts.unit_cat], C_DIM, 1);
        draw_text_center(c, AIOS_W / 2, 125, b2, C_WHITE, 2);
        double basev = tool_unit_to_base(ts.unit_cat, ts.unit_i, ts.unit_val);
        snprintf(b, sizeof(b), "换算基准：%.4g", basev);
        draw_text_center(c, AIOS_W / 2, 190, b, C_DIM, 1);
        break;
    }
    case APP_T_RANDOM: {
        tool_frame(c, "随机数", "OK重新随机  上下改范围");
        snprintf(b, sizeof(b), "%d", ts.rnd_val);
        draw_text_center(c, AIOS_W / 2, 100, b, C_WHITE, 4);
        snprintf(b, sizeof(b), "范围 1 - %d", ts.rnd_max);
        draw_text_center(c, AIOS_W / 2, 180, b, C_DIM, 1);
        break;
    }
    case APP_T_PASSWORD: {
        tool_frame(c, "密码生成", "OK重新生成  上下改长度");
        draw_text_center(c, AIOS_W / 2, 80, ts.pwd, C_WHITE, 1);
        snprintf(b, sizeof(b), "长度 %d", ts.pwd_len);
        draw_text_center(c, AIOS_W / 2, 130, b, C_DIM, 1);
        draw_text(c, 18, 180, "密码只显示在屏幕，不保存。", C_DIM, 1);
        break;
    }
    case APP_T_DAYS: {
        tool_frame(c, "倒数日", "OK重置30天 上下+/-1天");
        if (!time_is_set()) { draw_text_center(c, AIOS_W / 2, 120, "时间未同步", C_DIM, 1); break; }
        struct tm tm; time_t tt = (time_t)ts.days_target; localtime_r(&tt, &tm);
        strftime(b, sizeof(b), "%Y-%m-%d", &tm);
        draw_text_center(c, AIOS_W / 2, 80, b, C_WHITE, 2);
        int64_t diff = (ts.days_target - time(NULL)) / 86400;
        if (diff >= 0) snprintf(b, sizeof(b), "还有 %lld 天", (long long)diff);
        else snprintf(b, sizeof(b), "已过 %lld 天", (long long)(-diff));
        draw_text_center(c, AIOS_W / 2, 145, b, C_DIM, 1);
        break;
    }
    case APP_T_WORLD: {
        tool_frame(c, "世界时钟", "上下切换城市");
        int i = ts.world_i; time_t t = (time_t)(time(NULL) + tool_city_off[i] * 60);
        struct tm tm; gmtime_r(&t, &tm);
        strftime(b, sizeof(b), "%H:%M:%S", &tm);
        strftime(b2, sizeof(b2), "%Y-%m-%d", &tm);
        draw_text_center(c, AIOS_W / 2, 70, tool_city_names[i], C_WHITE, 2);
        draw_text_center(c, AIOS_W / 2, 125, b, C_WHITE, 2);
        draw_text_center(c, AIOS_W / 2, 170, b2, C_DIM, 1);
        break;
    }
    case APP_T_POMODORO: {
        tool_frame(c, "番茄钟", "OK开始/暂停 上下+/-1分 长下重置");
        int mm = ts.pomo_rem / 60, ss = ts.pomo_rem % 60;
        snprintf(b, sizeof(b), "%02d:%02d", mm, ss);
        draw_text_center(c, AIOS_W / 2, 95, b, C_WHITE, 4);
        draw_text_center(c, AIOS_W / 2, 165, ts.pomo_run ? "专注进行中" : "已暂停/待开始", C_DIM, 1);
        break;
    }
    case APP_T_HEAP: {
        tool_frame(c, "内存信息", "每隔2秒刷新");
        unsigned freeb = heap_caps_get_free_size(MALLOC_CAP_8BIT);
        unsigned largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
        unsigned minb = heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT);
        snprintf(b, sizeof(b), "可用：%u KB", freeb / 1024); draw_text(c, 16, 65, b, C_TEXT, 1);
        snprintf(b, sizeof(b), "最大连续：%u KB", largest / 1024); draw_text(c, 16, 95, b, C_TEXT, 1);
        snprintf(b, sizeof(b), "历史最低：%u KB", minb / 1024); draw_text(c, 16, 125, b, C_TEXT, 1);
        draw_text(c, 16, 180, "语音需要较大连续内存。", C_DIM, 1);
        break;
    }
    case APP_T_STORAGE: {
        tool_frame(c, "存储信息", "数据区容量与剩余空间");
        uint64_t total = 0, freeb = 0; files_usage(&total, &freeb);
        uint64_t used = total > freeb ? total - freeb : 0;
        snprintf(b, sizeof(b), "总共：%llu KB", (unsigned long long)(total / 1024)); draw_text(c, 16, 70, b, C_TEXT, 1);
        snprintf(b, sizeof(b), "已用：%llu KB", (unsigned long long)(used / 1024)); draw_text(c, 16, 100, b, C_TEXT, 1);
        snprintf(b, sizeof(b), "可用：%llu KB", (unsigned long long)(freeb / 1024)); draw_text(c, 16, 130, b, C_TEXT, 1);
        int pct = total ? (int)(used * 100 / total) : 0;
        outline_round_rect(c, 20, 170, 200, 18, 6, 1, RGB565(80, 95, 120));
        fill_round_rect(c, 23, 173, pct * 194 / 100, 12, 4, RGB565(90, 180, 240));
        snprintf(b, sizeof(b), "已用 %d%%", pct); draw_text_center(c, AIOS_W / 2, 198, b, C_DIM, 1);
        break;
    }
    case APP_T_KEYTEST: {
        tool_frame(c, "按键测试", "按任意键查看  长OK返回");
        snprintf(b, sizeof(b), "最后按键：%s", ts.key_last);
        draw_text_center(c, AIOS_W / 2, 95, b, C_WHITE, 1);
        snprintf(b, sizeof(b), "按键次数：%d", ts.key_count);
        draw_text_center(c, AIOS_W / 2, 140, b, C_DIM, 1);
        draw_text_center(c, AIOS_W / 2, 190, "UP / DOWN / OK", C_DIM, 1);
        break;
    }
    case APP_T_SCREENTEST: {
        static const uint16_t cols[] = { RGB565(255,255,255), RGB565(255,0,0), RGB565(0,220,60), RGB565(0,90,255), RGB565(0,0,0), RGB565(255,255,0), RGB565(255,0,255), RGB565(0,255,255) };
        int idx = ts.st_idx % 8; uint16_t col = cols[idx];
        fill_rect(c, 0, 0, AIOS_W, AIOS_H, col);
        uint16_t tc = (idx == 0 || idx == 4) ? (idx == 4 ? C_WHITE : C_BLACK) : C_WHITE;
        draw_text_center(c, AIOS_W / 2, 12, "OK/下个  UP上个  长OK返回", tc, 1);
        snprintf(b, sizeof(b), "屏幕测试 %d/8", idx + 1); draw_text_center(c, AIOS_W / 2, 280, b, tc, 1);
        break;
    }
    case APP_T_AUDIOTEST: {
        tool_frame(c, "音频测试", "OK开关声音  上下换频率");
        draw_text_center(c, AIOS_W / 2, 80, ts.tone_ok ? "扬声器" : "音频初始化失败", C_WHITE, 1);
        snprintf(b, sizeof(b), "%d Hz", ts.tone_freq); draw_text_center(c, AIOS_W / 2, 120, b, C_WHITE, 2);
        draw_text_center(c, AIOS_W / 2, 180, ts.tone_on ? "正在播放测试音" : "已静音", C_DIM, 1);
        break;
    }
    case APP_T_PALETTE: {
        tool_frame(c, "调色板", "OK换通道 上下+/-8");
        fill_round_rect(c, 20, 58, 200, 120, 10, RGB565(ts.pal_r, ts.pal_g, ts.pal_b));
        snprintf(b, sizeof(b), "R %03d  G %03d  B %03d", ts.pal_r, ts.pal_g, ts.pal_b);
        draw_text_center(c, AIOS_W / 2, 190, b, C_WHITE, 1);
        snprintf(b, sizeof(b), "当前：%s", ts.pal_sel == 0 ? "R" : ts.pal_sel == 1 ? "G" : "B");
        draw_text_center(c, AIOS_W / 2, 225, b, C_DIM, 1);
        break;
    }
    case APP_T_NETWORK: {
        tool_frame(c, "网络信息", "实时连接状态");
        bool conn = false; int rssi = 0; char ip[24] = "";
        net_get_sta(ip, sizeof(ip), &conn, &rssi);
        snprintf(b, sizeof(b), "热点：%s", net_ap_ssid()); draw_text(c, 12, 62, b, C_TEXT, 1);
        draw_text(c, 12, 90, "热点地址：192.168.4.1", C_TEXT, 1);
        snprintf(b, sizeof(b), "局域网：%s", conn ? "已连接" : "未连接"); draw_text(c, 12, 118, b, conn ? RGB565(90,220,130) : C_DIM, 1);
        snprintf(b, sizeof(b), "IP：%s", conn ? ip : "-"); draw_text(c, 12, 146, b, C_TEXT, 1);
        snprintf(b, sizeof(b), "信号：%d dBm", conn ? rssi : 0); draw_text(c, 12, 174, b, C_TEXT, 1);
        draw_text(c, 12, 220, "用法：网页设置里连接 Wi-Fi", C_DIM, 1);
        break;
    }
    case APP_T_RUNTIME: {
        tool_frame(c, "运行信息", "设备运行状态");
        int64_t upsec = esp_timer_get_time() / 1000000;
        tool_hms(b, sizeof(b), upsec);
        snprintf(b2, sizeof(b2), "运行时间：%s", b); draw_text(c, 12, 64, b2, C_TEXT, 1);
        const char *rr = "未知";
        switch (esp_reset_reason()) {
        case ESP_RST_POWERON: rr = "上电"; break; case ESP_RST_SW: rr = "软件"; break; case ESP_RST_PANIC: rr = "异常"; break;
        case ESP_RST_INT_WDT: rr = "看门狗"; break; case ESP_RST_TASK_WDT: rr = "任务看门狗"; break;
        case ESP_RST_WDT: rr = "看门狗"; break; case ESP_RST_BROWNOUT: rr = "欠压"; break;
        case ESP_RST_DEEPSLEEP: rr = "睡眠唤醒"; break; case ESP_RST_EXT: rr = "外部复位"; break;
        default: break;
        }
        snprintf(b, sizeof(b), "启动原因：%s", rr); draw_text(c, 12, 94, b, C_TEXT, 1);
        esp_chip_info_t ci; esp_chip_info(&ci);
        snprintf(b, sizeof(b), "芯片：%d 核", ci.cores); draw_text(c, 12, 124, b, C_TEXT, 1);
        snprintf(b, sizeof(b), "可用堆：%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024)); draw_text(c, 12, 154, b, C_TEXT, 1);
        break;
    }
    case APP_T_FILESTAT: {
        tool_frame(c, "文件统计", "OK重新统计");
        snprintf(b, sizeof(b), "脚本：%d   安装包：%d", ts.fs_scripts, ts.fs_packages); draw_text(c, 12, 62, b, C_TEXT, 1);
        snprintf(b, sizeof(b), "笔记：%d   壁纸：%d", ts.fs_notes, ts.fs_wall); draw_text(c, 12, 94, b, C_TEXT, 1);
        snprintf(b, sizeof(b), "应用入口：%d", ts.fs_apps); draw_text(c, 12, 126, b, C_TEXT, 1);
        snprintf(b, sizeof(b), "文件总大小：%llu KB", (unsigned long long)(ts.fs_bytes / 1024)); draw_text(c, 12, 160, b, C_TEXT, 1);
        break;
    }
    case APP_T_CLEAN: {
        tool_frame(c, "清理缓存", "OK清理临时语音文件");
        if (ts.cache_done) { snprintf(b, sizeof(b), "已清理 %llu 字节", (unsigned long long)ts.cache_freed); draw_text_center(c, AIOS_W / 2, 100, b, C_WHITE, 1); draw_text_center(c, AIOS_W / 2, 145, "只清理 /system 临时文件", C_DIM, 1); }
        else { draw_text_center(c, AIOS_W / 2, 100, "将清理 voice/tts 临时文件", C_TEXT, 1); draw_text_center(c, AIOS_W / 2, 140, "历史对话不会被删除", C_DIM, 1); }
        break;
    }
    case APP_T_DIAG: {
        tool_frame(c, "系统自检", "OK重新检测");
        draw_wrapped(c, 10, 56, AIOS_W - 20, ts.diag, C_TEXT, 1, 16, 0, 13);
        break;
    }
    default: break;
    }
}

static bool tool_event(int app, input_event_t ev)
{
    if (app == APP_T_KEYTEST) {
        if (ev == INPUT_OK_LONG) return false;
        snprintf(ts.key_last, sizeof(ts.key_last), "%s", tool_evname(ev));
        ts.key_count++;
        return true;
    }
    switch (app) {
    case APP_T_DECIBEL:
        if (ev == INPUT_UP) { ts.db_off += 2; return true; }
        if (ev == INPUT_DOWN) { ts.db_off -= 2; return true; }
        if (ev == INPUT_OK) { ts.db_off = 94; return true; }
        return false;
    case APP_T_STOPWATCH:
        if (ev == INPUT_OK) {
            if (ts.sw_run) { ts.sw_acc += esp_timer_get_time() - ts.sw_start; ts.sw_run = false; }
            else { ts.sw_start = esp_timer_get_time(); ts.sw_run = true; }
            return true;
        }
        if (ev == INPUT_DOWN_LONG) { ts.sw_acc = 0; ts.sw_run = false; ts.sw_start = 0; return true; }
        return false;
    case APP_T_CALC:
        if (ev == INPUT_UP || ev == INPUT_DOWN) {
            int d = ev == INPUT_UP ? 1 : -1;
            if (ts.calc_sel == 0) ts.calc_a += d;
            else if (ts.calc_sel == 1) ts.calc_op = (ts.calc_op + (d > 0 ? 1 : 3)) % 4;
            else if (ts.calc_sel == 2) ts.calc_b += d;
            return true;
        }
        if (ev == INPUT_OK) { ts.calc_sel = (ts.calc_sel + 1) % 4; return true; }
        if (ev == INPUT_UP_LONG) { ts.calc_a = 12; ts.calc_b = 7; ts.calc_op = 0; ts.calc_sel = 0; return true; }
        return false;
    case APP_T_UNIT:
        if (ev == INPUT_UP) { ts.unit_val += 1.0; return true; }
        if (ev == INPUT_DOWN) { ts.unit_val -= 1.0; return true; }
        if (ev == INPUT_OK) {
            int n = ts.unit_cat == 0 ? 5 : (ts.unit_cat == 1 ? 4 : 3);
            double base = tool_unit_to_base(ts.unit_cat, ts.unit_i, ts.unit_val);
            ts.unit_i = (ts.unit_i + 1) % n;
            ts.unit_val = tool_unit_from_base(ts.unit_cat, ts.unit_i, base);
            return true;
        }
        if (ev == INPUT_DOWN_LONG) { ts.unit_cat = (ts.unit_cat + 1) % 3; ts.unit_i = 0; ts.unit_val = ts.unit_cat == 2 ? 25.0 : 100.0; return true; }
        return false;
    case APP_T_RANDOM:
        if (ev == INPUT_UP) { ts.rnd_max += 10; if (ts.rnd_max > 9999) ts.rnd_max = 9999; return true; }
        if (ev == INPUT_DOWN) { ts.rnd_max -= 10; if (ts.rnd_max < 10) ts.rnd_max = 10; return true; }
        if (ev == INPUT_OK) { ts.rnd_val = (int)(esp_random() % ts.rnd_max) + 1; return true; }
        return false;
    case APP_T_PASSWORD:
        if (ev == INPUT_UP) { if (ts.pwd_len < 20) { ts.pwd_len++; tool_pwd_gen(); } return true; }
        if (ev == INPUT_DOWN) { if (ts.pwd_len > 8) { ts.pwd_len--; tool_pwd_gen(); } return true; }
        if (ev == INPUT_OK) { tool_pwd_gen(); return true; }
        return false;
    case APP_T_DAYS:
        if (ev == INPUT_UP) { ts.days_target += 86400; return true; }
        if (ev == INPUT_DOWN) { ts.days_target -= 86400; return true; }
        if (ev == INPUT_OK) { ts.days_target = time(NULL) + 30 * 86400; return true; }
        return false;
    case APP_T_WORLD:
        if (ev == INPUT_UP) { ts.world_i = (ts.world_i + 8) % 9; return true; }
        if (ev == INPUT_DOWN) { ts.world_i = (ts.world_i + 1) % 9; return true; }
        return false;
    case APP_T_POMODORO:
        if (ev == INPUT_OK) {
            if (ts.pomo_run) { ts.pomo_rem = (int)((ts.pomo_end - esp_timer_get_time()) / 1000000); if (ts.pomo_rem < 0) ts.pomo_rem = 0; ts.pomo_run = false; }
            else { if (ts.pomo_rem <= 0) ts.pomo_rem = ts.pomo_total; ts.pomo_end = esp_timer_get_time() + (int64_t)ts.pomo_rem * 1000000; ts.pomo_run = true; }
            return true;
        }
        if (!ts.pomo_run && ev == INPUT_UP) { ts.pomo_total += 60; if (ts.pomo_total > 3600) ts.pomo_total = 3600; ts.pomo_rem = ts.pomo_total; return true; }
        if (!ts.pomo_run && ev == INPUT_DOWN) { ts.pomo_total -= 60; if (ts.pomo_total < 60) ts.pomo_total = 60; ts.pomo_rem = ts.pomo_total; return true; }
        if (ev == INPUT_DOWN_LONG) { ts.pomo_run = false; ts.pomo_total = 25 * 60; ts.pomo_rem = ts.pomo_total; return true; }
        return false;
    case APP_T_SCREENTEST:
        if (ev == INPUT_OK || ev == INPUT_DOWN) { ts.st_idx = (ts.st_idx + 1) % 8; return true; }
        if (ev == INPUT_UP) { ts.st_idx = (ts.st_idx + 7) % 8; return true; }
        return false;
    case APP_T_AUDIOTEST:
        if (ev == INPUT_OK) { ts.tone_on = !ts.tone_on; if (ts.tone_on) ts.tone_ok = (bsp_audio_init() == ESP_OK && bsp_audio_set_format(16000, 16, 1) == ESP_OK); return true; }
        if (ev == INPUT_UP || ev == INPUT_DOWN) {
            static const int fs[] = { 440, 660, 880, 1100 };
            int i = 0; while (i < 3 && fs[i] != ts.tone_freq) i++;
            i = (i + (ev == INPUT_UP ? 1 : 3)) % 4; ts.tone_freq = fs[i]; return true;
        }
        return false;
    case APP_T_PALETTE:
        if (ev == INPUT_OK) { ts.pal_sel = (ts.pal_sel + 1) % 3; return true; }
        if (ev == INPUT_UP || ev == INPUT_DOWN) {
            int d = ev == INPUT_UP ? 8 : -8;
            int *v = ts.pal_sel == 0 ? &ts.pal_r : ts.pal_sel == 1 ? &ts.pal_g : &ts.pal_b;
            *v += d; if (*v < 0) *v = 0; if (*v > 255) *v = 255; return true;
        }
        return false;
    case APP_T_FILESTAT:
        if (ev == INPUT_OK) { tool_file_stats(); return true; }
        return false;
    case APP_T_CLEAN:
        if (ev == INPUT_OK) {
            static const char *paths[] = { "/system/voice.wav", "/system/tts.wav", "/system/tts_test.wav", "/system/loop.wav" };
            uint64_t freed = 0;
            for (int i = 0; i < 4; i++) {
                long sz = files_size(paths[i]);
                if (sz > 0 && files_delete(paths[i])) freed += (uint64_t)sz;
            }
            ts.cache_freed = freed; ts.cache_done = true; return true;
        }
        return false;
    case APP_T_DIAG:
        if (ev == INPUT_OK) { tool_diag_run(); return true; }
        return false;
    default: return false;
    }
}
