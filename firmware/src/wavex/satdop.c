/* WaveX Mini / wavexradio.com: SAT's Doppler shift (satdop.h). Our own code; integers only. */
#include "wavex/satdop.h"

static uint32_t isqrt(uint32_t x)
{
	uint32_t r = 0, b = 1u << 30;
	while (b > x)
		b >>= 2;
	while (b) {
		if (x >= r + b) {
			x -= r + b;
			r = (r >> 1) + b;
		} else
			r >>= 1;
		b >>= 2;
	}
	return r;
}

/* the range rate (m/s, + closing) t10 tenths of a second after the rise of a pass len10 tenths long: a straight
 * flyby at the distance that gives a pass that long (an overhead one lasts 2 L), at v when far off */
int32_t SAT_RangeRate(uint16_t v, uint16_t L, uint32_t len10, int32_t t10)
{
	int32_t T = (int32_t)(len10 / 2u), L10 = (int32_t)L * 10, Tc = T, d = T - t10;
	uint32_t tau2, r;

	if (Tc > L10 * 97 / 100)
		Tc = L10 * 97 / 100;                   /* longer than an overhead pass: as one */
	if (d > 20000)
		d = 20000;
	if (d < -20000)
		d = -20000;
	tau2 = (uint32_t)(L10 * L10 - Tc * Tc);
	r = isqrt(tau2 + (uint32_t)(d * d));
	return r ? (int32_t)v * d / (int32_t)r : 0;
}

/* what is heard (10 Hz) of f10 sent from something closing at rr m/s: f (1 + rr / c) */
uint32_t SAT_Heard(uint32_t f10, int32_t rr)
{
	uint32_t fk = f10 / 100u, a = (uint32_t)(rr < 0 ? -rr : rr), d;

	if (fk > 580000u)
		fk = 580000u;                          /* (kHz x m/s stays in 32 bits: these are all under 440 MHz) */
	if (a > 7400u)
		a = 7400u;
	d = (fk * a + 1498962u) / 2997925u;        /* 10 Hz: kHz x m/s / (c / 100) */
	return rr >= 0 ? f10 + d : f10 - d;
}

/* what to send (10 Hz) to be heard on f10 by something closing at rr m/s */
uint32_t SAT_ToSend(uint32_t f10, int32_t rr) { return SAT_Heard(f10, -rr); }
