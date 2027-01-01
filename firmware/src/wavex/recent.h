/* WaveX Mini / wavexradio.com: RECENT, what the radio heard: side, frequency, tone (when read), the strongest level,
 * when and how long. Our own code; no hardware here (host-tested). Kept in RAM until power-off. */
#ifndef WAVEX_RECENT_H
#define WAVEX_RECENT_H

#include <stdbool.h>
#include <stdint.h>

#define RECENT_N       24u
#define RECENT_MERGE_MS 5000u     /* heard again on the same frequency within 5 s: the same conversation */
#define RECENT_MIN_MS   300u      /* shorter than this, and new: noise, not kept */

typedef struct {
	uint32_t f;                    /* 10 Hz */
	uint32_t t0, t1;               /* first and last heard (ms) */
	uint16_t tone;                 /* radio/tones.h encoding, 0: none read */
	int8_t   peak;                 /* dBm */
	uint8_t  side;
	uint16_t count;                /* how many times (merged) */
} RecentItem;

typedef struct {
	RecentItem it[RECENT_N];
	uint8_t    n, head;            /* head: the newest */
	bool       open, fresh;        /* a signal is being heard now; it started a new item */
} Recent;

void    RECENT_Init(Recent *r);
void    RECENT_Open(Recent *r, uint8_t side, uint32_t f, uint32_t now);   /* the squelch opened */
void    RECENT_Level(Recent *r, int dbm, uint16_t tone, uint32_t now);   /* while it is open */
void    RECENT_Close(Recent *r, uint32_t now);                           /* the squelch closed */
uint8_t RECENT_Count(const Recent *r);
const RecentItem *RECENT_At(const Recent *r, uint8_t i);                /* 0: the newest */
char   *RECENT_Ago(char *b, uint32_t now, uint32_t t);                  /* "now", "12 s", "4 min", "2 h" */

#endif
