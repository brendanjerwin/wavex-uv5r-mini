/* WaveX Mini / wavexradio.com: COUNTER, a nearby radio's frequency read with the radio chip's frequency counter, then
 * its CTCSS / DCS with the chip's tone scan, as the stock radio's "frequency search" and Open UV-5R Mini's FREQ COPY do
 * (receive only). This part decides: when the readings agree, when to try the other front end, when the tone is
 * settled, the channel grid; counter.c drives the chip and draws. Our own code; no hardware here (host-tested). */
#ifndef WAVEX_FCOUNT_H
#define WAVEX_FCOUNT_H

#include <stdbool.h>
#include <stdint.h>
#include "wavex/rptfind.h"            /* the tone vote, TONE SCAN's */

enum { FC_LOOK = 0, FC_TONE, FC_DONE };
enum { FCR_STAY = 0, FCR_SWAP, FCR_FOUND, FCR_DONE };
#define FC_HITS     3u                /* readings in a row ... */
#define FC_NEAR     100u              /* ... within 1 kHz of each other (10 Hz units) */
#define FC_SWAP_MS  1500u             /* nothing agreed this long on one front end: the other one */
#define FC_TONE_MS  6000u             /* the tone looked for at most this long */

typedef struct {
	uint8_t  state, hits;
	bool     uhf;                     /* the front end counted through: VHF (below 300 MHz) or UHF */
	uint32_t last;                    /* the reading before (10 Hz) */
	uint32_t raw;                     /* the last good reading, as the chip gave it */
	uint32_t f;                       /* what was found, on the channel grid (10 Hz) */
	uint32_t t_band, t_tone;          /* when this front end, the tone search began (ms) */
	uint16_t tone;                    /* radio/tones.h encoding; 0: none (yet) */
	uint16_t reads;                   /* readings so far */
	ToneVote vote;
} FCount;

void     FC_Start(FCount *c, uint32_t now);
uint32_t FC_Front(const FCount *c);                          /* where to tune while counting: the front end's band */
uint8_t  FC_Reading(FCount *c, uint32_t f10, uint32_t now);  /* a reading (0: none ready): FCR_STAY, _SWAP or _FOUND */
uint8_t  FC_Tone(FCount *c, uint16_t tone, uint32_t now);    /* a tone-scan reading (0: none): FCR_STAY or FCR_DONE */
uint32_t FC_Snap(uint32_t f10);                              /* the nearest point of the 2.5 or 6.25 kHz grid */
#define FC_CANDS    4u                /* (0.2.3) places a count is checked at: itself, 17/16 of it, the two sides' own */
unsigned FC_Cands(const FCount *c, uint32_t a, uint32_t b, uint32_t f[FC_CANDS]);
bool     FC_Pick(FCount *c, const uint32_t f[], const uint16_t rssi[], unsigned n);   /* rssi in 0.5 dB; true: settled */
bool     FC_Valid(uint32_t f10);                             /* the chip receives there: 18-660 or 840-1300 MHz */

#endif
