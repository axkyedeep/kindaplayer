/* "16D sound": see spatial.h. Portable C, integer maths in the audio path. */
#include <math.h>
#include <string.h>
#include "spatial.h"

const char *const sp_names[SP_MODES] = { "Off", "Slow", "Normal", "Fast" };

#define Q15MAX   32767
#define BLK      32                                  /* control update every 32 frames (about 0.7 ms) */
#define SIDE_G   13107                               /* 0.40 of the stereo difference is kept */
#define OUT_G    29491                               /* 0.90 overall; the soft limiter below catches the peaks */
#define WET_G    26214                               /* 0.80 echo level */
#define FB_G     27853                               /* 0.85 echo feedback: a tail of about 1.3 s */
#define DAMP_G   18022                               /* 0.55: the echo gets duller as it fades */
#define ITD_US   750                                 /* longest delay between the ears, microseconds */

/* seconds per full turn, times 100 */
static const int period100[SP_MODES] = { 0, 1400, 800, 450 };

static short sintab[1024];
static int sintab_ready;

static inline int mq(int a, int k)                   /* a * k >> 15, rounded toward zero (so silence stays silent) */
{
    int p = a * k;
    return (p + ((p >> 31) & 0x7FFF)) >> 15;
}

static inline int sat(int v) { return v > 32767 ? 32767 : (v < -32768 ? -32768 : v); }

/* gentle limiter: linear up to 24576, then bends over so loud peaks do not crackle */
static inline int soft(int v)
{
    int a = v < 0 ? -v : v;
    if (a > 24576) {
        a = 24576 + (((a - 24576) * 13107) >> 15);               /* 0.4 slope above the knee */
        if (a > 32767) a = 32767;
    }
    return v < 0 ? -a : a;
}

static const int comb_base[2][4] = { { 1116, 1188, 1277, 1356 }, { 1139, 1211, 1300, 1379 } };
static const int ap_base[2][2]   = { { 556, 441 }, { 579, 464 } };

static void make_table(void)
{
    if (sintab_ready) return;
    for (int i = 0; i < 1024; i++) sintab[i] = (short)lrint(sin(i * 6.283185307179586 / 1024.0) * 32767.0);
    sintab_ready = 1;
}

static uint32_t inc_for(int rate, int mode)
{
    if (mode <= 0 || mode >= SP_MODES || rate < 1) return 0;
    return (uint32_t)(((uint64_t)1 << 32) * 100 / ((uint64_t)period100[mode] * (uint64_t)rate));
}

void sp_init(Spatial *s, int rate, int mode)
{
    make_table();
    memset(s, 0, sizeof *s);
    if (rate < 8000) rate = 8000;
    if (rate > 96000) rate = 96000;
    if (mode < 0 || mode >= SP_MODES) mode = 0;
    s->rate = rate;
    s->mode = mode;
    s->mix = s->mix_target = mode ? Q15MAX : 0;
    s->inc = inc_for(rate, mode ? mode : 2);
    s->inc2 = (uint32_t)(((uint64_t)s->inc * 41) / 100);         /* height drifts at its own, unrelated pace */
    s->maxd = (int)((int64_t)rate * ITD_US * 65536 / 1000000);
    s->a_src = Q15MAX;
    s->gl = s->gr = s->bl = s->br = Q15MAX;
    for (int c = 0; c < 2; c++) {
        for (int k = 0; k < 4; k++) {
            int n = (int)((int64_t)comb_base[c][k] * rate / 44100);
            s->clen[c][k] = n < 16 ? 16 : (n > SP_COMB ? SP_COMB : n);
        }
        for (int k = 0; k < 2; k++) {
            int n = (int)((int64_t)ap_base[c][k] * rate / 44100);
            s->alen[c][k] = n < 16 ? 16 : (n > SP_AP ? SP_AP : n);
        }
    }
}

void sp_select(Spatial *s, int mode)
{
    if (mode < 0 || mode >= SP_MODES) mode = 0;
    if (mode == s->mode) return;
    if (s->mode == 0 && s->mix == 0) {                           /* starting from nothing: clean slate */
        int rate = s->rate;
        sp_init(s, rate, mode);
        s->mix = 0;
        s->mix_target = Q15MAX;
        return;
    }
    s->mode = mode;
    if (mode) {
        s->inc = inc_for(s->rate, mode);
        s->inc2 = (uint32_t)(((uint64_t)s->inc * 41) / 100);
        s->mix_target = Q15MAX;
    } else {
        s->mix_target = 0;                                       /* fade out, then stop costing anything */
    }
}

