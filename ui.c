#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "eq.h"
#include "spatial.h"
#include "lyrics.h"

/* ---------------- small helpers ---------------- */

/* shorten a text with "..." so that it fits in maxw pixels */
static void fit(char *out, int outsz, const char *s, int maxw, int font)
{
    snprintf(out, outsz, "%s", s);
    if (gfx_text_w(out, font) <= maxw) return;
    for (int n = (int)strlen(s); n > 0; n--) {
        snprintf(out, outsz, "%.*s...", n, s);
        if (gfx_text_w(out, font) <= maxw) return;
    }
}

/* text that is too long scrolls sideways (with a pause before each round); age = frames */
static void scroll_line(int x, int y, const char *s, uint32_t c, int font, int maxw, int age)
{
    int w = gfx_text_w(s, font);
    if (w <= maxw) { gfx_text(x, y, s, c, font); return; }
    const int gap = 56, pause = 45, period = w + gap;
    int ph = age % (period + pause), dx = ph < pause ? 0 : ph - pause;
    gfx_text_clip(x - dx, y, s, c, font, x - 10, x + maxw + 10);
    gfx_text_clip(x - dx + period, y, s, c, font, x - 10, x + maxw + 10);
}

static void fmt_time(char *out, int ms)
{
    if (ms < 0) ms = 0;
    snprintf(out, 16, "%d:%02d", ms / 60000, (ms / 1000) % 60);
}

static void upper(char *o, int n, const char *s)
{
    int i = 0;
    for (; s[i] && i < n - 1; i++) o[i] = (s[i] >= 'a' && s[i] <= 'z') ? (char)(s[i] - 32) : s[i];
    o[i] = 0;
}

static uint32_t rule_col(const Theme *t) { return gfx_mix(t->bg, t->text, t->light ? 70 : 46); }   /* thin lines */
static uint32_t body_col(const Theme *t) { return gfx_mix(t->dim, t->text, 150); }                  /* list text */
static uint32_t sel_col(const Theme *t)  { return t->light ? t->text : t->acc; }                    /* selected row */

static void hrule(const Theme *t, int y) { gfx_rect(0, y, SCR_W, 1, rule_col(t)); }

/* the top row of every screen: accent tick, name on the left, something on the right */
static void top_row(const Theme *t, const char *left, const char *right, uint32_t right_col)
{
    gfx_rect(0, 0, 4, 17, t->acc);
    gfx_text(18, 3, left, t->text, FONT_S);
    if (right) gfx_text(SCR_W - 18 - gfx_text_w(right, FONT_S), 3, right, right_col, FONT_S);
    hrule(t, 18);
}

/* a key name in a small filled box, then what it does; returns the x where it ends */
static int key_hint(const Theme *t, int x, int y, const char *key, const char *what)
{
    int kw = gfx_text_w(key, FONT_S) + 10;
    gfx_rect(x, y, kw, 14, body_col(t));
    gfx_text(x + 5, y + 1, key, t->bg, FONT_S);
    gfx_text(x + kw + 6, y + 1, what, t->dim, FONT_S);
    return x + kw + 6 + gfx_text_w(what, FONT_S) + 16;
}

static int battery(const Theme *t, int pct, int xr, int y)       /* returns the x where it starts */
{
    char b[8];
    if (pct > 100) pct = 100;
    snprintf(b, sizeof b, "%d%%", pct);
    uint32_t bc = pct <= 15 ? RGB(240, 90, 80) : t->text, ln = gfx_mix(t->bg, bc, 150);
    int ix = xr - 18;
    gfx_rect(ix, y, 16, 1, ln); gfx_rect(ix, y + 8, 16, 1, ln);
    gfx_rect(ix, y, 1, 9, ln);  gfx_rect(ix + 15, y, 1, 9, ln);
    gfx_rect(ix + 16, y + 3, 2, 3, ln);
    int fw = 12 * pct / 100;
    if (fw < 1) fw = 1;
    gfx_rect(ix + 2, y + 2, fw, 5, bc);
    int tx = ix - 8 - gfx_text_w(b, FONT_S);
    gfx_text(tx, y - 3, b, t->text, FONT_S);
    return tx;
}

