#include <stdio.h>
#include <string.h>
#include "lyrics.h"

#ifdef HOST_TEST
#include "host_io.h"
#else
#include <pspiofilemgr.h>
#endif

#define POOL_SIZE (24 * 1024)
#define LINE_MAX_CHARS 118
#define IN_MAX (64 * 1024)

typedef struct { int ms; int off; } LyLine;

int lyr_count, lyr_synced;
static LyLine g_ln[LYR_MAX];
static char   g_pool[POOL_SIZE];
static int    g_pool_used;
static unsigned char g_in[IN_MAX];        /* the file, or the tag frame, as read */
static char   g_txt[IN_MAX + 8];          /* the same text folded to ASCII */

void lyr_clear(void) { lyr_count = 0; lyr_synced = 0; g_pool_used = 0; }
const char *lyr_text(int i) { return (i >= 0 && i < lyr_count) ? g_pool + g_ln[i].off : ""; }
int lyr_ms(int i) { return (i >= 0 && i < lyr_count) ? g_ln[i].ms : 0; }

int lyr_at(int pos_ms)
{
    int r = -1;
    for (int i = 0; i < lyr_count; i++) { if (g_ln[i].ms <= pos_ms) r = i; else break; }
    return r;
}

/* ---------- turning any text into plain ASCII ---------- */

static const char fold_latin1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";   /* U+00C0 .. U+00FF */
static const char fold_ext_a[]  = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIi??JjKkkLlLlLl??LlNnNnNn?NnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";                                                       /* U+0100 .. U+017F */
static const char fold_ext_add[] = "AaBbBbBbCcDdDdDdDdDdEeEeEeEeEeFfGgHhHhHhHhHhIiIiKkKkKkLlLlLlLlMmMmMmNnNnNnNnOoOoOoOoPpPpRrRrRrRrSsSsSsSsSsTtTtTtTtUuUuUuUuUuVvVvWwWwWwWwWwXxXxYyZzZzZzhtwy??????AaAaAaAaAaAaAaAaAaAaAaAaEeEeEeEeEeEeEeEeIiIiOoOoOoOoOoOoOoOoOoOoOoOoUuUuUuUuUuUuUuYyYyYyYy??????";                                                    /* U+1E00 .. U+1EFF */

/* one character in, 0..3 ASCII characters out; returns how many */
static int fold_cp(unsigned cp, char *o)
{
    if (cp == '\n' || cp == '\r') { o[0] = (char)cp; return 1; }
    if (cp == '\t' || cp == 0xA0 || cp == 0x2009 || cp == 0x200A) { o[0] = ' '; return 1; }
    if (cp < 32 || cp == 127) return 0;
    if (cp < 127) { o[0] = (char)cp; return 1; }
    if (cp == 0xFEFF || cp == 0x200B || cp == 0x200C || cp == 0x200D || (cp >= 0x0300 && cp < 0x0370)) return 0;   /* BOM, zero-width, combining marks */
    if (cp >= 0xC0 && cp <= 0xFF) { o[0] = fold_latin1[cp - 0xC0]; return 1; }
    if (cp >= 0x100 && cp <= 0x17F) { o[0] = fold_ext_a[cp - 0x100]; return 1; }
    if (cp >= 0x1E00 && cp <= 0x1EFF) { o[0] = fold_ext_add[cp - 0x1E00]; return 1; }
    if (cp == 0x2018 || cp == 0x2019 || cp == 0x201A || cp == 0x2032) { o[0] = '\''; return 1; }
    if (cp == 0x201C || cp == 0x201D || cp == 0x201E || cp == 0x2033) { o[0] = '"'; return 1; }
    if (cp >= 0x2010 && cp <= 0x2015) { o[0] = '-'; return 1; }
    if (cp == 0x2026) { o[0] = o[1] = o[2] = '.'; return 3; }
    if (cp == 0x2022 || cp == 0x266A || cp == 0x266B) { o[0] = '*'; return 1; }
    o[0] = '?';
    return 1;
}

