/* WaveX Mini / wavexradio.com: SSTV, Robot 36 (sstv.h). Our own code. */
#include "wavex/sstv.h"

#define VIS_R36 0x88u                        /* the mode's number, 8, seven bits, and its even parity on top */

uint16_t SSTV_VisTone(uint32_t t)
{
	unsigned bit;

	if (t < SSTV_MS(3000))
		return SSTV_WORD(1900);
	if (t < SSTV_MS(3100))
		return SSTV_WORD(1200);
	if (t < SSTV_MS(6100))
		return SSTV_WORD(1900);
	bit = (t - SSTV_MS(6100)) / SSTV_MS(300);        /* 0 start, 1-7 the number (lowest first), 8 parity, 9 stop */
	if (bit == 0 || bit >= 9u)
		return SSTV_WORD(1200);
	return VIS_R36 >> (bit - 1u) & 1u ? SSTV_WORD(1100) : SSTV_WORD(1300);
}

uint16_t SSTV_LineTone(unsigned n, uint32_t t, const uint8_t *y, const uint8_t *c)
{
	if (t < SSTV_MS(90))
		return SSTV_WORD(1200);
	if (t < SSTV_MS(120))
		return SSTV_WORD(1500);
	if (t < SSTV_MS(1000)) {                 /* 33000 ticks, 320 pixels: x 320 / 33000 = 10168 / 2^20 */
		uint32_t x = ((t - SSTV_MS(120)) * 10168u) >> 20;
		return SSTV_Pixel(y[x > 319u ? 319u : x]);
	}
	if (t < SSTV_MS(1045))
		return n & 1u ? SSTV_WORD(2300) : SSTV_WORD(1500);
	if (t < SSTV_MS(1060))
		return SSTV_WORD(1900);
	{                                        /* 16500 ticks, 160 pixels: the same step */
		uint32_t x = ((t - SSTV_MS(1060)) * 10168u) >> 20;
		return SSTV_Pixel(c[x > 159u ? 159u : x]);
	}
}

static unsigned lim(int v) { return v < 0 ? 0 : v > 255 ? 255u : (unsigned)v; }

uint16_t SSTV_Rgb(int y, int ry, int by)
{
	int k = (y - 16) * 298 + 128;
	unsigned r, g, b;

	ry -= 128;
	by -= 128;
	r = lim((k + 409 * ry) >> 8);
	g = lim((k - 208 * ry - 100 * by) >> 8);
	b = lim((k + 516 * by) >> 8);
	return (uint16_t)((r & 0xF8u) << 8 | (g & 0xFCu) << 3 | b >> 3);
}
