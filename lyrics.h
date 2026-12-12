/* Song lyrics: a .lrc file next to the song (same name), or lyrics stored inside the MP3's ID3 tag.
 * Lines are kept as plain ASCII (accents are folded, other scripts show as "?") together with their times. */
#ifndef LYRICS_H
#define LYRICS_H
#include "meta.h"

#define LYR_MAX 600

extern int lyr_count;       /* number of lines, 0 = this song has no lyrics */
extern int lyr_synced;      /* 1 = times come from the file, 0 = plain text spread evenly over the song */

void lyr_clear(void);
/* Looks for lyrics for this song. Returns the number of lines found. total_ms may be 0 if not known yet. */
int  lyr_load(const char *mp3_path, const Meta *m, int total_ms);
/* Line that should be lit at this time (ms), or -1 before the first line. */
int  lyr_at(int pos_ms);
const char *lyr_text(int i);
int  lyr_ms(int i);

/* shared with the tests */
int  lyr_parse(const unsigned char *utf8, int n, int total_ms);

#endif
