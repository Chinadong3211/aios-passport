/* Included by ui.c: 20 mini games (APP_G_*). */
static struct {
    int64_t t0, t1;
    int score;
    /* snake */
    int8_t sx[80], sy[80]; int slen, sdir, sfx, sfy; bool spause;
    /* 2048 */
    int b2048[9], bscore; bool b_over;
    /* breakout */
    int brx, bry, brdx, brdy, bpad, blives, bbricks; uint32_t brbits; bool brun, bwin;
    /* guess */
    int target, guess, tries, gstate;
    /* rps */
    int psel, rcpu, rres;
    /* tic tac toe */
    uint8_t ttt[9]; int tcur; bool tdone;
    /* mines */
    uint8_t mmine[25], mopen[25]; int mcur; bool mdone, mfail;
    /* tetris */
    uint8_t tfield[10 * 14]; int tx, ty, ttype, trot, tscore, tlines, tnext; bool tactive, tover;
    /* shooter */
    int shx, ex[5], ey[5], ssx[4], ssy[4], shscore, shlives; bool shrun;
    /* pong */
    int pbx, pby, pbdx, pbdy, ppad, pscore, plives; bool prun;
    /* memory */
    uint8_t mcard[16], mopen2[16]; int mcur2, mfirst, msecond, mpairs, mmoves, mwait;
    /* slide */
    uint8_t slide[9]; int scur; bool sdone;
    /* reaction */
    int rstate, rms, rdelay; int64_t rstart, rgo;
    /* whack */
    int wcur, wmole, wscore; int64_t wend, wnext; bool wrun;
    /* gomoku */
    uint8_t gm[49]; int gcur, glast; bool gdone; int gturn;
    /* high-low */
    int hlcur, hlnext, hlscore, hlstate;
    /* wheel */
    int wi, wspeed; bool wrunning;
    /* rhythm */
    int rseq[8], rlen, rpos, rphase, rticks, rscore; bool rfail;
    /* catch */
    int cpad, cax[4], cay[4], cscore, cmiss; bool crun;
    /* dodge */
    int dpad, dax[5], day[5], dscore; bool drun;
} gs;

static int64_t g_now(void) { return esp_timer_get_time() / 1000; }
static int g_rnd(int n) { return n > 0 ? (int)(esp_random() % (uint32_t)n) : 0; }

static void game_frame(Canvas *c, const char *title, const char *foot)
{
    fill_rect(c, 0, 0, AIOS_W, AIOS_H, C_BG);
    draw_status_bar(c);
    draw_text(c, 10, 20, title, C_TEXT, 1);
    fill_rect(c, 0, 42, AIOS_W, 1, RGB565(32, 42, 58));
    if (foot) draw_text(c, 6, 301, foot, C_DIM, 1);
}

/* ---------------- 2048 helpers ---------------- */
static void g2048_add(void)
{
    int z[9], n = 0;
    for (int i = 0; i < 9; i++) if (!gs.b2048[i]) z[n++] = i;
    if (!n) return;
    int p = z[g_rnd(n)];
    gs.b2048[p] = g_rnd(10) == 0 ? 4 : 2;
}
static void g2048_pos(int dir, int line, int k, int *x, int *y)
{
    switch (dir) {
    case 0: *x = line; *y = k; break;       /* up */
    case 1: *x = line; *y = 2 - k; break;   /* down */
    case 2: *x = k; *y = line; break;       /* left */
    default: *x = 2 - k; *y = line; break;  /* right */
    }
}
static bool g2048_move(int dir)
{
    bool moved = false;
    for (int line = 0; line < 3; line++) {
        int a[3], x, y;
        for (int k = 0; k < 3; k++) { g2048_pos(dir, line, k, &x, &y); a[k] = gs.b2048[y * 3 + x]; }
        int t[3], n = 0;
        for (int k = 0; k < 3; k++) if (a[k]) t[n++] = a[k];
        for (int i = 0; i + 1 < n;) {
            if (t[i] == t[i + 1]) { t[i] *= 2; gs.bscore += t[i]; for (int j = i + 1; j + 1 < n; j++) t[j] = t[j + 1]; n--; i++; }
            else i++;
        }
        while (n < 3) t[n++] = 0;
        for (int k = 0; k < 3; k++) { g2048_pos(dir, line, k, &x, &y); if (gs.b2048[y * 3 + x] != t[k]) moved = true; gs.b2048[y * 3 + x] = t[k]; }
    }
    if (moved) {
        g2048_add();
        bool any = false;
        for (int i = 0; i < 9; i++) if (!gs.b2048[i]) any = true;
        if (!any) {
            for (int y = 0; y < 3; y++) for (int x = 0; x < 3; x++) {
                int v = gs.b2048[y * 3 + x];
                if (x < 2 && v == gs.b2048[y * 3 + x + 1]) any = true;
                if (y < 2 && v == gs.b2048[(y + 1) * 3 + x]) any = true;
            }
        }
        gs.b_over = !any;
    }
    return moved;
}

/* ---------------- tetris helpers ---------------- */
static const int8_t g_tet_shape[7][4][2] = {
    {{-1,0},{0,0},{1,0},{2,0}}, {{0,0},{1,0},{0,1},{1,1}},
    {{-1,0},{0,0},{1,0},{0,1}}, {{0,0},{0,1},{0,2},{1,2}},
    {{0,0},{0,1},{0,2},{-1,2}}, {{0,0},{1,0},{1,1},{2,1}},
    {{1,0},{2,0},{0,1},{1,1}}
};
static void g_tet_cell(int type, int rot, int i, int *x, int *y)
{
    int cx = g_tet_shape[type][i][0], cy = g_tet_shape[type][i][1];
    for (int k = 0; k < (rot & 3); k++) { int nx = -cy, ny = cx; cx = nx; cy = ny; }
    *x = cx; *y = cy;
}
static bool g_tet_can(int type, int rot, int ox, int oy)
{
    for (int i = 0; i < 4; i++) {
        int x, y; g_tet_cell(type, rot, i, &x, &y); x += ox; y += oy;
        if (x < 0 || x >= 10 || y < 0 || y >= 14) return false;
        if (gs.tfield[y * 10 + x]) return false;
    }
    return true;
}
static void g_tet_new(void)
{
    gs.ttype = g_rnd(7); gs.trot = 0; gs.tx = 5; gs.ty = 1;
    if (!g_tet_can(gs.ttype, 0, gs.tx, gs.ty)) {
        gs.tover = true; gs.tactive = false;
    }
}
static void g_tet_lock(void)
{
    for (int i = 0; i < 4; i++) {
        int x, y; g_tet_cell(gs.ttype, gs.trot, i, &x, &y); x += gs.tx; y += gs.ty;
        if (x >= 0 && x < 10 && y >= 0 && y < 14) {
            gs.tfield[y * 10 + x] = (uint8_t)(gs.ttype + 1);
        }
    }
    int lines = 0;
    for (int y = 13; y >= 0; y--) {
        bool full = true;
        for (int x = 0; x < 10; x++) if (!gs.tfield[y * 10 + x]) full = false;
        if (full) {
            lines++;
            for (int yy = y; yy > 0; yy--) memcpy(&gs.tfield[yy * 10], &gs.tfield[(yy - 1) * 10], 10);
            memset(&gs.tfield[0], 0, 10);
            y++;
        }
    }
    gs.tlines += lines; gs.tscore += lines * 10;
    g_tet_new();
}

