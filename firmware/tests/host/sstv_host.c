/* SSTV: the tones sstv.c gives, made into sound as the radio makes them (asked for again and again at uneven moments, a
 * register write apart, with slow moments in between), and read by a small Robot 36 decoder of the test's own: the VIS
 * number and its parity, the sync's place in every line, the whole time, the colours. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "wavex/sstv.h"

#define FS 48000
static uint8_t Y[240][320], C[240][160], RGB[240][320][3];
static float *au, *fr;
static int bad;
#define CHECK(c, ...) do { if (!(c)) { if (bad++ < 10) printf("  FAIL " __VA_ARGS__); if (bad <= 10) printf("\n"); } } while (0)

static void picture(void)
{
	for (int y = 0; y < 240; y++)
		for (int x = 0; x < 320; x++) {
			uint8_t *p = RGB[y][x];
			int bar = x / 40;
			if (y < 120) {
				p[0] = bar & 1 ? 230 : 25; p[1] = bar & 2 ? 230 : 25; p[2] = bar & 4 ? 230 : 25;
			} else {
				p[0] = (uint8_t)(x * 255 / 319); p[1] = (uint8_t)((y - 120) * 2); p[2] = (uint8_t)(128 + 100 * sin(x / 30.0));
			}
		}
	for (int y = 0; y < 240; y++) {
		for (int x = 0; x < 320; x++)
			Y[y][x] = SSTV_Y(RGB[y][x][0], RGB[y][x][1], RGB[y][x][2]);
		for (int x = 0; x < 160; x++) {
			int v[3];
			for (int k = 0; k < 3; k++)
				v[k] = (RGB[y & ~1][2 * x][k] + RGB[y & ~1][2 * x + 1][k] + RGB[y | 1][2 * x][k] + RGB[y | 1][2 * x + 1][k]) / 4;
			C[y][x] = y & 1 ? SSTV_BY(v[0], v[1], v[2]) : SSTV_RY(v[0], v[1], v[2]);
		}
	}
}

/* the mean tone from second a to b */
static double hz(double a, double b)
{
	double s = 0;
	int i = (int)(a * FS), n = 0;
	for (; i < (int)(b * FS); i++, n++)
		s += fr[i];
	return n ? s / n : 0;
}

static double val(double f) { double v = (f - 1500) * 255 / 800; return v < 0 ? 0 : v > 255 ? 255 : v; }

