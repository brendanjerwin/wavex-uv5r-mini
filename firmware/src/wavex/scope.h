/* WaveX Mini / wavexradio.com: SCOPE, the band around a frequency as bars and a waterfall (receive only). This part
 * plans the sweep and keeps the readings; apps2.c hops the receiver and draws. Our own code; no hardware here. */
#ifndef WAVEX_SCOPE_H
#define WAVEX_SCOPE_H

#include <stdbool.h>
#include <stdint.h>

#define SCOPE_COLS 120u

typedef struct {
	uint32_t center, span;          /* 10 Hz */
	uint32_t start, step;           /* column 0's frequency, the step between columns */
	uint8_t  lvl[SCOPE_COLS];       /* the newest reading of each column, dBm + 160 (0: can't be heard) */
	uint8_t  hold[SCOPE_COLS];      /* peak hold, falling 2 dB a sweep */
	uint16_t col;                   /* the column measured next */
	uint16_t sweeps;
	uint8_t  floor;                 /* the noise floor of the last sweep (dBm + 160) */
	uint8_t  peak_col, peak_lvl;    /* the strongest column of the last sweep */
} Scope;

uint8_t  SCOPE_SpanCount(void);
uint32_t SCOPE_SpanAt(uint8_t i);                   /* 10 Hz: 100 kHz .. 10 MHz */
void     SCOPE_Plan(Scope *s, uint32_t center, uint32_t span);
bool     SCOPE_Tunable(uint32_t f);                 /* the chip receives it: 18-660 and 840-1300 MHz */
uint32_t SCOPE_FreqAt(const Scope *s, uint16_t col);
uint16_t SCOPE_Next(Scope *s);                      /* the column to measure now (untunable ones are skipped) */
bool     SCOPE_Put(Scope *s, uint16_t rssi_raw);    /* the reading for SCOPE_Next's column; true: a sweep ended */
uint16_t SCOPE_Heat(uint8_t lvl, uint8_t floor);    /* the waterfall's colour for a level (RGB565) */

#endif