/* appends one character, squeezing runs of "?" and of spaces */
static int put_ascii(char *out, int o, int max, unsigned cp)
{
    char t[3];
    int n = fold_cp(cp, t);
    for (int i = 0; i < n && o < max; i++) {
        if (t[i] == '?' && o > 0 && out[o - 1] == '?') continue;
        out[o++] = t[i];
    }
    return o;
}

/* enc: ID3 text encoding 0 = Latin-1, 1 = UTF-16 with BOM, 2 = UTF-16 BE, 3 = UTF-8. Returns the length written to out. */
static int text_fold(int enc, const unsigned char *d, int n, char *out, int max)
{
    int o = 0, i = 0;
    if (enc == 1 || enc == 2) {
        int le = 0;
        if (enc == 1 && n >= 2 && d[0] == 0xFF && d[1] == 0xFE) { le = 1; i = 2; }
        else if (enc == 1 && n >= 2 && d[0] == 0xFE && d[1] == 0xFF) { i = 2; }
        for (; i + 1 < n; i += 2) {
            unsigned u = le ? (d[i] | (d[i + 1] << 8)) : ((d[i] << 8) | d[i + 1]);
            if (u >= 0xD800 && u < 0xE000) {                        /* a pair of surrogates: one character outside the basic set */
                if (u < 0xDC00 && i + 3 < n) i += 2;
                u = '?';
            }
            o = put_ascii(out, o, max, u);
        }
    } else if (enc == 0) {
        for (; i < n; i++) o = put_ascii(out, o, max, d[i]);
    } else {
        while (i < n) {
            unsigned c = d[i], cp = '?', extra = 0;
            if (c < 0x80) { cp = c; }
            else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
            else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
            else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
            else { i++; o = put_ascii(out, o, max, '?'); continue; }     /* stray byte */
            i++;
            int bad = 0;
            for (unsigned k = 0; k < extra; k++) {
                if (i < n && (d[i] & 0xC0) == 0x80) { cp = (cp << 6) | (d[i] & 0x3F); i++; }
                else { bad = 1; break; }
            }
            o = put_ascii(out, o, max, bad ? '?' : cp);
        }
    }
    out[o] = 0;
    return o;
}

/* ---------- storing lines ---------- */

static void add_line(int ms, const char *text, int len)
{
    while (len > 0 && (text[len - 1] == ' ')) len--;
    while (len > 0 && text[0] == ' ') { text++; len--; }
    if (len > LINE_MAX_CHARS) len = LINE_MAX_CHARS;
    if (lyr_count >= LYR_MAX || g_pool_used + len + 1 > POOL_SIZE) return;
    memcpy(g_pool + g_pool_used, text, (size_t)len);
    g_pool[g_pool_used + len] = 0;
    g_ln[lyr_count].ms = ms;
    g_ln[lyr_count].off = g_pool_used;
    g_pool_used += len + 1;
    lyr_count++;
}

/* "mm:ss", "mm:ss.xx" or "mm:ss.xxx" starting at p. Returns 1 and moves *end past it when valid. */
static int parse_time(const char *p, const char **end, int *ms)
{
    int m = 0, s = 0, f = 0, nd = 0, fd = 0;
    if (*p < '0' || *p > '9') return 0;
    while (*p >= '0' && *p <= '9') { m = m * 10 + (*p - '0'); if (++nd > 3) return 0; p++; }
    if (*p != ':') return 0;
    p++;
    if (*p < '0' || *p > '9') return 0;
    nd = 0;
    while (*p >= '0' && *p <= '9') { s = s * 10 + (*p - '0'); if (++nd > 2) return 0; p++; }
    if (*p == '.' || *p == ':') {
        p++;
        while (*p >= '0' && *p <= '9') { if (fd < 3) { f = f * 10 + (*p - '0'); fd++; } p++; }
    }
    *ms = m * 60000 + s * 1000 + (fd == 1 ? f * 100 : fd == 2 ? f * 10 : f);
    *end = p;
    return 1;
}

