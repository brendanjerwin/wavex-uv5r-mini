/* WaveX Mini / wavexradio.com: weather warnings, the part without hardware (host-tested, tests/host/wx_host.c): NOAA's
 * SAME headers out of the bits a modem gives, and what they say in plain words. Our own code, from the public
 * description (NWS Instruction 10-1712; 47 CFR 11.31).
 *
 * On the air: 520.83 bits a second, 16 bytes of AB, then "ZCZC-WXR-TOR-020177-020045+0045-3121940-KTOP/NWS-", each
 * byte lowest bit first; three times, a second apart; then 1050 Hz for about ten seconds, and the voice.
 *
 * The bits (WXS_Bit): a modem may give them the other way up, the two bytes of a word swapped, a byte's bits in the
 * other order, or not on a byte's edge: "ZCZC" is looked for in all of these at once (two wrong bits allowed), and the
 * way that fits is kept for the rest. If characters stop making sense, one bit earlier or later is tried (a slip).
 * Three copies: two that say the same are believed; else each bit as two of the three have it. */
#ifndef WAVEX_WXSAME_H
#define WAVEX_WXSAME_H

#include <stdbool.h>
#include <stdint.h>

#define WXS_MAX   252u                       /* a header: 31 places at most */
#define WXS_PLACES 6u                        /* places kept to show (all are counted) */

typedef struct {
	uint8_t  ev;                             /* the event: its place in the table, WXS_OTHER: not in it */
	char     code[4];                        /* its three letters */
	char     org[4];                         /* who: WXR the weather service, CIV, PEP, EAS */
	char     from[9];                        /* the station: "KTOP/NWS" */
	uint8_t  copies;                         /* how many of the three it was read from; 0: only the tone was heard */
	uint8_t  n;                              /* places */
	uint32_t place[WXS_PLACES];              /* PSSCCC: part, state, county */
	uint16_t minutes;                        /* valid that long after it was issued */
	uint16_t day;                            /* issued: the day of the year, 1-366, and the time, UTC */
	uint8_t  hh, mm;
	uint32_t ms;                             /* heard (the caller's) */
} WxAlert;
#define WXS_OTHER 0xFFu

enum { WXS_K_WARNING = 0, WXS_K_WATCH, WXS_K_STATEMENT, WXS_K_TEST };
uint8_t     WXS_Kind(const WxAlert *a);      /* a warning or an emergency sounds; a test doesn't */
void        WXS_Name(const WxAlert *a, char *b, int max);       /* "Tornado Warning"; "Unknown Warning" */
void        WXS_Place(uint32_t p, char *b, int max);            /* "Washington 033", "All of Kansas" */
bool        WXS_Parse(const char *t, WxAlert *a);               /* a whole header, every field checked */

/* ---- the bits */
typedef struct {
	uint32_t sr[4];                          /* the last 32 bits: as the words come; bytes swapped; bits turned; both */
	uint8_t  got;                            /* bits so far, up to 32 */
	uint8_t  on;                             /* a header is being read */
	uint8_t  way, inv;                       /* the way it comes: which of sr, upside down */
	uint8_t  bits, odd;                      /* bits of the next character; how little sense the last ones made */
	uint8_t  dashes;                         /* after the + */
	uint8_t  plus;
	uint16_t n;                              /* characters of this copy */
	uint8_t  copy;                           /* 0, 1, 2: which one */
	uint8_t  len[2];
	uint32_t last;                           /* when a copy ended, ms */
	char     t[2][WXS_MAX + 1];              /* the first two; the third is voted into the first as it comes */
	/* for the check page */
	uint16_t headers, slips, ends;
	char     tail[25];                       /* the last characters read */
} WxSame;
void WXS_Reset(WxSame *s);
/* a 16-bit word from the modem; true: a warning is ready in *a */
bool WXS_Word(WxSame *s, uint16_t w, uint32_t now, WxAlert *a);
bool WXS_Tick(WxSame *s, uint32_t now, WxAlert *a);             /* now and then: the copies that came, when no more do */
void WXS_Lost(WxSame *s, uint32_t now);                         /* the modem stopped: this copy ends here */

#endif
