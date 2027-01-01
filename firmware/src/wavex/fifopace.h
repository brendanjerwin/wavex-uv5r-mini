/* WaveX Mini / wavexradio.com: when to read the radio chip's receive FIFO, and how much (1.0.6). Our own code; no hardware
 * here (host-tested: tests/host/fifopace_host.c).
 *
 * The FIFO is a ring of 8 words, and the chip flags every 4th word. Up to 1.0.5 each flag seen was answered by reading 4
 * words. When the radio was busy for more than 4 words' time (26.7 ms at 2400 samples a second: a screen drawn), two flags
 * became one and the reader stayed 4 words behind for the rest of the window, up to 6.8 s: at the ring's edge, one word in
 * four was written over before it was read, and no packet came through. The words come at a fixed rate, so the clock says how
 * many there are: the flags only set the clock (the earliest one seen counts: a flag is never seen before it happens). */
#ifndef WAVEX_FIFOPACE_H
#define WAVEX_FIFOPACE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	uint32_t t0;       /* when the fourth word was there */
	uint32_t last;     /* when this was asked last, since t0 */
	uint32_t per;      /* one word's time, in the clock's counts */
	uint16_t n;        /* words read so far */
	uint16_t late;     /* times more than the ring holds was waiting: words lost */
} FifoPace;

/* now: the clock; flag: the chip's "four more words" flag came up since the last call. Gives the words to read now */
static inline unsigned FP_Due(FifoPace *p, uint32_t now, bool flag)
{
	uint32_t el, four = p->per * 4u, next, due, k;

	if (!p->n) {
		if (!flag)
			return 0;
		p->t0 = now;
		p->last = 0;
		p->n = 4;
		return 4;
	}
	el = now - p->t0;
	next = (p->last / four + 1u) * four;                /* the next flag, as reckoned */
	if (flag && el < next && next - el < four / 2u) {   /* sooner than that: the clock was set late */
		p->t0 -= next - el;
		el = next;
	}
	p->last = el;
	due = 4u + (el - (el ? p->per / 8u : 0u)) / p->per; /* a word only just there, or not quite: next time */
	if (flag && !(el % four))
		due = 4u + el / p->per;
	if (el < p->per / 8u || due <= p->n)
		return 0;
	k = due - p->n;
	p->n = (uint16_t)due;
	if (k > 8u) {
		p->late++;
		k = k % 8u + 8u;                                /* whole rings: the place in the ring is the same without them */
	}
	return k;
}

#endif
