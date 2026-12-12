/* "16D sound": the music travels in a slow circle around the listener's head, with a
 * little room echo. For headphones.
 *
 * How it works (all integer maths, cheap enough for the PSP):
 *  - the song is mixed to one centre signal that is placed at an angle that keeps turning;
 *  - the far ear hears it a little later (up to 0.75 ms), quieter and duller than the near ear,
 *    which is what the brain uses to tell left from right;
 *  - when the sound is behind, or below, it gets duller and the echo grows, which gives the
 *    impression of front / back and up / down;
 *  - a small room reverb (Schroeder / Freeverb style) adds the "big space" feel;
 *  - a little of the original stereo difference is kept so the music does not collapse to mono. */
#ifndef SPATIAL_H
#define SPATIAL_H
#include <stdint.h>

#define SP_MODES      4                   /* Off, Slow, Medium, Fast */
#define SP_MAX_FRAMES 4112                /* longest buffer sp_process() handles in one go */

extern const char *const sp_names[SP_MODES];

#define SP_DLY   128                      /* ear delay line (power of two) */
#define SP_COMB  1536                     /* longest comb delay at 48 kHz is about 1500 */
#define SP_AP    640

typedef struct {
    int rate, mode;
    int mix;                              /* 0..32768: share of the effect in the output (fades in / out) */
    int mix_target;
    uint32_t phase, phase2;               /* direction and height, 2^32 = one full turn */
    uint32_t inc, inc2;                   /* per frame */
    int maxd;                             /* longest ear delay in frames, Q16 */
    int dly_l, dly_r;                     /* current ear delays, Q16 frames */
    int a_src;                            /* tone of the centre signal (Q15, 32768 = bright) */
    int ms;                               /* the centre signal after its tone filter */
    int gl, gr, bl, br;                   /* ear gains and head-shadow filter strengths (Q15) */
    int yl, yr;                           /* head-shadow filter states */
    int send;                             /* how much of the centre signal goes to the echo (Q15) */
    int w;                                /* write position in the ear delay line */
    short dl[SP_DLY];
    /* reverb: 4 combs and 2 all-pass filters per channel */
    int clen[2][4], alen[2][2];
    int cpos[2][4], apos[2][2];
    int cdamp[2][4];
    short comb[2][4][SP_COMB];
    short ap[2][2][SP_AP];
} Spatial;

/* Start for a sample rate and mode (clears all history). */
void sp_init(Spatial *s, int rate, int mode);
/* Change the mode; the effect fades in and out over about 120 ms so there is no click. */
void sp_select(Spatial *s, int mode);
/* Process interleaved stereo 16-bit audio in place. Does nothing (and costs nothing) when off. */
void sp_process(Spatial *s, short *buf, int frames);

#endif