int main(int argc, char **argv)
{
	double total = SSTV_TOTAL / (double)SSTV_TPS, lead = 0.1, ph = 0, now = 0, f = 1900, t0, e2 = 0, off = 0;
	int n = (int)((total + 0.4) * FS), vis = 0, ones = 0;
	unsigned writes = 0, looks = 0;
	uint16_t w = SSTV_WORD(1900);

	picture();
	srand(7);
	au = calloc((size_t)n, sizeof *au);
	fr = calloc((size_t)n, sizeof *fr);
	/* the radio: looks at the clock every 100-170 us (a write of the register and the loop), now and then 1-3 ms late */
	for (int i = 0; i < n; i++) {
		double t = i / (double)FS;
		if (t >= now) {
			double k = (t - lead) * SSTV_TPS;
			uint16_t v = w;
			if (k >= SSTV_TOTAL || k < 0)
				v = SSTV_WORD(1900);
			else if (k < SSTV_VIS)
				v = SSTV_VisTone((uint32_t)k);
			else {
				uint32_t p = (uint32_t)k - SSTV_VIS;
				v = SSTV_LineTone(p / SSTV_LINE, p % SSTV_LINE, Y[p / SSTV_LINE], C[p / SSTV_LINE]);
				looks++;
				writes += v != w;
			}
			w = v;
			f = w / 10.32444;
			now = t + 1e-6 * (100 + rand() % 70) + (rand() % 4000 == 0 ? 0.002 : 0);
		}
		ph += 2 * M_PI * f / FS;
		au[i] = (float)(sin(ph) + 0.02 * (rand() / (double)RAND_MAX - 0.5));
	}
	if (argc > 1) {                          /* the sound, for other programs: 48 kHz floats */
		FILE *o = fopen(argv[1], "wb");
		if (o) { fwrite(au, sizeof *au, (size_t)n, o); fclose(o); }
	}
	/* the decoder: mixed down by 1900 Hz, a low pass, the phase's speed */
	{
		enum { T = 41 };
		double h[T], sum = 0, li = 0, lq = 0;
		double *I = calloc((size_t)n, 8), *Q = calloc((size_t)n, 8);
		for (int k = 0; k < T; k++) {
			double x = k - T / 2, s = x == 0 ? 1 : sin(2 * M_PI * 1150 / FS * x) / (2 * M_PI * 1150 / FS * x);
			h[k] = s * (0.54 + 0.46 * cos(M_PI * x / (T / 2)));
			sum += h[k];
		}
		for (int i = 0; i < n; i++) {
			I[i] = au[i] * cos(2 * M_PI * 1900 * (double)i / FS);
			Q[i] = -au[i] * sin(2 * M_PI * 1900 * (double)i / FS);
		}
		for (int i = T / 2; i < n - T / 2; i++) {
			double a = 0, b = 0;
			for (int k = 0; k < T; k++) {
				a += I[i + k - T / 2] * h[k] / sum;
				b += Q[i + k - T / 2] * h[k] / sum;
			}
			fr[i] = (float)(1900 + atan2(b * li - a * lq, a * li + b * lq) * FS / (2 * M_PI));
			li = a;
			lq = b;
		}
		free(I);
		free(Q);
	}
	/* the header: 300 ms of 1900, a break, 300 ms, then the start bit: found by the tone alone */
	{
		int i = FS / 4, brk = 0;
		for (; i < 2 * FS; i++) {
			double at = i / (double)FS;
			if (fr[i] < 1550 && fabs(hz(at - 0.2, at - 0.005) - 1900) < 40 && hz(at + 0.002, at + 0.008) < 1260) {
				if (brk)
					break;
				brk = 1;
				i += FS / 4;
			}
		}
		CHECK(brk && i < 2 * FS, "no leader, break, leader and start bit");
		t0 = i / (double)FS;
		CHECK(fabs(t0 - (lead + 0.610)) < 0.002, "the start bit at %.4f s", t0);
	}
	for (int k = 1; k <= 8; k++) {
		double v = hz(t0 + 0.030 * k + 0.008, t0 + 0.030 * k + 0.022);
		CHECK(fabs(v - 1200) > 80 && fabs(fabs(v - 1200) - 100) < 20, "VIS bit %d is %.0f Hz", k, v);
		if (v < 1200) {
			ones++;
			if (k < 8)
				vis |= 1 << (k - 1);
		}
	}
	CHECK(vis == 8 && !(ones & 1), "VIS %d, %d ones", vis, ones);
	t0 += 0.300;                             /* the picture */
	{
		static uint8_t oy[240][320], oc[240][160];
		int worst = 0, which = 0;
		double ey = 0;
		for (int l = 0; l < 240; l++) {
			/* this line's own sync, searched for around its place: the lines must not drift */
			double s = t0 + l * 0.150, best = 1e9;
			int at = 0;
			for (int d = -40; d <= 40; d++) {
				double v = fabs(hz(s + d / 8000.0 + 0.001, s + d / 8000.0 + 0.008) - 1200) + abs(d) * 0.01;
				if (v < best)
					best = v, at = d;
			}
			CHECK(best < 20, "line %d: sync %.0f Hz off", l, best);
			if (abs(at) > worst)
				worst = abs(at);
			which += fabs(hz(s + 0.1010, s + 0.1040) - (l & 1 ? 2300 : 1500)) >= 30;   /* (a slow moment may fall here) */
			for (int x = 0; x < 320; x++)
				oy[l][x] = (uint8_t)val(hz(s + 0.012 + x * 0.088 / 320, s + 0.012 + (x + 1) * 0.088 / 320));
			for (int x = 0; x < 160; x++)
				oc[l][x] = (uint8_t)val(hz(s + 0.106 + x * 0.044 / 160, s + 0.106 + (x + 1) * 0.044 / 160));
		}
		CHECK(which <= 3, "%d lines don't say which colour comes", which);
		CHECK(worst <= 8, "a line's sync %.2f ms from its place", worst / 8.0);
		for (int y = 0; y < 240; y++)
			for (int x = 0; x < 320; x++) {
				uint16_t p = SSTV_Rgb(oy[y][x], oc[y & ~1][x / 2], oc[y | 1][x / 2]);
				int q[3] = { (p >> 11) * 255 / 31, (p >> 5 & 63) * 255 / 63, (p & 31) * 255 / 31 };
				for (int k = 0; k < 3; k++)
					e2 += (q[k] - RGB[y][x][k]) * (q[k] - RGB[y][x][k]);
				ey += abs(oy[y][x] - Y[y][x]);
			}
		off = ey / 76800;
		e2 = sqrt(e2 / (3 * 76800));
		if (argc > 2) {
			FILE *o = fopen(argv[2], "wb");
			if (o) {
				fprintf(o, "P6 320 240 255\n");
				for (int y = 0; y < 240; y++)
					for (int x = 0; x < 320; x++) {
						uint16_t p = SSTV_Rgb(oy[y][x], oc[y & ~1][x / 2], oc[y | 1][x / 2]);
						fputc((p >> 11) * 255 / 31, o); fputc((p >> 5 & 63) * 255 / 63, o); fputc((p & 31) * 255 / 31, o);
					}
				fclose(o);
			}
		}
	}
	CHECK(off < 6, "brightness %.1f off on average", off);
	CHECK(e2 < 22, "colours %.1f off (rms)", e2);
	CHECK(fabs(total - 36.91) < 0.0001, "it takes %.4f s", total);
	CHECK(SSTV_Pixel(0) == SSTV_WORD(1500) && abs(SSTV_Pixel(255) - SSTV_WORD(2300)) <= 1, "the ends of the scale");
	printf("sstv: VIS %d, %.2f s, %u tones a line, brightness %.1f and colour %.1f off, %d FAIL\n", vis, total, writes / 240, off, e2, bad);
	(void)looks;
	return bad != 0;
}
