/* WaveX Mini / wavexradio.com: the battery's time left (blifel.h). Our own code. */
#include "wavex/blifel.h"

#define MA_RX     70u                 /* the receiver, the processor, the screen's chip */
#define MA_LIGHT  30u
#define MA_OPEN   80u                 /* the speaker */
#define MA_EXTRA  30u
#define MA_TXLO   700u
#define MA_TXHI   1400u
#define TAU       1800                /* the average's time, s */
#define FIRST_S   120u                /* "Working it out" this long */
#define SETTLE_S  45u
#define RISE_CV   9u                  /* this much over the lowest lately: something charges it (two steps of the reading) */
#define FALL_CV   6u                  /* and this much under the highest: no longer */
#define LEARN_PCT 8u

void BL_Init(Blife *b, uint8_t scale, uint8_t avg4)
{
	b->avg = (avg4 ? avg4 * 4u : MA_RX + MA_LIGHT) * 256u;
	b->scale = scale >= 40u && scale <= 250u ? scale : 100u;
	b->used = 0;
	b->secs = b->ref = b->peak = b->creep = 0;
	b->from = b->pct = 0xFF;
	b->settle = 0;
	b->charging = b->learned = false;
}

static void anchor(Blife *b)
{
	b->used = 0;
	b->from = 0xFF;
}

void BL_Second(Blife *b, uint16_t cv, uint8_t pct, uint8_t doing)
{
	uint32_t ma = doing & BLU_TXHI ? MA_TXHI : doing & BLU_TXLO ? MA_TXLO : MA_RX + (doing & BLU_OPEN ? MA_OPEN : 0);

	if (doing & BLU_LIGHT)
		ma += MA_LIGHT;
	if (doing & BLU_EXTRA)
		ma += MA_EXTRA;
	b->avg = (uint32_t)((int32_t)b->avg + ((int32_t)(ma * 256u) - (int32_t)b->avg) / TAU);
	b->used += ma;
	if (b->secs < 0xFFFFu)
		b->secs++;
	if (doing & (BLU_TXHI | BLU_TXLO)) {
		b->settle = SETTLE_S;         /* the voltage sags, and climbs back after: neither means anything */
		return;
	}
	if (b->settle) {
		b->settle--;
		return;
	}
	if (cv < 400u || pct == 0xFF)      /* no reading */
		return;
	/* the charger */
	if (b->secs < 20u)                 /* the reading settles after power-on */
		b->ref = cv;
	if (!b->charging) {
		if (!b->ref || cv < b->ref) {
			b->ref = cv;
			b->creep = 0;
		} else if (cv >= b->ref + RISE_CV) {
			b->charging = true;
			b->peak = cv;
			anchor(b);
		} else if (cv > b->ref && ++b->creep >= 600u) {   /* a warmer or rested battery rises a little too */
			b->ref++;
			b->creep = 0;
		}
	} else if (cv > b->peak)
		b->peak = cv;
	else if (cv + FALL_CV <= b->peak) {
		b->charging = false;
		b->ref = cv;
		b->secs = 0;                   /* the voltage falls back for a while: work it out again */
		b->creep = 0;
		anchor(b);
	}
	b->pct = pct;
	if (b->charging || b->secs < FIRST_S)
		return;
	/* what the guess says was used against how far the percentage fell */
	if (pct >= 100u)                   /* full reads 100 for a while: it says nothing about how much went */
		anchor(b);
	else if (b->from == 0xFF) {
		b->from = pct;
		b->used = 0;
	} else if (pct + LEARN_PCT <= b->from) {
		uint32_t guess = b->used / 360u;                                       /* 0.1 mAh */
		uint32_t real = (uint32_t)(b->from - pct) * BL_CAP / 10u;
		if (guess >= 50u) {
			uint32_t s = real * 100u / guess;
			int v;
			s = s < 40u ? 40u : s > 250u ? 250u : s;
			v = (int)b->scale + ((int)s - (int)b->scale) / 3;
			b->scale = (uint8_t)v;
			b->learned = true;
		}
		b->from = pct;
		b->used = 0;
	} else if (pct > b->from + 3u)
		anchor(b);
}

uint16_t BL_Minutes(const Blife *b)
{
	uint32_t ma = b->avg / 256u * b->scale / 100u, m;

	if (b->charging || b->pct == 0xFF || b->secs < FIRST_S)
		return BL_UNKNOWN;
	if (!ma)
		ma = 1;
	m = (uint32_t)b->pct * BL_CAP * 60u / 100u / ma;
	return (uint16_t)(m > 5999u ? 5999u : m);
}

uint8_t BL_Avg4(const Blife *b)
{
	uint32_t v = b->avg / 1024u;
	return (uint8_t)(v < 1u ? 1u : v > 255u ? 255u : v);
}

uint8_t BL_Health(uint8_t sag)
{
	return sag == 0 ? BLH_NONE : sag <= 45u ? BLH_GOOD : sag <= 75u ? BLH_WORN : BLH_WEAK;
}

static char *put(char *b, const char *s)
{
	while (*s)
		*b++ = *s++;
	*b = 0;
	return b;
}

void BL_Text(char *b, uint16_t m, bool charging)
{
	unsigned v;

	if (charging) {
		put(b, "Charging");
		return;
	}
	if (m == BL_UNKNOWN) {
		put(b, "Working it out");
		return;
	}
	if (m < 10u) {
		put(b, "A few minutes left");
		return;
	}
	b = put(b, "About ");
	v = m >= 90u ? (m + 30u) / 60u : (m + 2u) / 5u * 5u;
	if (v >= 10u)
		*b++ = (char)('0' + v / 10u % 10u);
	*b++ = (char)('0' + v % 10u);
	put(b, m >= 90u ? " h left" : " min left");
}