/* ---------------- other game helpers ---------------- */
static void g_snake_reset(void)
{
    gs.slen = 3; gs.sdir = 1; gs.spause = false;
    for (int i = 0; i < 80; i++) { gs.sx[i] = 0; gs.sy[i] = 0; }
    gs.sx[0] = 8; gs.sy[0] = 7; gs.sx[1] = 7; gs.sy[1] = 7; gs.sx[2] = 6; gs.sy[2] = 7;
    gs.sfx = 12; gs.sfy = 7;
}
static void g_breakout_reset(void)
{
    gs.brx = 115; gs.bry = 200; gs.brdx = 3; gs.brdy = -3; gs.bpad = 100; gs.blives = 3; gs.bbricks = 18; gs.brbits = (1u << 18) - 1; gs.bwin = false; gs.brun = true;
}
static void g_guess_reset(void)
{
    gs.target = g_rnd(100) + 1; gs.guess = 50; gs.tries = 0; gs.gstate = 0;
}
static void g_tictac_reset(void)
{
    memset(gs.ttt, 0, sizeof(gs.ttt)); gs.tcur = 0; gs.tdone = false;
}
static void g_mines_reset(void)
{
    memset(gs.mmine, 0, sizeof(gs.mmine)); memset(gs.mopen, 0, sizeof(gs.mopen)); gs.mcur = 12; gs.mdone = false; gs.mfail = false;
    int placed = 0; while (placed < 5) { int p = g_rnd(25); if (!gs.mmine[p]) { gs.mmine[p] = 1; placed++; } }
}
static void g_tetris_reset(void)
{
    memset(gs.tfield, 0, sizeof(gs.tfield)); gs.tx = 5; gs.ty = 1; gs.trot = 0; gs.tscore = 0; gs.tlines = 0;
    gs.tactive = true; gs.tover = false; gs.tnext = 0; g_tet_new();
}
static void g_shooter_reset(void)
{
    gs.shx = 110; gs.shscore = 0; gs.shrun = true; gs.shlives = 3;
    for (int i = 0; i < 5; i++) { gs.ex[i] = 15 + i * 44; gs.ey[i] = 55 + (i & 1) * 22; }
    for (int i = 0; i < 4; i++) { gs.ssx[i] = 0; gs.ssy[i] = -1; }
}
static void g_pong_reset(void)
{
    gs.pbx = 120; gs.pby = 130; gs.pbdx = 3; gs.pbdy = -3; gs.ppad = 100; gs.pscore = 0; gs.plives = 3; gs.prun = true;
}
static void g_memory_reset(void)
{
    for (int i = 0; i < 8; i++) { gs.mcard[i * 2] = (uint8_t)(i + 1); gs.mcard[i * 2 + 1] = (uint8_t)(i + 1); }
    for (int i = 15; i > 0; i--) { int j = g_rnd(i + 1); uint8_t t = gs.mcard[i]; gs.mcard[i] = gs.mcard[j]; gs.mcard[j] = t; }
    memset(gs.mopen2, 0, sizeof(gs.mopen2)); gs.mcur2 = 0; gs.mfirst = -1; gs.msecond = -1; gs.mpairs = 0; gs.mmoves = 0; gs.mwait = 0;
}
static void g_slide_reset(void)
{
    for (int i = 0; i < 8; i++) gs.slide[i] = (uint8_t)(i + 1);
    gs.slide[8] = 0; gs.scur = 8; gs.sdone = false;
    for (int t = 0; t < 300; t++) {
        int z = 0; while (z < 9 && gs.slide[z]) z++;
        int cand[4], n = 0, x = z % 3, y = z / 3;
        if (x > 0) cand[n++] = z - 1;
        if (x < 2) cand[n++] = z + 1;
        if (y > 0) cand[n++] = z - 3;
        if (y < 2) cand[n++] = z + 3;
        int q = cand[g_rnd(n)]; gs.slide[z] = gs.slide[q]; gs.slide[q] = 0;
    }
}
static void g_react_reset(void) { gs.rstate = 0; gs.rms = 0; gs.rdelay = 0; }
static void g_whack_reset(void)
{
    gs.wcur = 4; gs.wmole = g_rnd(9); gs.wscore = 0; gs.wend = g_now() + 30000; gs.wnext = g_now() + 700; gs.wrun = true;
}
static void g_gomoku_reset(void) { memset(gs.gm, 0, sizeof(gs.gm)); gs.gcur = 24; gs.gdone = false; gs.gturn = 1; }
static void g_highlow_reset(void) { gs.hlcur = g_rnd(100) + 1; gs.hlnext = g_rnd(100) + 1; gs.hlscore = 0; gs.hlstate = 0; }
static void g_wheel_reset(void) { gs.wi = 0; gs.wspeed = 0; gs.wrunning = false; }
static void g_rhythm_make(int len)
{
    gs.rlen = len; if (gs.rlen < 3) gs.rlen = 3; if (gs.rlen > 8) gs.rlen = 8;
    for (int i = 0; i < gs.rlen; i++) gs.rseq[i] = g_rnd(3);
    gs.rpos = 0; gs.rphase = 0; gs.rticks = 0; gs.rfail = false;
}
static void g_rhythm_reset(void) { gs.rscore = 0; g_rhythm_make(3); }
static void g_catch_reset(void)
{
    gs.cpad = 100; gs.cscore = 0; gs.cmiss = 0; gs.crun = true;
    for (int i = 0; i < 4; i++) { gs.cax[i] = g_rnd(200) + 10; gs.cay[i] = -10 - i * 35; }
}
static void g_dodge_reset(void)
{
    gs.dpad = 100; gs.dscore = 0; gs.drun = true;
    for (int i = 0; i < 5; i++) { gs.dax[i] = g_rnd(220) + 10; gs.day[i] = -10 - i * 28; }
}

static void game_enter(int app)
{
    memset(&gs, 0, sizeof(gs));
    switch (app) {
    case APP_G_SNAKE: g_snake_reset(); break;
    case APP_G_2048: gs.b2048[4] = 2; gs.b2048[0] = 2; g2048_add(); gs.bscore = 0; gs.b_over = false; break;
    case APP_G_BREAKOUT: g_breakout_reset(); break;
    case APP_G_GUESS: g_guess_reset(); break;
    case APP_G_RPS: gs.psel = 0; gs.rcpu = 0; gs.rres = 0; break;
    case APP_G_TICTACTOE: g_tictac_reset(); break;
    case APP_G_MINES: g_mines_reset(); break;
    case APP_G_TETRIS: g_tetris_reset(); break;
    case APP_G_SHOOTER: g_shooter_reset(); break;
    case APP_G_PONG: g_pong_reset(); break;
    case APP_G_MEMORY: g_memory_reset(); break;
    case APP_G_SLIDE: g_slide_reset(); break;
    case APP_G_REACTION: g_react_reset(); break;
    case APP_G_WHACK: g_whack_reset(); break;
    case APP_G_GOMOKU: g_gomoku_reset(); break;
    case APP_G_HIGHLOW: g_highlow_reset(); break;
    case APP_G_WHEEL: g_wheel_reset(); break;
    case APP_G_RHYTHM: g_rhythm_reset(); break;
    case APP_G_CATCH: g_catch_reset(); break;
    case APP_G_DODGE: g_dodge_reset(); break;
    default: break;
    }
}

static int game_refresh_ms(int app)
{
    switch (app) {
    case APP_G_SNAKE: return 150;
    case APP_G_BREAKOUT: return 100;
    case APP_G_TETRIS: return 350;
    case APP_G_SHOOTER: return 120;
    case APP_G_PONG: return 90;
    case APP_G_MEMORY: return 200;
    case APP_G_REACTION: return 50;
    case APP_G_WHACK: return 100;
    case APP_G_WHEEL: return 80;
    case APP_G_RHYTHM: return 500;
    case APP_G_CATCH: return 140;
    case APP_G_DODGE: return 120;
    default: return 0;
    }
}

