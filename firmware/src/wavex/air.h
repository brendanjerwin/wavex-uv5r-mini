/* WaveX Mini / wavexradio.com: what 0.2.0 adds around TEXT, without hardware (host-tested, tests/host/air_host.c):
 * the names heard (who.c), a position in a text (where.c) and the relay's rules (relay.c). Our own code.
 * The packets, byte by byte: docs/AIR-020.md. */
#ifndef WAVEX_AIR_H
#define WAVEX_AIR_H

#include <stdbool.h>
#include <stdint.h>
#include "wavex/txt.h"

/* ------------------------------------------------------------------------------------------- the names heard */
#define WHO_N 6u
typedef struct {
	char     name[TXT_NAME + 1], call[TXT_NAME + 1];
	uint32_t f, t;              /* where and when */
} WhoOne;
typedef struct { WhoOne it[WHO_N]; uint8_t n; } WhoList;     /* the newest first */
void WHO_Add(WhoList *l, const char *name, const char *call, uint32_t f, uint32_t now);
char *WHO_Text(char *b, const WhoOne *w);                    /* "ALEX N0CALL" (22 bytes); "" when there is nothing */
/* who ended a conversation on f heard from t0 to t1; 0: nobody said */
const WhoOne *WHO_Find(const WhoList *l, uint32_t f, uint32_t t0, uint32_t t1);

/* ------------------------------------------------------------------------------------------- a position in a text */
#define POS_TEXT 26u
char *POS_Put(char *b, int32_t la, int32_t lo);              /* "POS 49.05830,-72.02920" (1/100000 degree) */
/* a position anywhere in a text: ours, "geo:49.0583,-72.0292", the UV-32's "@+049.05830,-072.02920", the DM-32's
 * "POS FN31PR 49.0583N 72.0292W", or "POS FN31PR" alone. Two numbers need three decimals or more each */
bool  POS_Find(const char *s, int32_t *la, int32_t *lo);

/* ------------------------------------------------------------------------------------------- the relay's rules
 * A text that carries the mark (txt.h) and hasn't been repeated twice yet is repeated once by this radio: after a random
 * 0.5-1.2 s, when the channel has been quiet for 0.3 s; the first receipt for it goes back the same way, sooner. At
 * most 6 sends a minute, and a minute of sending in ten at most. */
#define RLY_HOLD_MS   8000u     /* what can't go for this long is dropped */
#define RLY_SEEN_MS   120000u   /* a text is remembered (a text's tries end within a minute) */
#define RLY_PER_MIN   6u
#define RLY_AIR_MS    60000u    /* the store of sending time: full at the start, back at a tenth of the clock */
#define RLY_SEEN_N    8u
#define RLY_Q         2u
enum { RLY_WHY_NONE = 0, RLY_WHY_OLD /* no mark: an older radio's text */, RLY_WHY_HOPS /* repeated twice already */,
       RLY_WHY_BUSY /* never quiet, or too many at once */, RLY_WHY_LIMIT, RLY_WHY_REFUSED };
typedef struct {
	bool     on;
	uint8_t  id, num, hop;      /* hop: as it goes out from here */
	uint32_t due;
	char     text[TXT_MAX_CHARS + 1];
} RlyText;
typedef struct {
	RlyText  q[RLY_Q];
	struct { bool on, sent; uint8_t back, id, num; uint32_t t; } seen[RLY_SEEN_N];   /* back: times a receipt went back */
	/* the parts of a text being joined */
	bool     col;
	uint8_t  c_id, c_num, c_parts, c_got, c_hop;
	uint32_t c_t;
	char     c_text[TXT_MAX_CHARS + 1];
	/* the receipt to pass back */
	bool     rp_on;
	uint32_t rp_due;
	uint8_t  rp[TXT_LEN], rp_id, rp_num;   /* and whose text it is for */
	/* the limits */
	uint32_t at[RLY_PER_MIN];   /* when the last sends were (0: none) */
	uint32_t air, air_t;
	uint32_t rnd;
	uint8_t  out;               /* what RLY_Next gave: 0-1 a text of the queue, 2 the receipt, 0xFF nothing */
	uint8_t  why;               /* the last one left out: RLY_WHY_* */
	uint16_t texts, receipts, left;   /* for the page */
} Rly;
void RLY_Init(Rly *r, uint32_t seed, uint32_t now);           /* relaying starts (the counters too) */
void RLY_Forget(Rly *r);                                     /* the frequency changed: nothing waits any more */
void RLY_Heard(Rly *r, const uint8_t *wire, uint8_t my_id, uint32_t now);
/* what to send now (whitened packets), or false. quiet: the channel is quiet this long, ms */
bool RLY_Next(Rly *r, uint32_t quiet, uint32_t now, uint8_t pkt[2][TXT_LEN], uint8_t *n);
void RLY_Sent(Rly *r, bool went, uint32_t ms, uint32_t now);   /* it went out (keyed for ms), or was refused */

#endif