static void sort_lines(void)                      /* by time, equal times keep their order */
{
    for (int i = 1; i < lyr_count; i++) {
        LyLine k = g_ln[i];
        int j = i - 1;
        while (j >= 0 && g_ln[j].ms > k.ms) { g_ln[j + 1] = g_ln[j]; j--; }
        g_ln[j + 1] = k;
    }
}

static int atoi_simple(const char *p)
{
    int sg = 1, v = 0;
    while (*p == ' ') p++;
    if (*p == '-') { sg = -1; p++; } else if (*p == '+') p++;
    while (*p >= '0' && *p <= '9' && v < 100000) { v = v * 10 + (*p - '0'); p++; }
    return sg * v;
}

/* LRC text (or plain text) that has already been folded to ASCII in t[0..n) */
static int parse_ascii(char *t, int n, int total_ms)
{
    int offset = 0, timed = 0, plain_start;
    lyr_clear();
    plain_start = 0;
    int pos = 0;
    while (pos < n) {
        int e = pos;
        while (e < n && t[e] != '\n' && t[e] != '\r') e++;
        char *p = t + pos;
        char saved = t[e];
        t[e] = 0;
        while (*p == ' ') p++;
        int times[10], nt = 0, meta = 0;
        while (*p == '[') {
            const char *q = p + 1;
            int ms;
            if (parse_time(q, &q, &ms) && *q == ']') { if (nt < 10) times[nt++] = ms; p = (char *)q + 1; while (*p == ' ') p++; continue; }
            if (!strncmp(q, "offset:", 7)) offset = atoi_simple(q + 7);
            meta = 1;
            break;
        }
        if (!meta) {
            char *w = p, *r = p;                               /* drop word timings like <00:12.30> inside the line */
            while (*r) {
                if (*r == '<') { const char *q = r + 1; int ms; if (parse_time(q, &q, &ms) && *q == '>') { r = (char *)q + 1; continue; } }
                *w++ = *r++;
            }
            *w = 0;
            int len = (int)(w - p);
            if (nt > 0) { for (int i = 0; i < nt; i++) add_line(times[i], p, len); timed = 1; }
            else if (len > 0) add_line(-1, p, len);
        }
        t[e] = saved;
        pos = e + 1;
    }
    (void)plain_start;
    if (timed) {
        int k = 0;                                             /* plain lines between timed ones have no time: leave them out */
        for (int i = 0; i < lyr_count; i++) if (g_ln[i].ms >= 0) g_ln[k++] = g_ln[i];
        lyr_count = k;
        for (int i = 0; i < lyr_count; i++) { g_ln[i].ms -= offset; if (g_ln[i].ms < 0) g_ln[i].ms = 0; }
        sort_lines();
        k = 0;                                                 /* two blank lines in a row make one */
        for (int i = 0; i < lyr_count; i++)
            if (k > 0 && !g_pool[g_ln[i].off] && !g_pool[g_ln[k - 1].off]) continue; else g_ln[k++] = g_ln[i];
        lyr_count = k;
        lyr_synced = 1;
    } else if (lyr_count > 0) {                                /* no times at all: spread the lines evenly over the song */
        int span = total_ms > 20000 ? total_ms - 8000 : lyr_count * 4000;
        for (int i = 0; i < lyr_count; i++) g_ln[i].ms = (int)((long long)span * i / lyr_count) + 1500;
        lyr_synced = 0;
    }
    return lyr_count;
}


int lyr_parse(const unsigned char *utf8, int n, int total_ms)
{
    if (n > IN_MAX) n = IN_MAX;
    int o = text_fold(3, utf8, n, g_txt, IN_MAX);
    return parse_ascii(g_txt, o, total_ms);
}

/* ---------- reading lyrics from a file or from the tag ---------- */

static int read_file(const char *path, unsigned char *buf, int max)
{
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0777);
    if (fd < 0) return -1;
    int n = sceIoRead(fd, buf, max);
    sceIoClose(fd);
    return n;
}