static void game_tick(int app)
{
    switch (app) {
    case APP_G_SNAKE:
        if (gs.spause || gs.slen <= 0) break;
        if (gs.sx[0] == gs.sfx && gs.sy[0] == gs.sfy) break;
        {
            int nx = gs.sx[0], ny = gs.sy[0];
            if (gs.sdir == 0) ny--; else if (gs.sdir == 1) nx++; else if (gs.sdir == 2) ny++; else nx--;
            if (nx < 0 || nx >= 16 || ny < 0 || ny >= 14) { gs.slen = 0; break; }
            bool eat = (nx == gs.sfx && ny == gs.sfy);
            for (int i = 0; i < gs.slen - (eat ? 0 : 1); i++) if (gs.sx[i] == nx && gs.sy[i] == ny) { gs.slen = 0; break; }
            if (gs.slen <= 0) break;
            int newlen = gs.slen + (eat ? 1 : 0); if (newlen > 80) newlen = 80;
            if (eat && gs.slen < 80) { gs.sx[gs.slen] = gs.sx[gs.slen - 1]; gs.sy[gs.slen] = gs.sy[gs.slen - 1]; }
            for (int i = newlen - 1; i > 0; i--) { gs.sx[i] = gs.sx[i - 1]; gs.sy[i] = gs.sy[i - 1]; }
            gs.sx[0] = (int8_t)nx; gs.sy[0] = (int8_t)ny; gs.slen = newlen;
            if (eat) {
                gs.score++;
                for (int tries = 0; tries < 100; tries++) {
                    int fx = g_rnd(16), fy = g_rnd(14); bool on = false;
                    for (int i = 0; i < gs.slen; i++) if (gs.sx[i] == fx && gs.sy[i] == fy) { on = true; break; }
                    if (!on) { gs.sfx = fx; gs.sfy = fy; break; }
                }
            }
        }
        break;
    case APP_G_BREAKOUT:
        if (!gs.brun) break;
        gs.brx += gs.brdx; gs.bry += gs.brdy;
        if (gs.brx < 12 || gs.brx > 226) gs.brdx = -gs.brdx;
        if (gs.bry < 50) gs.brdy = -gs.brdy;
        if (gs.bry > 264 && gs.bry < 280 && gs.brx >= gs.bpad && gs.brx <= gs.bpad + 44) {
            gs.brdy = -abs(gs.brdy);
            gs.brdx += ((gs.brx - (gs.bpad + 22)) / 12); if (gs.brdx > 5) gs.brdx = 5; if (gs.brdx < -5) gs.brdx = -5;
        }
        {
            int col = (gs.brx - 12) / 36, row = (gs.bry - 58) / 16;
            if (gs.brx >= 12 && gs.brx < 228 && gs.bry >= 58 && gs.bry < 106 && col >= 0 && col < 6 && row >= 0 && row < 3) {
                int bi = row * 6 + col;
                if (gs.brbits & (1u << bi)) { gs.brbits &= ~(1u << bi); gs.brdy = -gs.brdy; gs.bbricks--; gs.score++; }
            }
        }
        if (gs.bry > 292) {
            gs.blives--; gs.brx = 115; gs.bry = 200; gs.brdx = g_rnd(2) ? 3 : -3; gs.brdy = -3; gs.bpad = 100;
            if (gs.blives <= 0) { gs.brun = false; gs.bwin = false; }
        }
        if (gs.bbricks <= 0) { gs.brun = false; gs.bwin = true; }
        break;
    case APP_G_TETRIS:
        if (!gs.tactive || gs.tover) break;
        if (g_tet_can(gs.ttype, gs.trot, gs.tx, gs.ty + 1)) gs.ty++;
        else g_tet_lock();
        break;
    case APP_G_SHOOTER:
        if (!gs.shrun) break;
        for (int i = 0; i < 4; i++) if (gs.sy[i] > 0) { gs.sy[i] -= 7; if (gs.sy[i] < 46) gs.sy[i] = -1; }
        for (int i = 0; i < 5; i++) gs.ey[i] += 3;
        for (int i = 0; i < 4; i++) if (gs.sy[i] > 0) for (int j = 0; j < 5; j++) if (gs.ey[j] > 0 && abs(gs.sx[i] - gs.ex[j]) < 16 && abs(gs.sy[i] - gs.ey[j]) < 14) {
            gs.sy[i] = -1; gs.ex[j] = 15 + g_rnd(200); gs.ey[j] = 50; gs.shscore++;
        }
        for (int j = 0; j < 5; j++) if (gs.ey[j] >= 262) { gs.shrun = false; break; }
        break;
    case APP_G_PONG:
        if (!gs.prun) break;
        gs.pbx += gs.pbdx; gs.pby += gs.pbdy;
        if (gs.pbx < 10 || gs.pbx > 224) gs.pbdx = -gs.pbdx;
        if (gs.pby < 52) gs.pbdy = -gs.pbdy;
        if (gs.pby > 262 && gs.pby < 280 && gs.pbx >= gs.ppad && gs.pbx <= gs.ppad + 46) { gs.pbdy = -abs(gs.pbdy); gs.pscore++; }
        if (gs.pby > 292) { gs.plives--; gs.pbx = 120; gs.pby = 130; gs.pbdx = 3; gs.pbdy = -3; if (gs.plives <= 0) gs.prun = false; }
        break;
    case APP_G_MEMORY:
        if (gs.mwait > 0 && --gs.mwait == 0) {
            if (gs.mfirst >= 0) gs.mopen2[gs.mfirst] = 0;
            if (gs.msecond >= 0) gs.mopen2[gs.msecond] = 0;
            gs.mfirst = -1; gs.msecond = -1;
        }
        break;
    case APP_G_REACTION:
        if (gs.rstate == 1 && g_now() - gs.rstart >= gs.rdelay) { gs.rstate = 2; gs.rgo = g_now(); }
        break;
    case APP_G_WHACK:
        if (!gs.wrun) break;
        if (g_now() >= gs.wend) { gs.wrun = false; break; }
        if (g_now() >= gs.wnext) { int m = g_rnd(9); if (m == gs.wmole) m = (m + 1) % 9; gs.wmole = m; gs.wnext = g_now() + 700; }
        break;
    case APP_G_WHEEL:
        if (!gs.wrunning) break;
        gs.wi = (gs.wi + 1) & 7; gs.wspeed--;
        if (gs.wspeed <= 0) gs.wrunning = false;
        break;
    case APP_G_RHYTHM:
        if (gs.rphase == 0) {
            gs.rticks++;
            if (gs.rticks >= 3) gs.rphase = 1;
        }
        break;
    case APP_G_CATCH:
        if (!gs.crun) break;
        for (int i = 0; i < 4; i++) {
            gs.cay[i] += 4;
            if (gs.cay[i] > 268) {
                if (gs.cax[i] >= gs.cpad && gs.cax[i] <= gs.cpad + 42) gs.cscore++;
                else gs.cmiss++;
                gs.cax[i] = g_rnd(200) + 10; gs.cay[i] = -10;
            }
        }
        if (gs.cmiss >= 3) gs.crun = false;
        break;
    case APP_G_DODGE:
        if (!gs.drun) break;
        for (int i = 0; i < 5; i++) {
            gs.day[i] += 4;
            if (gs.day[i] > 262) {
                if (gs.dax[i] >= gs.dpad && gs.dax[i] <= gs.dpad + 34) { gs.drun = false; break; }
                gs.dscore++; gs.dax[i] = g_rnd(220) + 10; gs.day[i] = -10;
            }
        }
        break;
    default: break;
    }
}