/* the direction the sound comes from, turned into gains, delays and tone */
static void control(Spatial *s, int *tl, int *tr)
{
    int idx = (int)(s->phase >> 22);
    int sn = sintab[idx];                                        /* + = right */
    int cs = sintab[(idx + 256) & 1023];                         /* + = in front */
    int e  = sintab[s->phase2 >> 22];                            /* + = above */
    int back = cs < 0 ? -cs : 0;
    int down = e < 0 ? -e : 0;
    int ap = sn < 0 ? -sn : sn;

    s->a_src = Q15MAX - (back >> 1) - mq(down, 4915);            /* duller behind and below */
    int far_g = Q15MAX - mq(ap, 22938);                          /* the far ear is up to 0.7 quieter ... */
    int far_b = Q15MAX - mq(ap, 21299);                          /* ... and loses its high notes (the head's shadow) */
    int d = (int)(((int64_t)s->maxd * ap) >> 15);
    if (sn >= 0) { s->gl = far_g; s->bl = far_b; s->gr = Q15MAX; s->br = Q15MAX; *tl = d; *tr = 0; }
    else         { s->gr = far_g; s->br = far_b; s->gl = Q15MAX; s->bl = Q15MAX; *tl = 0; *tr = d; }
    s->send = 3000 + mq(back, 3300);                             /* more echo when it is behind: sounds farther away */
}

void sp_process(Spatial *s, short *buf, int frames)
{
    if (s->mode == 0 && s->mix == 0) return;                     /* off */
    if (frames > SP_MAX_FRAMES) frames = SP_MAX_FRAMES;
    const int mixstep = 273067 / s->rate > 0 ? 273067 / s->rate : 1;   /* a fade of about 120 ms */

    while (frames > 0) {
        int n = frames < BLK ? frames : BLK;
        int tl, tr;
        control(s, &tl, &tr);
        int dsl = (tl - s->dly_l) / BLK, dsr = (tr - s->dly_r) / BLK;
        const int a_src = s->a_src, gl = s->gl, gr = s->gr, bl = s->bl, br = s->br, send = s->send;

        for (int i = 0; i < n; i++, buf += 2) {
            int L = buf[0], R = buf[1];
            int m = (L + R) >> 1, sd = (L - R) >> 1;

            s->ms += mq(m - s->ms, a_src);                       /* tone of the centre signal */
            s->w = (s->w + 1) & (SP_DLY - 1);
            s->dl[s->w] = (short)s->ms;

            s->dly_l += dsl; s->dly_r += dsr;
            int xl, xr;
            {
                int di = s->dly_l >> 16, fr = (s->dly_l >> 1) & 0x7FFF;
                int p = s->dl[(s->w - di) & (SP_DLY - 1)], q = s->dl[(s->w - di - 1) & (SP_DLY - 1)];
                xl = p + (((q - p) * fr) >> 15);
                di = s->dly_r >> 16; fr = (s->dly_r >> 1) & 0x7FFF;
                p = s->dl[(s->w - di) & (SP_DLY - 1)]; q = s->dl[(s->w - di - 1) & (SP_DLY - 1)];
                xr = p + (((q - p) * fr) >> 15);
            }
            s->yl += mq(xl - s->yl, bl);                         /* head shadow */
            s->yr += mq(xr - s->yr, br);
            int sl = mq(s->yl, gl) + mq(sd, SIDE_G);
            int sr = mq(s->yr, gr) - mq(sd, SIDE_G);

            /* room echo, fed with the centre signal */
            int rin = mq(s->ms, send);
            int rev[2];
            for (int c = 0; c < 2; c++) {
                int acc = 0;
                for (int k = 0; k < 4; k++) {
                    short *cb = s->comb[c][k];
                    int pos = s->cpos[c][k];
                    int o = cb[pos];
                    s->cdamp[c][k] += mq(o - s->cdamp[c][k], DAMP_G);
                    cb[pos] = (short)sat(rin + mq(s->cdamp[c][k], FB_G));
                    if (++pos >= s->clen[c][k]) pos = 0;
                    s->cpos[c][k] = pos;
                    acc += o;
                }
                acc >>= 2;
                for (int k = 0; k < 2; k++) {
                    short *ab = s->ap[c][k];
                    int pos = s->apos[c][k];
                    int bo = ab[pos];
                    ab[pos] = (short)sat(acc + mq(bo, 16384));
                    acc = sat(bo - acc);
                    if (++pos >= s->alen[c][k]) pos = 0;
                    s->apos[c][k] = pos;
                }
                rev[c] = acc;
            }
            sl = soft(mq(sl + mq(rev[0], WET_G), OUT_G));
            sr = soft(mq(sr + mq(rev[1], WET_G), OUT_G));

            if (s->mix < s->mix_target) { s->mix += mixstep; if (s->mix > s->mix_target) s->mix = s->mix_target; }
            else if (s->mix > s->mix_target) { s->mix -= mixstep; if (s->mix < s->mix_target) s->mix = s->mix_target; }
            buf[0] = (short)sat(L + mq(sl - L, s->mix));
            buf[1] = (short)sat(R + mq(sr - R, s->mix));
        }
        if (n == BLK) { s->dly_l = tl; s->dly_r = tr; }          /* land exactly on the target */
        s->phase += s->inc * (uint32_t)n;
        s->phase2 += s->inc2 * (uint32_t)n;
        frames -= n;
    }
    if (s->mode == 0 && s->mix == 0) {                           /* faded out completely: forget the tail */
        int rate = s->rate;
        sp_init(s, rate, 0);
    }
}
