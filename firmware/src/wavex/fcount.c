/* WaveX Mini / wavexradio.com: COUNTER's decisions (fcount.h). Our own code. */
#include "wavex/fcount.h"

bool FC_Valid(uint32_t f) { return (f >= 1800000u && f <= 66000000u) || (f >= 84000000u && f <= 130000000u); }

uint32_t FC_Snap(uint32_t f)
{
	uint32_t a = (f + 125u) / 250u * 250u;          /* the nearest 2.5 kHz */
	uint32_t b = (f + 312u) / 625u * 625u;          /* the nearest 6.25 kHz */
	uint32_t da = a > f ? a - f : f - a, db = b > f ? b - f : f - b;
	return db < da ? b : a;
}

void FC_Start(FCount *c, uint32_t now)
{
	c->state = FC_LOOK;
	c->hits = 0;
	c->uhf = false;
	c->last = c->raw = c->f = 0;
	c->t_band = now;
	c->t_tone = 0;
	c->tone = 0;
	c->reads = 0;
	TV_Reset(&c->vote);
}

uint32_t FC_Front(const FCount *c) { return c->uhf ? 44600000u : 14600000u; }

uint8_t FC_Reading(FCount *c, uint32_t f, uint32_t now)
{
	if (c->state != FC_LOOK)
		return FCR_STAY;
	if (f) {
		c->reads++;
		if (!FC_Valid(f))
			c->hits = 0;                             /* noise, or nothing near: no reading at all */
		else {
			uint32_t d = f > c->last ? f - c->last : c->last - f;
			c->hits = (uint8_t)(c->hits && d <= FC_NEAR ? c->hits + 1u : 1u);
			c->last = c->raw = f;
			if (c->hits >= FC_HITS) {
				c->f = FC_Snap(f);
				c->state = FC_TONE;
				c->t_tone = now;
				TV_Reset(&c->vote);
				return FCR_FOUND;
			}
			if (c->hits >= 2u)
				c->t_band = now;                     /* two agree: something there, stay on this front end */
		}
	}
	if (now - c->t_band >= FC_SWAP_MS) {
		c->uhf = !c->uhf;
		c->t_band = now;
		c->hits = 0;
		return FCR_SWAP;
	}
	return FCR_STAY;
}

uint8_t FC_Tone(FCount *c, uint16_t tone, uint32_t now)
{
	if (c->state != FC_TONE)
		return FCR_STAY;
	if (tone) {
		uint16_t t = TV_Add(&c->vote, tone);
		if (t) {
			c->tone = t;
			c->state = FC_DONE;
			return FCR_DONE;
		}
	}
	if (now - c->t_tone >= FC_TONE_MS) {
		c->tone = TV_Best(&c->vote);               /* read once only, or nothing: what there is */
		c->state = FC_DONE;
		return FCR_DONE;
	}
	return FCR_STAY;
}

/* (0.2.3) where the signal may be if the count is wrong; f[0] is the count itself */
unsigned FC_Cands(const FCount *c, uint32_t a, uint32_t b, uint32_t f[FC_CANDS])
{
	uint32_t w[3] = { FC_Snap(c->raw + (c->raw + 8u) / 16u), a, b };
	unsigned n = 1;

	f[0] = c->f;
	for (unsigned i = 0; i < 3u; i++) {
		bool ok = FC_Valid(w[i]);
		for (unsigned k = 0; ok && k < n; k++) {
			uint32_t d = w[i] > f[k] ? w[i] - f[k] : f[k] - w[i];
			ok = d > 2500u;                          /* within 25 kHz of one already there: the same signal */
		}
		if (ok)
			f[n++] = w[i];
	}
	return n;
}

/* another place counts only when it is 10 dB stronger than what was counted; the strongest of them */
bool FC_Pick(FCount *c, const uint32_t f[], const uint16_t rssi[], unsigned n)
{
	unsigned best = 0;

	for (unsigned i = 1; i < n; i++)
		if (rssi[i] > rssi[best])
			best = i;
	if (best && rssi[best] >= rssi[0] + 20u) {
		c->f = f[best];
		return true;
	}
	for (unsigned i = 1; i < n; i++)
		if (rssi[0] < rssi[i] + 20u)
			return false;                        /* no clear answer (all in the noise): look with more gain */
	return true;
}
