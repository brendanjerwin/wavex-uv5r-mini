/* WaveX Mini / wavexradio.com: SCOPE's sweep plan, readings and waterfall colours (scope.h). Our own code. */
#include "wavex/scope.h"

static const uint32_t s_spans[] = { 10000u, 25000u, 50000u, 100000u, 200000u, 500000u, 1000000u };   /* 10 Hz */
#define NSPANS (sizeof s_spans / sizeof s_spans[0])

uint8_t  SCOPE_SpanCount(void) { return (uint8_t)NSPANS; }
uint32_t SCOPE_SpanAt(uint8_t i) { return s_spans[i < NSPANS ? i : NSPANS - 1u]; }

bool SCOPE_Tunable(uint32_t f)
{
	return (f >= 1800000u && f <= 66000000u) || (f >= 84000000u && f <= 130000000u);
}

void SCOPE_Plan(Scope *s, uint32_t center, uint32_t span)
{
	uint8_t *p = (uint8_t *)s;

	for (unsigned i = 0; i < sizeof *s; i++)
		p[i] = 0;
	if (span < s_spans[0])
		span = s_spans[0];
	s->span = span;
	s->step = span / SCOPE_COLS;
	s->center = center;
	s->start = center - s->step * (SCOPE_COLS / 2u);
	s->floor = 255u;
}

uint32_t SCOPE_FreqAt(const Scope *s, uint16_t col) { return s->start + s->step * col; }

static void sweep_end(Scope *s);

uint16_t SCOPE_Next(Scope *s)
{
	unsigned tries = 0;

	while (!SCOPE_Tunable(SCOPE_FreqAt(s, s->col)) && tries++ < SCOPE_COLS) {
		s->lvl[s->col] = 0;
		if (++s->col >= SCOPE_COLS) {
			s->col = 0;
			sweep_end(s);
		}
	}
	return s->col;
}

static void sweep_end(Scope *s)
{
	uint16_t hist[64] = { 0 };
	unsigned n = 0, k = 0, i;

	s->peak_lvl = 0;
	for (i = 0; i < SCOPE_COLS; i++) {
		uint8_t v = s->lvl[i];

		if (!v)
			continue;
		n++;
		hist[v >> 2]++;
		if (v > s->peak_lvl) {
			s->peak_lvl = v;
			s->peak_col = (uint8_t)i;
		}
		s->hold[i] = s->hold[i] > 2u ? (uint8_t)(s->hold[i] - 2u) : 0;   /* the hold falls ... */
		if (v > s->hold[i])
			s->hold[i] = v;                                              /* ... and the new peak holds */
	}
	/* the floor: a quarter of the columns are at or under it */
	for (i = 0; i < 64u && n; i++) {
		k += hist[i];
		if (k * 4u >= n) {
			s->floor = (uint8_t)(i << 2 | 2u);
			break;
		}
	}
	s->sweeps++;
}

bool SCOPE_Put(Scope *s, uint16_t raw)
{
	uint16_t v = raw / 2u;                 /* REG_67 is (dBm + 160) x 2 */

	s->lvl[s->col] = (uint8_t)(v < 1u ? 1u : v > 255u ? 255u : v);
	if (++s->col < SCOPE_COLS)
		return false;
	s->col = 0;
	sweep_end(s);
	return true;
}

/* black-navy at the floor, then blue, cyan, green, yellow, red as the level rises (dB over the floor) */
static uint16_t rgb(unsigned r, unsigned g, unsigned b)
{
	return (uint16_t)((r * 31u + 127u) / 255u << 11 | (g * 63u + 127u) / 255u << 5 | (b * 31u + 127u) / 255u);
}

uint16_t SCOPE_Heat(uint8_t lvl, uint8_t floor)
{
	static const uint8_t at[7] = { 0, 4, 9, 14, 20, 26, 32 };          /* dB over the floor */
	/* the floor a deep blue the radio's panel still shows (0.1.1: 0.1's { 4, 8, 24 } came out black on it) */
	static const uint8_t col[7][3] = {
		{ 18, 30, 72 }, { 12, 46, 150 }, { 10, 132, 255 }, { 64, 200, 224 }, { 48, 209, 88 }, { 255, 214, 10 }, { 255, 69, 58 }
	};
	unsigned d = lvl > floor ? (unsigned)(lvl - floor) : 0u;
	unsigned i;

	if (!lvl)
		return 0;
	for (i = 0; i < 6u && d >= at[i + 1]; i++)
		;
	if (i >= 6u)
		return rgb(col[6][0], col[6][1], col[6][2]);
	{
		unsigned span = at[i + 1] - at[i], f = d - at[i];
		unsigned r = (col[i][0] * (span - f) + col[i + 1][0] * f) / span;
		unsigned g = (col[i][1] * (span - f) + col[i + 1][1] * f) / span;
		unsigned b = (col[i][2] * (span - f) + col[i + 1][2] * f) / span;
		return rgb(r, g, b);
	}
}