/* a frame of 1 px lines */
static void box(int x, int y, int w, int h, uint32_t c)
{
    gfx_rect(x, y, w, 1, c); gfx_rect(x, y + h - 1, w, 1, c);
    gfx_rect(x, y, 1, h, c); gfx_rect(x + w - 1, y, 1, h, c);
}

static void toast_pill(const Theme *t, const char *msg)
{
    int w = gfx_text_w(msg, FONT_M) + 28, x = (SCR_W - w) / 2, y = 160;
    gfx_blend_rect(x + 3, y + 3, w, 24, RGB(0, 0, 0), 110);
    gfx_rect(x, y, w, 24, sel_col(t));
    gfx_text(x + 14, y + 5, msg, t->bg, FONT_M);
}


/* ---------------- lyrics ---------------- */

/* splits a lyric line into at most two rows of cpl characters (cut at a space when possible; "..." if it is still too long) */
static int wrap_rows(const char *s, int cpl, char rows[2][120])
{
    int n = (int)strlen(s);
    rows[0][0] = rows[1][0] = 0;
    if (cpl > 100) cpl = 100;
    if (n <= cpl) { snprintf(rows[0], 120, "%s", s); return 1; }
    int cut = cpl;
    while (cut > cpl / 2 && s[cut] != ' ') cut--;
    if (s[cut] != ' ') cut = cpl;
    snprintf(rows[0], 120, "%.*s", cut, s);
    const char *rest = s + cut;
    while (*rest == ' ') rest++;
    int rn = (int)strlen(rest);
    if (rn <= cpl) snprintf(rows[1], 120, "%s", rest);
    else snprintf(rows[1], 120, "%.*s...", cpl - 3, rest);
    return 2;
}

/* the lines of the song, with the current one lit; the whole list slides up as the song moves on */
static void lyrics_panel(const UiInfo *u, const Settings *s, const Theme *t)
{
    static int last_cur = -2, last_h;
    static float slide;
    const int top = 40, bot = 194, cy = (top + bot) / 2, stride = 17, gap = 8;
    const int px = s->cover ? 180 : 24, pw = SCR_W - 18 - px;
    const int cpl = pw / gfx_text_w("M", FONT_M);
    char rows[2][120];

    int cur = lyr_at(u->pos_ms + 250);                           /* light a line a moment early so it is read in time */
    int nrow = cur >= 0 ? wrap_rows(lyr_text(cur), cpl, rows) : 1;
    int hcur = nrow * stride;
    if (cur != last_cur) {
        if (cur == last_cur + 1 && last_cur >= 0) slide += (float)(last_h + gap);
        else slide = 0.0f;                                       /* a jump (seeking, a new song): no sliding */
        last_cur = cur; last_h = hcur;
    }
    slide *= 0.70f;
    if (slide < 0.5f) slide = 0.0f;

    uint32_t base = body_col(t);
    float pulse = viz.beat;
    uint32_t litc = gfx_mix(t->acc, t->text, (int)(pulse * 90.0f));
    int y_cur = cy - hcur / 2 + (int)slide;
    if (cur >= 0) gfx_rect(px - 10, y_cur + 1, 2, hcur - 3, t->acc);

    for (int dir = -1; dir <= 1; dir += 2) {                     /* up from the current line, then down */
        int i = cur + dir, y = dir < 0 ? y_cur : y_cur + hcur;
        if (cur < 0 && dir < 0) continue;
        if (cur < 0) { i = 0; y = cy + (int)slide; }
        for (int k = 1; i >= 0 && i < lyr_count && k < 9; i += dir, k++) {
            int nr = wrap_rows(lyr_text(i), cpl, rows), h = nr * stride;
            int ty = dir < 0 ? y - gap - h : y + gap;
            if (cur < 0) ty = y;
            if (ty + h < top || ty > bot) break;
            int fade = 235 - k * 42;
            if (fade < 60) fade = 60;
            uint32_t c = gfx_mix(t->bg, base, fade);
            for (int r = 0; r < nr; r++) {
                int ry = ty + r * stride, edge = ry - top < bot - (ry + stride) ? ry - top : bot - (ry + stride);
                if (edge < 0) continue;
                gfx_text(px, ry, rows[r], edge < 18 ? gfx_mix(t->bg, c, edge * 256 / 18) : c, FONT_M);
            }
            y = dir < 0 ? ty : ty + h;
            if (cur < 0) y = ty + h + gap;
        }
    }
    if (cur >= 0) {
        int nr = wrap_rows(lyr_text(cur), cpl, rows);
        for (int r = 0; r < nr; r++) {
            int ry = y_cur + r * stride;
            if (ry >= top - 2 && ry + stride <= bot + 2) gfx_text(px, ry, rows[r], litc, FONT_M);
        }
    }
    if (!lyr_synced) gfx_text(px + pw - gfx_text_w("APPROX TIMING", FONT_S), top + 1, "APPROX TIMING", t->dim, FONT_S);
}

