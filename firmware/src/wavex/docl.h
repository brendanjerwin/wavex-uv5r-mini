/* WaveX Mini / wavexradio.com: DOCTOR's rules: what about the radio as it is set now can stop a talk, the worst first, in
 * plain words. Our own code; no hardware here (tests/host/core_host.c). */
#ifndef WAVEX_DOCL_H
#define WAVEX_DOCL_H

#include <stdbool.h>
#include <stdint.h>

/* the findings, the worst first: DOC_Run gives them in this order */
enum {
	DC_NOMEM = 0, DC_NOCAL, DC_BATT_EMPTY, DC_NORANGE, DC_LISTEN, DC_NOTX, DC_RXONLY,   /* nothing sends or works */
	DC_VOL0, DC_SQ_HIGH, DC_LOCK, DC_SCAN, DC_REVERSE, DC_TALKAROUND, DC_RXTONE, DC_BCL, DC_BCL_CH, DC_PTTB,       /* it may seem dead */
	DC_NOOFFSET, DC_RPT_NOTONE, DC_BATT_LOW, DC_LOWPOWER, DC_SQ0, DC_MONITOR,
	DC_DUAL, DC_NOCALL, DC_RECEIPTS, DC_DRAIN, DC_BT,                                                           /* good to know */
	DC_COUNT
};

typedef struct {
	bool     mem, calib;              /* the memory chip answers; it holds the calibration */
	bool     range_set;               /* a TX range was chosen */
	bool     listen;                  /* it is Listen only */
	bool     tx_ok;                   /* the gate would let PTT send on the shown side now (WR_TxRefusal: none) */
	bool     rx_only;                 /* the channel, or a preset, only receives */
	bool     batt_empty;
	uint8_t  batt;                    /* percent; 0xFF not read yet */
	uint8_t  volume, squelch;
	bool     lock, scan, reverse, talkaround, bcl, bcl_ch, monitor, pttb_fn, dual, low_power, receipts, call, light_always, bt;
	uint32_t rx, tx;                  /* 10 Hz, as set (before Reverse and Talkaround); tx 0: none */
	uint16_t rx_tone, tx_tone;
} DocIn;

uint8_t DOC_Run(const DocIn *in, uint8_t *out);        /* out: DC_COUNT long; returns how many */

typedef struct { const char *title, *why, *fix; uint8_t level; } DocText;   /* fix: what MENU does; 0: nothing. level 2 red 1 orange 0 blue */
extern const DocText DOC_TEXT[DC_COUNT];

#endif