static int g_mines_count(int idx)
{
    int x = idx % 5, y = idx / 5, n = 0;
    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
        if (!dx && !dy) continue;
        int nx = x + dx, ny = y + dy;
        if (nx >= 0 && nx < 5 && ny >= 0 && ny < 5 && gs.mmine[ny * 5 + nx]) n++;
    }
    return n;
}
static bool g_ttt_win(int p)
{
    static const uint8_t lines[8][3] = {{0,1,2},{3,4,5},{6,7,8},{0,3,6},{1,4,7},{2,5,8},{0,4,8},{2,4,6}};
    for (int i = 0; i < 8; i++) if (gs.ttt[lines[i][0]] == p && gs.ttt[lines[i][1]] == p && gs.ttt[lines[i][2]] == p) return true;
    return false;
}
static bool g_gomoku_win(int player)
{
    static const int dx[4] = {1, 0, 1, 1}, dy[4] = {0, 1, 1, -1};
    for (int y = 0; y < 7; y++) for (int x = 0; x < 7; x++) for (int d = 0; d < 4; d++) {
        int n = 0;
        for (int k = 0; k < 5; k++) {
            int nx = x + dx[d] * k, ny = y + dy[d] * k;
            if (nx < 0 || nx >= 7 || ny < 0 || ny >= 7) break;
            if (gs.gm[ny * 7 + nx] == player) n++; else break;
        }
        if (n >= 5) return true;
    }
    return false;
}
static void g_ttt_ai(void)
{
    int e[9], n = 0; for (int i = 0; i < 9; i++) if (!gs.ttt[i]) e[n++] = i;
    if (n) { gs.ttt[e[g_rnd(n)]] = 2; if (g_ttt_win(2)) gs.tdone = true; }
    if (n <= 1) gs.tdone = true;
}
static void g_gomoku_ai(void)
{
    int x = gs.glast % 7, y = gs.glast / 7, cand[16], n = 0;
    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
        int nx = x + dx, ny = y + dy;
        if ((dx || dy) && nx >= 0 && nx < 7 && ny >= 0 && ny < 7 && !gs.gm[ny * 7 + nx]) cand[n++] = ny * 7 + nx;
    }
    if (!n) { for (int i = 0; i < 49; i++) if (!gs.gm[i]) { gs.gm[i] = 2; break; } }
    else gs.gm[cand[g_rnd(n)]] = 2;
    if (g_gomoku_win(2)) gs.gdone = true;
}