/* ---------------- player ---------------- */

void ui_draw_player(const UiInfo *u, const Settings *s)
{
    const Theme *t = &viz_themes[s->theme];
    char buf[160], a[16], b[16];

    if (u->hud) {
        viz_backdrop_rows(s, 0, 38);                                 /* the animation lives between the two panels */
        viz_backdrop_rows(s, 197, SCR_H);

        /* top: animation and theme / battery, then track number and state */
        upper(buf, sizeof buf, viz_anim_names[s->anim]);
        upper(a, sizeof a, t->name);
        top_row(t, buf, NULL, 0);
        int bl = SCR_W - 18;
        if (u->battery >= 0) bl = battery(t, u->battery, SCR_W - 18, 6);
        gfx_text(bl - (u->battery >= 0 ? 18 : 0) - gfx_text_w(a, FONT_S), 3, a, t->dim, FONT_S);
        snprintf(buf, sizeof buf, "TRK %02d/%02d", u->track_no, u->track_cnt);
        gfx_text(18, 22, buf, t->text, FONT_S);
        const char *state = u->paused ? "PAUSED" : "PLAYING";
        int sw = gfx_text_w(state, FONT_S);
        gfx_text(SCR_W - 18 - sw, 22, state, t->acc, FONT_S);
        buf[0] = 0;                                                  /* only what is switched on */
        if (s->shuffle) strcat(buf, "SHUFFLE");
        if (s->repeat) { if (buf[0]) strcat(buf, "  "); strcat(buf, s->repeat == 2 ? "REPEAT ONE" : "REPEAT"); }
        if (s->eq > 0 && s->eq < EQ_PRESETS) { if (buf[0]) strcat(buf, "  "); upper(b, sizeof b, eq_names[s->eq]); strcat(buf, b); }
        {
            int xr = SCR_W - 18 - sw - 20;
            int tw0 = buf[0] ? gfx_text_w(buf, FONT_S) : 0;
            if (buf[0]) gfx_text(xr - tw0, 22, buf, t->dim, FONT_S);
            if (s->spatial > 0) {                                    /* 16D is on: shown in the accent colour */
                static const char *const d16 = "16D";
                gfx_text(xr - tw0 - (buf[0] ? 14 : 0) - gfx_text_w(d16, FONT_S), 22, d16, t->acc, FONT_S);
            }
        }
        hrule(t, 36);
        hrule(t, 196);

        /* bottom: title, artist, time, progress */
        scroll_line(18, 203, u->title ? u->title : "", t->text, FONT_XL, 444, u->frame);
        fmt_time(a, u->pos_ms);
        if (u->total_ms > 0) { fmt_time(b, u->total_ms); snprintf(buf, sizeof buf, "%s / %s", a, b); }
        else snprintf(buf, sizeof buf, "%s / --:--", a);
        int tw = gfx_text_w(buf, FONT_M);
        gfx_text(SCR_W - 18 - tw, 233, buf, t->dim, FONT_M);
        scroll_line(18, 233, u->artist ? u->artist : "", t->acc, FONT_M, 444 - tw - 16, u->frame);

        const int bx = 18, bw = 444, by = 252, bh = 14;
        int fw;
        if (u->total_ms > 0) {
            fw = (int)((long long)u->pos_ms * bw / u->total_ms);
            if (fw > bw) fw = bw;
        } else {
            fw = (u->pos_ms / 1000) % bw / 8;                        /* unknown length: a little crawl */
        }
        if (fw < 2) fw = 2;
        uint32_t dots = gfx_mix(t->bg, t->text, 52);
        for (int j = 0; j < bh; j++)                                 /* the part still to play is a fine dot grid */
            for (int i = fw + (((fw + j) & 1) ? 1 : 0); i < bw; i += 2) gfx_px(bx + i, by + j, dots);
        gfx_rect(bx, by, fw, bh, t->acc);
        gfx_rect(bx + fw - 2, by, 2, bh, t->text);

        if (u->lyrics && lyr_count > 0) lyrics_panel(u, s, t);

        if (u->show_help && !u->toast) {
            static const char *const h[4] = {
                "X Play/Pause    L / R Track    Left / Right Seek",
                "Down Sound    Square Animation    Triangle Theme",
                "Up 16D sound    O Lyrics / hide text    Volume: PSP keys",
                "Start Library    Select Settings" };
            gfx_rect(26, 76, 428, 86, t->bg);
            box(26, 76, 428, 86, rule_col(t));
            gfx_rect(26, 76, 4, 86, t->acc);
            for (int i = 0; i < 4; i++) gfx_text(44, 87 + i * 16, h[i], i == 3 ? t->text : t->dim, FONT_S);
        }
    }
    if (u->toast && u->toast[0]) toast_pill(t, u->toast);
}

