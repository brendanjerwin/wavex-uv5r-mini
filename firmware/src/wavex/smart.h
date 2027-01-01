/* WaveX Mini / wavexradio.com: SMART SCAN: the channels where somebody talks are looked at again between the others. Our own
 * code; no hardware here (tests/host/core_host.c).
 *
 * The scan goes round as always (the plain round). Between two plain steps there may be one look at a channel known to be
 * busy. Two rules keep the round moving: at most one such look after each plain step, and never more time on them than
 * twice what the plain steps of this round have taken. So a round takes at most about three times as long, plus the talk
 * being listened to. The activity fades by an eighth a minute. */
#ifndef WAVEX_SMART_H
#define WAVEX_SMART_H

#include <stdbool.h>
#include <stdint.h>

#define SM_N 32u
typedef struct { uint16_t key; uint8_t score, age; } SmartEnt;     /* score 0: free; age: looks since it was last looked at */
typedef struct {
	uint32_t sig;                     /* what is being scanned: another list starts afresh */
	uint32_t plain_ms, hot_ms;        /* this round's */
	uint32_t fade_ms;
	bool     was_hot;                 /* the last look was one of the extra ones */
	SmartEnt e[SM_N];
} Smart;

void    SM_Start(Smart *s, uint32_t sig, uint32_t now);
bool    SM_Hot(Smart *s, uint16_t *key);                  /* before a step: true: look at *key again; false: the plain step */
void    SM_Looked(Smart *s, uint16_t key, uint32_t ms);   /* that look is over; how long it took */
void    SM_Heard(Smart *s, uint16_t key, uint8_t more);   /* somebody talks there (the squelch opened) */
void    SM_Skip(Smart *s, uint16_t key);                  /* the user skipped it */
void    SM_Round(Smart *s);                               /* the plain round begins again */
void    SM_Fade(Smart *s, uint32_t now);
uint8_t SM_Busy(const Smart *s);                          /* how many busy ones it knows */

#endif