static void game_draw(int app, Canvas *c)
{
    char b[96], b2[64];
    const char *foot = "长OK返回";
    switch (app) {
    case APP_G_SNAKE: {
        game_frame(c, "贪吃蛇", "UP左转  DOWN右转  OK暂停");
        if (gs.slen <= 0) {
            draw_text_center(c, AIOS_W / 2, 120, "游戏结束", C_WHITE, 2);
            snprintf(b, sizeof(b), "得分 %d", gs.score); draw_text_center(c, AIOS_W / 2, 165, b, C_DIM, 1);
            draw_text_center(c, AIOS_W / 2, 200, "按 OK 重新开始", C_DIM, 1);
            break;
        }
        fill_rect(c, 22, 58, 196, 172, RGB565(14, 22, 28));
        for (int i = 0; i < gs.slen; i++) {
            int x = 24 + gs.sx[i] * 12, y = 60 + gs.sy[i] * 12;
            fill_round_rect(c, x + 1, y + 1, 10, 10, 2, i == 0 ? RGB565(120, 230, 140) : RGB565(60, 170, 100));
        }
        fill_round_rect(c, 24 + gs.sfx * 12 + 2, 60 + gs.sfy * 12 + 2, 8, 8, 3, RGB565(250, 90, 70));
        snprintf(b, sizeof(b), "得分 %d%s", gs.score, gs.spause ? "  暂停" : ""); draw_text(c, 10, 238, b, C_DIM, 1);
        break;
    }
    case APP_G_2048: {
        game_frame(c, "2048", "上下滑动  OK右移  长上左移");
        int exp = 0;
        for (int y = 0; y < 3; y++) for (int x = 0; x < 3; x++) {
            int v = gs.b2048[y * 3 + x], xx = 30 + x * 60, yy = 62 + y * 60;
            int e = 0; for (int t = v; t > 1; t >>= 1) e++;
            uint16_t col = v ? RGB565(70 + e * 15, 100 + e * 10, 200 - e * 10) : RGB565(28, 35, 48);
            fill_round_rect(c, xx, yy, 54, 54, 8, col);
            if (v) { snprintf(b, sizeof(b), "%d", v); draw_text_center(c, xx + 27, yy + 19, b, C_WHITE, v >= 100 ? 1 : 2); }
        }
        snprintf(b, sizeof(b), "分数 %d%s", gs.bscore, gs.b_over ? "  结束" : ""); draw_text(c, 10, 248, b, C_DIM, 1);
        if (gs.b_over) draw_text_center(c, AIOS_W / 2, 274, "按 OK 重开", C_DIM, 1);
        break;
    }
    case APP_G_BREAKOUT: {
        game_frame(c, "打砖块", "上下移板  OK开始/暂停");
        fill_rect(c, 8, 52, 224, 236, RGB565(10, 18, 32));
        for (int row = 0; row < 3; row++) for (int col = 0; col < 6; col++) {
            int bi = row * 6 + col;
            if (!(gs.brbits & (1u << bi))) continue;
            static const uint16_t bc[] = { RGB565(240,90,80), RGB565(240,170,70), RGB565(80,190,220) };
            fill_round_rect(c, 12 + col * 36, 58 + row * 16, 34, 12, 3, bc[row]);
        }
        fill_round_rect(c, gs.bpad, 270, 44, 8, 3, C_TEXT);
        fill_round_rect(c, gs.brx - 3, gs.bry - 3, 6, 6, 3, C_WHITE);
        snprintf(b, sizeof(b), "分数 %d  生命 %d", gs.score, gs.blives); draw_text(c, 10, 282, b, C_DIM, 1);
        if (!gs.brun) draw_text_center(c, AIOS_W / 2, 150, gs.bwin ? "通关！按 OK 再来" : "结束，按 OK 重来", C_WHITE, 1);
        break;
    }
    case APP_G_GUESS: {
        game_frame(c, "猜数字", "上下改数  OK确认");
        snprintf(b, sizeof(b), "范围 1 - 100   次数 %d", gs.tries); draw_text_center(c, AIOS_W / 2, 60, b, C_DIM, 1);
        snprintf(b, sizeof(b), "%d", gs.guess); draw_text_center(c, AIOS_W / 2, 105, b, C_WHITE, 4);
        if (gs.gstate == 1) draw_text_center(c, AIOS_W / 2, 180, "猜中了！OK 下一局", C_ACCENT, 1);
        else if (gs.gstate == 2) { snprintf(b, sizeof(b), "答案：%d  OK 下一局", gs.target); draw_text_center(c, AIOS_W / 2, 180, b, C_DIM, 1); }
        else if (gs.gstate == 3) draw_text_center(c, AIOS_W / 2, 180, "太大了", C_DIM, 1);
        else if (gs.gstate == 4) draw_text_center(c, AIOS_W / 2, 180, "太小了", C_DIM, 1);
        break;
    }
    case APP_G_RPS: {
        game_frame(c, "猜拳", "上下选择  OK出拳");
        static const char *names[] = { "石头", "剪刀", "布" };
        snprintf(b, sizeof(b), "你：%s", names[gs.psel]); draw_text_center(c, AIOS_W / 2, 80, b, C_WHITE, 2);
        snprintf(b, sizeof(b), "电脑：%s", names[gs.rcpu]); draw_text_center(c, AIOS_W / 2, 130, b, C_DIM, 1);
        const char *rs = gs.rres == 0 ? "按 OK 出拳" : gs.rres == 1 ? "你赢了！" : gs.rres == 2 ? "你输了" : "平局";
        draw_text_center(c, AIOS_W / 2, 185, rs, gs.rres == 1 ? C_ACCENT : C_DIM, 1);
        snprintf(b, sizeof(b), "胜场 %d", gs.score); draw_text_center(c, AIOS_W / 2, 230, b, C_DIM, 1);
        break;
    }
    case APP_G_TICTACTOE: {
        game_frame(c, "井字棋", "上下选格  OK落子");
        int x0 = 60, y0 = 64, cs = 40;
        for (int i = 0; i < 4; i++) { fill_rect(c, x0 + i * cs, y0, 2, cs * 3 + 2, C_DIM); fill_rect(c, x0, y0 + i * cs, cs * 3 + 2, 2, C_DIM); }
        for (int i = 0; i < 9; i++) {
            int x = x0 + (i % 3) * cs + 8, y = y0 + (i / 3) * cs + 5;
            if (i == gs.tcur) outline_round_rect(c, x0 + (i % 3) * cs + 2, y0 + (i / 3) * cs + 2, cs - 4, cs - 4, 4, 2, C_WHITE);
            if (gs.ttt[i]) draw_text(c, x, y, gs.ttt[i] == 1 ? "X" : "O", gs.ttt[i] == 1 ? C_ACCENT : RGB565(250,130,90), 2);
        }
        draw_text_center(c, AIOS_W / 2, 220, gs.tdone ? "结束，按 OK 重开" : "你的回合 X", C_DIM, 1);
        break;
    }
    case APP_G_MINES: {
        game_frame(c, "扫雷", "上下选格  OK翻开");
        int x0 = 48, y0 = 60, cs = 28;
        for (int i = 0; i < 25; i++) {
            int x = x0 + (i % 5) * cs, y = y0 + (i / 5) * cs;
            if (i == gs.mcur) outline_round_rect(c, x - 1, y - 1, cs - 2, cs - 2, 3, 2, C_WHITE);
            if (!gs.mopen[i]) fill_round_rect(c, x + 1, y + 1, cs - 5, cs - 5, 3, RGB565(40, 60, 95));
            else if (gs.mmine[i]) fill_round_rect(c, x + 1, y + 1, cs - 5, cs - 5, 3, RGB565(200, 50, 50));
            else {
                fill_round_rect(c, x + 1, y + 1, cs - 5, cs - 5, 3, RGB565(24, 34, 48));
                int n = g_mines_count(i); if (n) { snprintf(b, sizeof(b), "%d", n); draw_text(c, x + 8, y + 5, b, C_WHITE, 1); }
            }
        }
        draw_text_center(c, AIOS_W / 2, 230, gs.mdone ? (gs.mfail ? "踩雷了，OK 重开" : "通关！OK 重开") : "5x5  5 个雷", C_DIM, 1);
        break;
    }
    case APP_G_TETRIS: {
        game_frame(c, "俄罗斯方块", "上左 下右  OK旋转");
        int x0 = 60, y0 = 60, cell = 12;
        fill_rect(c, x0, y0, 10 * cell, 14 * cell, RGB565(10, 18, 28));
        static const uint16_t tc[8] = { 0, RGB565(90,200,230), RGB565(240,200,70), RGB565(230,90,180), RGB565(90,220,130), RGB565(240,120,80), RGB565(130,150,250), RGB565(220,220,220) };
        for (int y = 0; y < 14; y++) for (int x = 0; x < 10; x++) if (gs.tfield[y * 10 + x]) fill_rect(c, x0 + x * cell + 1, y0 + y * cell + 1, cell - 2, cell - 2, tc[gs.tfield[y * 10 + x] & 7]);
        if (gs.tactive) for (int i = 0; i < 4; i++) { int x, y; g_tet_cell(gs.ttype, gs.trot, i, &x, &y); x += gs.tx; y += gs.ty; if (y >= 0) fill_rect(c, x0 + x * cell + 1, y0 + y * cell + 1, cell - 2, cell - 2, tc[(gs.ttype + 1) & 7]); }
        snprintf(b, sizeof(b), "分数 %d  行 %d", gs.tscore, gs.tlines); draw_text(c, 10, 238, b, C_DIM, 1);
        if (gs.tover) draw_text_center(c, AIOS_W / 2, 264, "结束，按 OK 重开", C_WHITE, 1);
        break;
    }
    case APP_G_SHOOTER: {
        game_frame(c, "打飞机", "上下移动  OK开火");
        fill_rect(c, 0, 46, AIOS_W, 238, RGB565(6, 14, 30));
        for (int i = 0; i < 5; i++) if (gs.ey[i] < 275) fill_round_rect(c, gs.ex[i], gs.ey[i], 18, 12, 4, RGB565(240, 100, 80));
        for (int i = 0; i < 4; i++) if (gs.ssy[i] > 0) fill_rect(c, gs.ssx[i], gs.ssy[i], 3, 8, RGB565(255, 235, 120));
        fill_round_rect(c, gs.shx, 268, 22, 16, 5, RGB565(90, 190, 250));
        snprintf(b, sizeof(b), "分数 %d  生命 %d", gs.shscore, gs.shlives); draw_text(c, 10, 284, b, C_DIM, 1);
        if (!gs.shrun) draw_text_center(c, AIOS_W / 2, 150, "结束，按 OK 重开", C_WHITE, 1);
        break;
    }
    case APP_G_PONG: {
        game_frame(c, "弹球", "上下移板  OK开始/暂停");
        fill_rect(c, 8, 52, 224, 232, RGB565(10, 18, 32));
        fill_round_rect(c, gs.ppad, 270, 44, 8, 3, C_TEXT);
        fill_round_rect(c, gs.pbx - 3, gs.pby - 3, 6, 6, 3, C_WHITE);
        snprintf(b, sizeof(b), "分数 %d  生命 %d", gs.pscore, gs.plives); draw_text(c, 10, 282, b, C_DIM, 1);
        if (!gs.prun) draw_text_center(c, AIOS_W / 2, 150, "结束，按 OK 重来", C_WHITE, 1);
        break;
    }
    case APP_G_MEMORY: {
        game_frame(c, "记忆翻牌", "上下选牌  OK翻开");
        int x0 = 22, y0 = 62, cs = 50;
        for (int i = 0; i < 16; i++) {
            int x = x0 + (i % 4) * cs, y = y0 + (i / 4) * cs; uint8_t o = gs.mopen2[i];
            if (i == gs.mcur2) outline_round_rect(c, x - 2, y - 2, cs - 4, cs - 4, 5, 2, C_WHITE);
            fill_round_rect(c, x, y, cs - 8, cs - 8, 5, o == 2 ? RGB565(50, 130, 95) : (o ? RGB565(60, 90, 160) : RGB565(35, 50, 75)));
            if (o) { snprintf(b, sizeof(b), "%d", gs.mcard[i]); draw_text_center(c, x + (cs - 8) / 2, y + 15, b, C_WHITE, 2); }
            else draw_text_center(c, x + (cs - 8) / 2, y + 15, "?", C_DIM, 2);
        }
        snprintf(b, sizeof(b), "配对 %d/8  步数 %d", gs.mpairs, gs.mmoves); draw_text(c, 10, 270, b, C_DIM, 1);
        break;
    }
    case APP_G_SLIDE: {
        game_frame(c, "数字华容", "上下选格  OK移动");
        int x0 = 54, y0 = 60, cs = 44;
        for (int i = 0; i < 9; i++) {
            int x = x0 + (i % 3) * cs, y = y0 + (i / 3) * cs;
            if (i == gs.scur) outline_round_rect(c, x - 2, y - 2, cs - 4, cs - 4, 5, 2, C_WHITE);
            if (gs.slide[i]) { fill_round_rect(c, x, y, cs - 8, cs - 8, 5, RGB565(60, 100, 170)); snprintf(b, sizeof(b), "%d", gs.slide[i]); draw_text_center(c, x + (cs - 8) / 2, y + 12, b, C_WHITE, 2); }
        }
        draw_text_center(c, AIOS_W / 2, 220, gs.sdone ? "完成！按 OK 重开" : "把 1-8 排好", C_DIM, 1);
        break;
    }
    case APP_G_REACTION: {
        uint16_t bg = gs.rstate == 1 ? RGB565(190, 40, 40) : gs.rstate == 2 ? RGB565(30, 180, 90) : RGB565(18, 24, 36);
        fill_rect(c, 0, 0, AIOS_W, AIOS_H, bg);
        const char *title = gs.rstate == 0 ? "反应测试" : gs.rstate == 1 ? "等变绿…" : gs.rstate == 2 ? "现在按 OK！" : "结果";
        draw_text_center(c, AIOS_W / 2, 40, title, C_WHITE, 2);
        if (gs.rstate == 0) draw_text_center(c, AIOS_W / 2, 140, "按 OK 开始", C_WHITE, 1);
        if (gs.rstate == 3) { snprintf(b, sizeof(b), "%d ms", gs.rms); draw_text_center(c, AIOS_W / 2, 130, b, C_WHITE, 3); draw_text_center(c, AIOS_W / 2, 200, "按 OK 再来", C_DIM, 1); }
        draw_text_center(c, AIOS_W / 2, 301, "长OK返回", C_DIM, 1);
        break;
    }
    case APP_G_WHACK: {
        game_frame(c, "打地鼠", "上下选洞  OK敲击");
        int x0 = 40, y0 = 62, cs = 52;
        for (int i = 0; i < 9; i++) {
            int x = x0 + (i % 3) * cs, y = y0 + (i / 3) * cs;
            fill_round_rect(c, x, y, cs - 8, cs - 8, 24, RGB565(30, 42, 58));
            if (i == gs.wcur) outline_round_rect(c, x - 2, y - 2, cs - 4, cs - 4, 20, 2, C_WHITE);
            if (gs.wrun && i == gs.wmole) draw_text_center(c, x + (cs - 8) / 2, y + 12, "鼠", RGB565(240, 170, 90), 2);
        }
        int left = gs.wrun ? (int)((gs.wend - g_now()) / 1000) : 0;
        snprintf(b, sizeof(b), "分数 %d  时间 %d 秒", gs.wscore, left); draw_text(c, 10, 266, b, C_DIM, 1);
        if (!gs.wrun) draw_text_center(c, AIOS_W / 2, 284, "结束，OK 重开", C_DIM, 1);
        break;
    }
    case APP_G_GOMOKU: {
        game_frame(c, "五子棋", "上下选格  OK落子");
        int x0 = 42, y0 = 60, cs = 22;
        for (int i = 0; i < 8; i++) { fill_rect(c, x0 + i * cs, y0, 1, 7 * cs + 1, RGB565(80, 90, 100)); fill_rect(c, x0, y0 + i * cs, 7 * cs + 1, 1, RGB565(80, 90, 100)); }
        for (int i = 0; i < 49; i++) if (gs.gm[i]) fill_round_rect(c, x0 + (i % 7) * cs - 8 + cs / 2, y0 + (i / 7) * cs - 8 + cs / 2, 16, 16, 8, gs.gm[i] == 1 ? C_ACCENT : RGB565(250, 130, 90));
        if (gs.gcur >= 0) { int cx = x0 + (gs.gcur % 7) * cs, cy = y0 + (gs.gcur / 7) * cs; outline_round_rect(c, cx - 9, cy - 9, 19, 19, 4, 2, C_WHITE); }
        draw_text_center(c, AIOS_W / 2, 230, gs.gdone ? "结束，按 OK 重开" : "你执蓝棋", C_DIM, 1);
        break;
    }
    case APP_G_HIGHLOW: {
        game_frame(c, "猜大小", "上猜大  下猜小  OK重开");
        snprintf(b, sizeof(b), "当前数字：%d", gs.hlcur); draw_text_center(c, AIOS_W / 2, 80, b, C_WHITE, 2);
        if (gs.hlstate == 0) draw_text_center(c, AIOS_W / 2, 150, "下一个会更大还是更小？", C_DIM, 1);
        else { snprintf(b, sizeof(b), "下一个：%d", gs.hlnext); draw_text_center(c, AIOS_W / 2, 140, b, C_DIM, 1); draw_text_center(c, AIOS_W / 2, 175, gs.rres ? "猜对了！OK 继续" : "猜错了，OK 重开", C_WHITE, 1); }
        snprintf(b, sizeof(b), "连胜 %d", gs.hlscore); draw_text_center(c, AIOS_W / 2, 225, b, C_DIM, 1);
        break;
    }
    case APP_G_WHEEL: {
        game_frame(c, "幸运转盘", "OK开始转动");
        static const char *prizes[] = { "大奖", "咖啡", "休息", "再来", "幸运", "奶茶", "惊喜", "谢谢" };
        for (int i = 0; i < 8; i++) {
            int y = 58 + i * 25;
            fill_round_rect(c, 46, y, 148, 22, 6, i == gs.wi ? RGB565(60, 110, 190) : RGB565(28, 38, 56));
            draw_text(c, 60, y + 3, prizes[i], i == gs.wi ? C_WHITE : C_DIM, 1);
        }
        draw_text_center(c, AIOS_W / 2, 270, gs.wrunning ? "转动中…" : "结果见高亮项", C_DIM, 1);
        break;
    }
    case APP_G_RHYTHM: {
        game_frame(c, "节奏点击", "UP/DOWN/OK 按顺序");
        static const char *sym[] = { "上", "下", "OK" };
        if (gs.rphase == 0) {
            draw_text_center(c, AIOS_W / 2, 60, "记住顺序", C_DIM, 1);
            for (int i = 0; i < gs.rlen; i++) { int x = 14 + i * 26; fill_round_rect(c, x, 95, 22, 26, 5, RGB565(50, 80, 130)); draw_text(c, x + 3, 100, sym[gs.rseq[i]], C_WHITE, 1); }
        } else if (gs.rphase == 1) {
            draw_text_center(c, AIOS_W / 2, 90, "现在按顺序输入", C_WHITE, 2);
            snprintf(b, sizeof(b), "%d / %d", gs.rpos, gs.rlen); draw_text_center(c, AIOS_W / 2, 140, b, C_DIM, 1);
            for (int i = 0; i < gs.rlen; i++) draw_text_center(c, 45 + i * 26, 190, i < gs.rpos ? sym[gs.rseq[i]] : "·", i < gs.rpos ? C_ACCENT : C_DIM, 1);
        } else {
            draw_text_center(c, AIOS_W / 2, 100, gs.rfail ? "顺序错了" : "成功！", C_WHITE, 2);
            snprintf(b, sizeof(b), "得分 %d", gs.rscore); draw_text_center(c, AIOS_W / 2, 150, b, C_DIM, 1);
            draw_text_center(c, AIOS_W / 2, 190, "按 OK 下一组", C_DIM, 1);
        }
        break;
    }
    case APP_G_CATCH: {
        game_frame(c, "接苹果", "上下移动  OK重开");
        fill_rect(c, 0, 46, AIOS_W, 232, RGB565(8, 20, 26));
        for (int i = 0; i < 4; i++) fill_round_rect(c, gs.cax[i] - 4, gs.cay[i], 8, 8, 4, RGB565(240, 80, 70));
        fill_round_rect(c, gs.cpad, 270, 42, 8, 4, RGB565(120, 200, 140));
        snprintf(b, sizeof(b), "分数 %d  漏掉 %d/3", gs.cscore, gs.cmiss); draw_text(c, 10, 282, b, C_DIM, 1);
        if (!gs.crun) draw_text_center(c, AIOS_W / 2, 150, "结束，按 OK 重开", C_WHITE, 1);
        break;
    }
    case APP_G_DODGE: {
        game_frame(c, "躲避陨石", "上下移动  OK重开");
        fill_rect(c, 0, 46, AIOS_W, 232, RGB565(8, 12, 26));
        for (int i = 0; i < 5; i++) fill_round_rect(c, gs.dax[i] - 6, gs.day[i], 12, 12, 6, RGB565(150, 130, 110));
        fill_round_rect(c, gs.dpad, 270, 34, 8, 4, RGB565(100, 170, 240));
        snprintf(b, sizeof(b), "躲避 %d 次", gs.dscore); draw_text(c, 10, 282, b, C_DIM, 1);
        if (!gs.drun) draw_text_center(c, AIOS_W / 2, 150, "撞到了！OK 重开", C_WHITE, 1);
        break;
    }
    default: game_frame(c, "游戏", foot); break;
    }
}