/* ---------------- library ---------------- */

void ui_draw_list(const Settings *s, int count, int sel, int top, int playing,
                  const char *(*name_of)(int idx), int frame, int sel_age)
{
    const Theme *t = &viz_themes[s->theme];
    char buf[200], row[200];
    const int y0 = 60, rh = 18, lx = 12, lw = 300;
    const int digits = count >= 1000 ? 4 : (count >= 100 ? 3 : 2);
    const int textx = 18 + digits * 8 + 14, maxw = lx + lw - textx - 8;
    const uint32_t sc = sel_col(t);

    viz_backdrop(s);
    top_row(t, "MUSIC PLAYER", "MS0:/MUSIC", t->dim);
    gfx_text(18, 26, "LIBRARY", t->text, FONT_XL);
    {
        int bw = gfx_text_w("TRACKS", FONT_S) + 16;
        gfx_rect(SCR_W - 18 - bw, 29, bw, 16, sc);
        gfx_text(SCR_W - 18 - bw + 8, 31, "TRACKS", t->bg, FONT_S);
    }
    hrule(t, 55);

    for (int r = 0; r < UI_LIST_ROWS; r++) {
        int i = top + r;
        if (i >= count) break;
        int y = y0 + r * rh, isel = i == sel, iplay = i == playing;
        uint32_t fg = isel ? t->bg : (iplay ? t->acc : body_col(t));
        if (isel) gfx_rect(lx, y, lw, rh - 1, sc);
        if (iplay) gfx_play_icon(18, y + 3, 10, isel ? t->bg : t->acc);
        else { snprintf(row, sizeof row, "%0*d", digits, i + 1); gfx_text(18, y + 1, row, isel ? t->bg : t->dim, FONT_M); }
        snprintf(buf, sizeof buf, "%s", name_of(i));
        if (isel) scroll_line(textx, y + 1, buf, fg, FONT_M, maxw, sel_age);
        else { fit(row, sizeof row, buf, maxw, FONT_M); gfx_text(textx, y + 1, row, fg, FONT_M); }
    }

    if (count > UI_LIST_ROWS) {                                  /* scroll bar */
        int th = UI_LIST_ROWS * rh - 1, bh = th * UI_LIST_ROWS / count;
        if (bh < 12) bh = 12;
        int by = y0 + (th - bh) * top / (count - UI_LIST_ROWS);
        gfx_rect(lx + lw + 4, y0, 2, th, rule_col(t));
        gfx_rect(lx + lw + 4, by, 2, bh, t->acc);
    }

    /* what is playing now: cover, name, position */
    const int px = 330;
    if (s->cover) viz_cover(s, px, 62);
    if (playing >= 0 && playing < count) {
        scroll_line(px, 197, name_of(playing), t->text, FONT_M, 128, frame);
        gfx_text(px, 217, "NOW PLAYING", t->acc, FONT_S);
        snprintf(buf, sizeof buf, "%02d/%02d", playing + 1, count);
        gfx_text(px + 128 - gfx_text_w(buf, FONT_S), 217, buf, t->dim, FONT_S);
    }

    hrule(t, 246);
    int x = 18;
    x = key_hint(t, x, 251, "X", "PLAY");
    x = key_hint(t, x, 251, "TRI", "NOW PLAYING");
    x = key_hint(t, x, 251, "L/R", "PAGE");
    key_hint(t, x, 251, "O", "BACK");
    snprintf(buf, sizeof buf, "%d / %d", count ? sel + 1 : 0, count);
    gfx_text(SCR_W - 18 - gfx_text_w(buf, FONT_S), 252, buf, t->dim, FONT_S);
}

