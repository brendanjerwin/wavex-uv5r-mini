/* WaveX Mini / wavexradio.com: CAN'T TALK?, the comparison. What the other radio sends (its frequency and tone, read by
 * counter.c's technique) against what this radio is set to: which rows are the same, one plain verdict, and the VFO that
 * would match. Our own code; no hardware here (tests/host/core_host.c). */
#ifndef WAVEX_MATCHL_H
#define WAVEX_MATCHL_H

#include <stdbool.h>
#include <stdint.h>

#define MT_NEAR 200u                  /* 2 kHz (10 Hz units): two radios' crystals apart, still the same channel */

typedef struct {
	uint32_t rx, tx;                  /* 10 Hz; tx 0: receive only */
	uint16_t rx_tone, tx_tone;        /* radio/tones.h; 0 none */
} MatchUs;

/* where they send, seen from our settings */
enum { MF_SAME = 0,                   /* our one frequency */
       MF_INPUT,                      /* the repeater's input, where we send too */
       MF_OUTPUT,                     /* the repeater's output, where we listen: they talk direct */
       MF_OFFSET,                     /* the input of the repeater we listen to; our offset isn't it (or there is none) */
       MF_DIFF };
enum { MV_SAME = 0, MV_SAME_RPT, MV_FREQ, MV_INPUT, MV_OFFSET, MV_DIRECT, MV_NOTONE, MV_TONE, MV_TXTONE, MV_RPT_TONE, MV_COUNT };

typedef struct {
	uint8_t  freq, verdict;           /* MF_*, MV_* */
	bool     tone_ok, shift_ok;
	uint16_t our_tone;                /* the tone of ours that was compared (the one that stops the talk) */
	/* the VFO that matches them (when verdict isn't MV_SAME*) */
	uint32_t fix_rx, fix_ofs;
	int8_t   fix_shift;
	uint16_t fix_rx_tone, fix_tx_tone;
} MatchRes;

bool        MT_ToneSame(uint16_t a, uint16_t b);     /* the same tone on the air: D023N is D047I too */
void        MT_Compare(const MatchUs *us, uint32_t f, uint16_t tone, MatchRes *r);
const char *MT_Verdict(uint8_t v);                   /* the plain line; and the second one under it */
const char *MT_Why(uint8_t v);

#endif