static bool game_event(int app, input_event_t ev)
{
    if (ev == INPUT_OK_LONG) return false;
    switch (app) {
    case APP_G_SNAKE:
        if (ev == INPUT_UP) { gs.sdir = (gs.sdir + 3) & 3; return true; }
        if (ev == INPUT_DOWN) { gs.sdir = (gs.sdir + 1) & 3; return true; }
        if (ev == INPUT_OK) { if (gs.slen <= 0) { gs.score = 0; g_snake_reset(); } else gs.spause = !gs.spause; return true; }
        return false;
    case APP_G_2048:
        if (gs.b_over) { if (ev == INPUT_OK) { memset(gs.b2048, 0, sizeof(gs.b2048)); gs.b2048[4] = 2; gs.b2048[0] = 2; g2048_add(); gs.bscore = 0; gs.b_over = false; return true; } return false; }
        if (ev == INPUT_UP) { g2048_move(0); return true; }
        if (ev == INPUT_DOWN) { g2048_move(1); return true; }
        if (ev == INPUT_OK) { g2048_move(3); return true; }
        if (ev == INPUT_UP_LONG || ev == INPUT_DOWN_LONG) { g2048_move(2); return true; }
        return false;
    case APP_G_BREAKOUT:
        if (ev == INPUT_UP) { gs.bpad -= 14; if (gs.bpad < 8) gs.bpad = 8; return true; }
        if (ev == INPUT_DOWN) { gs.bpad += 14; if (gs.bpad > 188) gs.bpad = 188; return true; }
        if (ev == INPUT_OK) { if (!gs.brun) g_breakout_reset(); else gs.brun = !gs.brun; return true; }
        return false;
    case APP_G_GUESS:
        if (gs.gstate == 1 || gs.gstate == 2) { if (ev == INPUT_OK) { g_guess_reset(); return true; } return false; }
        if (ev == INPUT_UP) { gs.guess = gs.guess >= 100 ? 1 : gs.guess + 1; return true; }
        if (ev == INPUT_DOWN) { gs.guess = gs.guess <= 1 ? 100 : gs.guess - 1; return true; }
        if (ev == INPUT_OK) {
            gs.tries++;
            if (gs.guess == gs.target) gs.gstate = 1;
            else if (gs.tries >= 8) gs.gstate = 2;
            else gs.gstate = gs.guess > gs.target ? 3 : 4;
            return true;
        }
        return false;
    case APP_G_RPS:
        if (ev == INPUT_UP) { gs.psel = (gs.psel + 2) % 3; return true; }
        if (ev == INPUT_DOWN) { gs.psel = (gs.psel + 1) % 3; return true; }
        if (ev == INPUT_OK) {
            gs.rcpu = g_rnd(3);
            if (gs.psel == gs.rcpu) gs.rres = 3;
            else if ((gs.psel == 0 && gs.rcpu == 1) || (gs.psel == 1 && gs.rcpu == 2) || (gs.psel == 2 && gs.rcpu == 0)) { gs.rres = 1; gs.score++; }
            else gs.rres = 2;
            return true;
        }
        return false;
    case APP_G_TICTACTOE:
        if (ev == INPUT_UP) { gs.tcur = (gs.tcur + 8) % 9; return true; }
        if (ev == INPUT_DOWN) { gs.tcur = (gs.tcur + 1) % 9; return true; }
        if (ev == INPUT_OK) {
            if (gs.tdone || gs.ttt[gs.tcur]) { if (gs.tdone) g_tictac_reset(); return true; }
            gs.ttt[gs.tcur] = 1; gs.tdone = g_ttt_win(1); if (!gs.tdone) g_ttt_ai(); return true;
        }
        return false;
    case APP_G_MINES:
        if (ev == INPUT_UP) { gs.mcur = (gs.mcur + 24) % 25; return true; }
        if (ev == INPUT_DOWN) { gs.mcur = (gs.mcur + 1) % 25; return true; }
        if (ev == INPUT_OK) {
            if (gs.mdone) { g_mines_reset(); return true; }
            if (gs.mopen[gs.mcur]) return true;
            if (gs.mmine[gs.mcur]) { gs.mopen[gs.mcur] = 1; gs.mdone = true; gs.mfail = true; return true; }
            int stack[25], sp = 0; uint8_t seen[25] = { 0 };
            stack[sp++] = gs.mcur; seen[gs.mcur] = 1;
            while (sp) {
                int i = stack[--sp]; if (gs.mopen[i]) continue;
                gs.mopen[i] = 1;
                if (g_mines_count(i) == 0) {
                    int x = i % 5, y = i / 5;
                    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                        int nx = x + dx, ny = y + dy;
                        if ((dx || dy) && nx >= 0 && nx < 5 && ny >= 0 && ny < 5 && !gs.mopen[ny * 5 + nx] && !gs.mmine[ny * 5 + nx]) {
                            int ni = ny * 5 + nx;
                            if (!seen[ni] && sp < 25) { seen[ni] = 1; stack[sp++] = ni; }
                        }
                    }
                }
            }
            int opened = 0; for (int i = 0; i < 25; i++) if (gs.mopen[i] && !gs.mmine[i]) opened++;
            if (opened == 20) gs.mdone = true;
            return true;
        }
        return false;
    case APP_G_TETRIS:
        if (gs.tover) { if (ev == INPUT_OK) g_tetris_reset(); return true; }
        if (ev == INPUT_OK) { int nr = (gs.trot + 1) & 3; if (g_tet_can(gs.ttype, nr, gs.tx, gs.ty)) gs.trot = nr; return true; }
        if (ev == INPUT_UP) { if (g_tet_can(gs.ttype, gs.trot, gs.tx - 1, gs.ty)) gs.tx--; return true; }
        if (ev == INPUT_DOWN) { if (g_tet_can(gs.ttype, gs.trot, gs.tx + 1, gs.ty)) gs.tx++; return true; }
        return false;
    case APP_G_SHOOTER:
        if (!gs.shrun) { if (ev == INPUT_OK) g_shooter_reset(); return true; }
        if (ev == INPUT_UP) { gs.shx -= 12; if (gs.shx < 8) gs.shx = 8; return true; }
        if (ev == INPUT_DOWN) { gs.shx += 12; if (gs.shx > 210) gs.shx = 210; return true; }
        if (ev == INPUT_OK) { for (int i = 0; i < 4; i++) if (gs.ssy[i] < 0) { gs.ssx[i] = gs.shx + 10; gs.ssy[i] = 262; break; } return true; }
        return false;
    case APP_G_PONG:
        if (ev == INPUT_UP) { gs.ppad -= 14; if (gs.ppad < 8) gs.ppad = 8; return true; }
        if (ev == INPUT_DOWN) { gs.ppad += 14; if (gs.ppad > 188) gs.ppad = 188; return true; }
        if (ev == INPUT_OK) { if (!gs.prun) g_pong_reset(); else gs.prun = !gs.prun; return true; }
        return false;
    case APP_G_MEMORY:
        if (ev == INPUT_UP) { gs.mcur2 = (gs.mcur2 + 15) % 16; return true; }
        if (ev == INPUT_DOWN) { gs.mcur2 = (gs.mcur2 + 1) % 16; return true; }
        if (ev == INPUT_OK) {
            if (gs.mpairs >= 8) { g_memory_reset(); return true; }
            if (gs.mwait > 0 || gs.mopen2[gs.mcur2]) return true;
            gs.mmoves++;
            if (gs.mfirst < 0) { gs.mfirst = gs.mcur2; gs.mopen2[gs.mcur2] = 1; }
            else if (gs.mcur2 != gs.mfirst) {
                gs.mopen2[gs.mcur2] = 1;
                if (gs.mcard[gs.mcur2] == gs.mcard[gs.mfirst]) { gs.mopen2[gs.mcur2] = 2; gs.mopen2[gs.mfirst] = 2; gs.mpairs++; gs.mfirst = -1; }
                else { gs.msecond = gs.mcur2; gs.mwait = 2; }
            }
            return true;
        }
        return false;
    case APP_G_SLIDE:
        if (ev == INPUT_UP) { gs.scur = (gs.scur + 8) % 9; return true; }
        if (ev == INPUT_DOWN) { gs.scur = (gs.scur + 1) % 9; return true; }
        if (ev == INPUT_OK) {
            if (gs.sdone) { g_slide_reset(); return true; }
            int z = 0; while (z < 9 && gs.slide[z]) z++;
            int x = gs.scur % 3, y = gs.scur / 3, zx = z % 3, zy = z / 3;
            if (abs(x - zx) + abs(y - zy) == 1) {
                gs.slide[z] = gs.slide[gs.scur]; gs.slide[gs.scur] = 0;
                bool ok = true; for (int i = 0; i < 8; i++) if (gs.slide[i] != i + 1) ok = false;
                gs.sdone = ok;
            }
            return true;
        }
        return false;
    case APP_G_REACTION:
        if (ev == INPUT_OK) {
            if (gs.rstate == 0) { gs.rstate = 1; gs.rstart = g_now(); gs.rdelay = 1500 + g_rnd(2500); }
            else if (gs.rstate == 1) { gs.rstate = 3; gs.rms = 0; }
            else if (gs.rstate == 2) { gs.rms = (int)(g_now() - gs.rgo); gs.rstate = 3; }
            else { gs.rstate = 0; gs.rms = 0; }
            return true;
        }
        return false;
    case APP_G_WHACK:
        if (ev == INPUT_UP) { gs.wcur = (gs.wcur + 8) % 9; return true; }
        if (ev == INPUT_DOWN) { gs.wcur = (gs.wcur + 1) % 9; return true; }
        if (ev == INPUT_OK) {
            if (!gs.wrun) { g_whack_reset(); return true; }
            if (gs.wcur == gs.wmole) { gs.wscore++; gs.wmole = g_rnd(9); }
            else if (gs.wscore > 0) gs.wscore--;
            gs.wnext = g_now() + 700;
            return true;
        }
        return false;
    case APP_G_GOMOKU:
        if (ev == INPUT_UP) { gs.gcur = (gs.gcur + 48) % 49; return true; }
        if (ev == INPUT_DOWN) { gs.gcur = (gs.gcur + 1) % 49; return true; }
        if (ev == INPUT_OK) {
            if (gs.gdone) { g_gomoku_reset(); return true; }
            if (gs.gm[gs.gcur]) return true;
            gs.gm[gs.gcur] = 1; gs.glast = gs.gcur;
            if (g_gomoku_win(1)) { gs.gdone = true; return true; }
            g_gomoku_ai();
            return true;
        }
        return false;
    case APP_G_HIGHLOW:
        if (gs.hlstate == 0) {
            if (ev == INPUT_UP || ev == INPUT_DOWN) {
                bool high = ev == INPUT_UP;
                bool win = high ? (gs.hlnext >= gs.hlcur) : (gs.hlnext <= gs.hlcur);
                if (win) { gs.hlscore++; gs.rres = 1; } else { gs.hlscore = 0; gs.rres = 0; }
                gs.hlstate = 1; return true;
            }
        } else if (ev == INPUT_OK) { g_highlow_reset(); return true; }
        return false;
    case APP_G_WHEEL:
        if (ev == INPUT_OK && !gs.wrunning) { gs.wrunning = true; gs.wspeed = 10 + g_rnd(10); return true; }
        return false;
    case APP_G_RHYTHM:
        if (gs.rphase == 1 && (ev == INPUT_UP || ev == INPUT_DOWN || ev == INPUT_OK)) {
            int v = ev == INPUT_UP ? 0 : ev == INPUT_DOWN ? 1 : 2;
            if (v == gs.rseq[gs.rpos]) {
                gs.rpos++;
                if (gs.rpos >= gs.rlen) { gs.rphase = 2; gs.rfail = false; gs.rscore++; }
            } else { gs.rphase = 2; gs.rfail = true; }
            return true;
        }
        if (gs.rphase == 2 && ev == INPUT_OK) { int nl = gs.rfail ? 3 : gs.rlen + 1; if (nl > 8) nl = 8; g_rhythm_make(nl); return true; }
        return false;
    case APP_G_CATCH:
        if (ev == INPUT_UP) { gs.cpad -= 14; if (gs.cpad < 0) gs.cpad = 0; return true; }
        if (ev == INPUT_DOWN) { gs.cpad += 14; if (gs.cpad > 198) gs.cpad = 198; return true; }
        if (ev == INPUT_OK) { g_catch_reset(); return true; }
        return false;
    case APP_G_DODGE:
        if (ev == INPUT_UP) { gs.dpad -= 14; if (gs.dpad < 0) gs.dpad = 0; return true; }
        if (ev == INPUT_DOWN) { gs.dpad += 14; if (gs.dpad > 206) gs.dpad = 206; return true; }
        if (ev == INPUT_OK) { g_dodge_reset(); return true; }
        return false;
    default: return false;
    }
}