/* ---------------- settings ---------------- */

static const char *const setting_labels[UI_SETTING_COUNT] = {
    "Animation", "Colour theme", "Sound", "16D sound", "Cover art", "Sensitivity", "Speed", "Bars", "Glow",
    "Auto-cycle", "Shuffle", "Repeat", "CPU speed", "Keep awake", "Stats box"
};

/* what kind of control an item is: 0 text, 1 on/off switch, 2 slider */
static int setting_kind(int i)
{
    if (i == UI_SET_SENS || i == UI_SET_SPEED) return 2;
    if (i == UI_SET_GLOW || i == UI_SET_AUTO || i == UI_SET_SHUF || i == UI_SET_AWAKE || i == UI_SET_INFO) return 1;
    return 0;
}

/* current value as text (switches and sliders return their number / state) */
static int setting_value(const Settings *s, int i, char *out, int n)
{
    switch (i) {
    case UI_SET_ANIM:  snprintf(out, n, "%s", viz_anim_names[s->anim]); return 0;
    case UI_SET_THEME: snprintf(out, n, "%s", viz_themes[s->theme].name); return 0;
    case UI_SET_SOUND: snprintf(out, n, "%s", eq_names[s->eq]); return 0;
    case UI_SET_SPATIAL: snprintf(out, n, "%s", sp_names[s->spatial]); return 0;
    case UI_SET_COVER: snprintf(out, n, "%s", s->cover == 2 ? "Themed" : (s->cover ? "Colour" : "Off")); return 0;
    case UI_SET_SENS:  snprintf(out, n, "%d", s->sens); return s->sens;
    case UI_SET_SPEED: snprintf(out, n, "%d", s->speed); return s->speed;
    case UI_SET_BARS:  snprintf(out, n, "%d", s->bars32 ? 32 : 16); return 0;
    case UI_SET_GLOW:  snprintf(out, n, "%s", s->glow ? "On" : "Off"); return s->glow;
    case UI_SET_AUTO:  snprintf(out, n, "%s", s->autocycle ? "On" : "Off"); return s->autocycle;
    case UI_SET_SHUF:  snprintf(out, n, "%s", s->shuffle ? "On" : "Off"); return s->shuffle;
    case UI_SET_REP:   snprintf(out, n, "%s", s->repeat == 2 ? "One song" : (s->repeat ? "All" : "Off")); return 0;
    case UI_SET_CPU:   snprintf(out, n, "%d MHz", s->cpu333 ? 333 : 222); return 0;
    case UI_SET_INFO:  snprintf(out, n, "%s", s->info ? "On" : "Off"); return s->info;
    default:           snprintf(out, n, "%s", s->keepawake ? "On" : "Off"); return s->keepawake;
    }
}

int ui_settings_change(Settings *s, int item, int dir)
{
    Settings old = *s;
    switch (item) {
    case UI_SET_ANIM:  s->anim = (s->anim + dir + NUM_ANIMS) % NUM_ANIMS; break;
    case UI_SET_THEME: s->theme = (s->theme + dir + NUM_THEMES) % NUM_THEMES; break;
    case UI_SET_SOUND: s->eq = (s->eq + dir + EQ_PRESETS) % EQ_PRESETS; break;
    case UI_SET_SPATIAL: s->spatial = (s->spatial + dir + SP_MODES) % SP_MODES; break;
    case UI_SET_INFO:  s->info = !s->info; break;
    case UI_SET_COVER: s->cover = (s->cover + dir + 3) % 3; break;
    case UI_SET_SENS:  s->sens += dir; break;
    case UI_SET_SPEED: s->speed += dir; break;
    case UI_SET_BARS:  s->bars32 = !s->bars32; break;
    case UI_SET_GLOW:  s->glow = !s->glow; break;
    case UI_SET_AUTO:  s->autocycle = !s->autocycle; break;
    case UI_SET_SHUF:  s->shuffle = !s->shuffle; break;
    case UI_SET_REP:   s->repeat = (s->repeat + dir + 3) % 3; break;
    case UI_SET_CPU:   s->cpu333 = !s->cpu333; break;
    default:           s->keepawake = !s->keepawake; break;
    }
    settings_clamp(s);
    return memcmp(&old, s, sizeof old) != 0;
}