static int try_lrc_file(const char *mp3_path, int total_ms)
{
    char p[300];
    snprintf(p, sizeof p, "%s", mp3_path);
    char *dot = strrchr(p, '.'), *slash = strrchr(p, '/');
    if (!dot || (slash && dot < slash)) dot = p + strlen(p);
    if ((size_t)(dot - p) + 5 >= sizeof p) return 0;
    static const char *const ext[2] = { ".lrc", ".LRC" };
    for (int e = 0; e < 2; e++) {
        strcpy(dot, ext[e]);
        int n = read_file(p, g_in, IN_MAX);
        if (n > 0 && lyr_parse(g_in, n, total_ms) > 0) return lyr_count;
    }
    return 0;
}

/* skips a text-encoding-aware, zero-terminated string; returns the index after it */
static int skip_cstr(int enc, const unsigned char *d, int i, int n)
{
    if (enc == 1 || enc == 2) { while (i + 1 < n && (d[i] || d[i + 1])) i += 2; return i + 2 < n ? i + 2 : n; }
    while (i < n && d[i]) i++;
    return i < n ? i + 1 : n;
}

static int try_tag(const char *mp3_path, const Meta *m, int total_ms)
{
    int off = m->lyr_off, len = m->lyr_len;
    if (m->lyr_kind == 0 || len < 8) return 0;
    if (len > IN_MAX) len = IN_MAX;
    SceUID fd = sceIoOpen(mp3_path, PSP_O_RDONLY, 0777);
    if (fd < 0) return 0;
    sceIoLseek32(fd, off, PSP_SEEK_SET);
    int n = sceIoRead(fd, g_in, len);
    sceIoClose(fd);
    if (n < 8) return 0;
    if (m->lyr_unsync) {                                       /* undo the 0xFF 0x00 padding of unsynchronised tags */
        int o = 0;
        for (int i = 0; i < n; i++) { g_in[o++] = g_in[i]; if (g_in[i] == 0xFF && i + 1 < n && g_in[i + 1] == 0) i++; }
        n = o;
    }
    int enc = g_in[0];
    if (enc > 3) return 0;
    if (m->lyr_kind == 1) {                                    /* USLT: unsynchronised text (some tags hold LRC text in it) */
        int i = skip_cstr(enc, g_in, 4, n);
        int o = text_fold(enc, g_in + i, n - i, g_txt, IN_MAX);
        return parse_ascii(g_txt, o, total_ms);
    }
    /* SYLT: a list of (text, time) pairs */
    int fmt = g_in[4], i = skip_cstr(enc, g_in, 6, n);
    lyr_clear();
    while (i < n - 4) {
        int j = i;
        if (enc == 1 || enc == 2) { while (j + 1 < n && (g_in[j] || g_in[j + 1])) j += 2; } else { while (j < n && g_in[j]) j++; }
        char tmp[200];
        int tl = text_fold(enc, g_in + i, j - i, tmp, (int)sizeof tmp - 1);
        j += (enc == 1 || enc == 2) ? 2 : 1;
        if (j + 4 > n) break;
        unsigned long t = ((unsigned long)g_in[j] << 24) | (g_in[j + 1] << 16) | (g_in[j + 2] << 8) | g_in[j + 3];
        int ms = fmt == 1 ? (int)(t * 1306UL / 50UL) : (int)t;      /* MPEG frames are about 26.12 ms */
        char *s = tmp;
        while (tl > 0 && (*s == '\n' || *s == '\r' || *s == ' ')) { s++; tl--; }
        while (tl > 0 && (s[tl - 1] == '\n' || s[tl - 1] == '\r' || s[tl - 1] == ' ')) tl--;
        add_line(ms, s, tl);
        i = j + 4;
    }
    if (lyr_count > 0) { sort_lines(); lyr_synced = 1; }
    return lyr_count;
}

int lyr_load(const char *mp3_path, const Meta *m, int total_ms)
{
    lyr_clear();
    if (try_lrc_file(mp3_path, total_ms)) return lyr_count;
    lyr_clear();
    if (try_tag(mp3_path, m, total_ms)) return lyr_count;
    lyr_clear();
    return 0;
}