void ui_draw_settings(const Settings *s, int sel)
{
    const Theme *t = &viz_themes[s->theme];
    char val[40], buf[40];
    const int y0 = 22, rh = 14, vx = 250;
    const uint32_t sc = sel_col(t);

    viz_backdrop(s);
    top_row(t, "MUSIC PLAYER", "SETTINGS", t->acc);

    for (int i = 0; i < UI_SETTING_COUNT; i++) {
        int y = y0 + i * rh, isel = i == sel;
        uint32_t fg = isel ? t->bg : body_col(t), on = isel ? t->bg : t->acc;
        if (isel) gfx_rect(12, y, SCR_W - 24, rh - 1, sc);
        gfx_text(22, y, setting_labels[i], fg, FONT_M);
        int v = setting_value(s, i, val, sizeof val), kind = setting_kind(i);
        if (kind == 1) {                                         /* on / off tag */
            const char *w = v ? "ON" : "OFF";
            int bw = 34;
            if (v) {
                gfx_rect(vx, y + 1, bw, 12, on);
                gfx_text(vx + (bw - gfx_text_w(w, FONT_S)) / 2, y + 1, w, isel ? sc : t->bg, FONT_S);
            } else {
                box(vx, y + 1, bw, 12, isel ? t->bg : rule_col(t));
                gfx_text(vx + (bw - gfx_text_w(w, FONT_S)) / 2, y + 1, w, isel ? t->bg : t->dim, FONT_S);
            }
        } else if (kind == 2) {                                  /* slider: a row of small blocks */
            int max = i == UI_SET_SENS ? 10 : 9;
            for (int k = 0; k < max; k++) {
                uint32_t c = k < v ? on : (isel ? gfx_mix(sc, t->bg, 110) : rule_col(t));
                gfx_rect(vx + k * 10, y + 2, 8, 9, c);
            }
            gfx_text(vx + max * 10 + 8, y, val, isel ? t->bg : t->dim, FONT_M);
        } else {
            gfx_text(vx, y, val, isel ? t->bg : t->dim, FONT_M);
            if (isel) {
                gfx_text(vx - 16, y, "<", t->bg, FONT_M);
                gfx_text(vx + gfx_text_w(val, FONT_M) + 8, y, ">", t->bg, FONT_M);
            }
        }
    }

    hrule(t, 246);
    int x = 18;
    x = key_hint(t, x, 251, "UP/DOWN", "SELECT");
    x = key_hint(t, x, 251, "L/R", "CHANGE");
    key_hint(t, x, 251, "O", "BACK");
    snprintf(buf, sizeof buf, "%d / %d", sel + 1, UI_SETTING_COUNT);
    gfx_text(SCR_W - 18 - gfx_text_w(buf, FONT_S), 252, buf, t->dim, FONT_S);
}

/* ---------------- message card ---------------- */

void ui_draw_notice(const Settings *s, const char *heading, const char **lines, int n)
{
    const Theme *t = &viz_themes[s->theme];
    int mw = gfx_text_w(heading, FONT_L);
    for (int i = 0; i < n; i++) { int w = gfx_text_w(lines[i], FONT_M); if (w > mw) mw = w; }
    int w = mw + 56, h = 58 + n * 18, x, y;
    if (w > SCR_W - 20) w = SCR_W - 20;
    if (w < 260) w = 260;
    x = (SCR_W - w) / 2; y = (SCR_H - h) / 2;
    gfx_blend_rect(0, 0, SCR_W, SCR_H, t->bg, 170);
    gfx_rect(x, y, w, h, t->bg);
    box(x, y, w, h, rule_col(t));
    gfx_rect(x, y, 4, h, t->acc);
    gfx_text(x + 22, y + 14, heading, t->acc, FONT_L);
    gfx_rect(x + 22, y + 38, w - 44, 1, rule_col(t));
    for (int i = 0; i < n; i++) gfx_text(x + 22, y + 48 + i * 18, lines[i], t->dim, FONT_M);
}
