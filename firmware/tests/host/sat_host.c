/* WaveX Mini / wavexradio.com: SAT's Doppler model (src/wavex/satdop.c) on the PC, against a satellite on a circular
 * orbit over a round Earth (not turning): the range rate the model gives from a pass's true rise and length, every
 * 5 s, against the truth, for passes 5 to 90 degrees high at the ISS's height and SO-50's. The Earth's turning (up to
 * ~0.5 km/s) and an elliptic orbit are left out: they move both alike by a few hundred Hz.
 *   cc -O1 -Wall -Wextra -Isrc tests/host/sat_host.c src/wavex/satdop.c -lm -o build/sat_host && build/sat_host */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "wavex/satdop.h"

#define MU 398600.4418                 /* km^3 / s^2 */
#define RE 6371.0                      /* km */
#define CKMS 299792.458                /* km / s */
#define F437 43780000u                 /* 437.8 MHz, 10 Hz */

static int fails;

static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		fails++;
}

typedef struct {
	double a, w, beta;
} Orbit;

/* range (km) and elevation (degrees) from the observer t s after the closest point */
static void look(const Orbit *o, double t, double *r, double *el)
{
	double ox = RE * cos(o->beta), oz = RE * sin(o->beta);
	double sx = o->a * cos(o->w * t), sy = o->a * sin(o->w * t);
	double dx = sx - ox, dy = sy, dz = -oz;
	*r = sqrt(dx * dx + dy * dy + dz * dz);
	*el = asin((dx * cos(o->beta) + dz * sin(o->beta)) / *r) * 180 / M_PI;
}

static double closing(const Orbit *o, double t)        /* km/s, + closing */
{
	double r1, r2, e;
	look(o, t - 0.25, &r1, &e);
	look(o, t + 0.25, &r2, &e);
	return -(r2 - r1) / 0.5;
}

static double rise(const Orbit *o)                       /* the rise, s before the closest point (< 0) */
{
	double lo = -2500, hi = 0, r, e;
	for (int i = 0; i < 80; i++) {
		double m = (lo + hi) / 2;
		look(o, m, &r, &e);
		if (e > 0)
			hi = m;
		else
			lo = m;
	}
	return hi;
}

/* one height: the model's v and L as sat.c's table has them (v x Re / a, the overhead half pass) */
static void pass_test(double h, const char *who)
{
	static const double MAXEL[] = { 5, 10, 20, 30, 45, 60, 75, 89.5 };
	Orbit o;
	double v = sqrt(MU / (RE + h));
	uint16_t vm = (uint16_t)lrint(v * RE / (RE + h) * 1000);
	uint16_t L = (uint16_t)lrint(acos(RE / (RE + h)) * (RE + h) / v);
	double worst = 0, worst_steps = 0;
	char line[160];

	o.a = RE + h;
	o.w = v / o.a;
	for (unsigned k = 0; k < sizeof MAXEL / sizeof MAXEL[0]; k++) {
		double lo = 0, hi = 0.6, r, e, aos, len, err = 0, err5 = 0;
		for (int i = 0; i < 80; i++) {          /* the offset from the ground track that gives this height */
			double m = (lo + hi) / 2;
			o.beta = m;
			look(&o, 0, &r, &e);
			if (e > MAXEL[k])
				lo = m;
			else
				hi = m;
		}
		o.beta = lo;
		aos = rise(&o);
		len = -2 * aos;
		for (double t = 0; t <= len; t += 5) {
			double truth = closing(&o, aos + t) * 1000;          /* m/s */
			int32_t rr = SAT_RangeRate(vm, L, (uint32_t)lrint(len * 10), (int32_t)lrint(t * 10));
			double d = fabs((double)rr - truth) * 437.8e6 / (CKMS * 1000) / 1000;   /* kHz at 437.8 MHz */
			/* the usual way by hand: +10, +5, 0, -5, -10 kHz over five equal parts of the pass */
			int part = (int)(t * 5 / len);
			double hand = 10.0 - 5.0 * (part > 4 ? 4 : part);
			double d5 = fabs(hand - truth * 437.8e6 / (CKMS * 1000) / 1000);
			if (d > err)
				err = d;
			if (d5 > err5)
				err5 = d5;
		}
		if (err > worst)
			worst = err;
		if (err5 > worst_steps)
			worst_steps = err5;
		printf("     %s %2.0f deg: %4.1f min, model within %.2f kHz (5 steps by time: %.1f kHz)\n", who, MAXEL[k],
		       len / 60, err, err5);
	}
	snprintf(line, sizeof line, "SAT: %s (%.0f km): the model within 1.5 kHz of the orbit at 437.8 MHz on every pass "
	         "(worst %.2f kHz; five fixed steps: %.1f kHz)", who, h, worst, worst_steps);
	check(worst <= 1.5, line);
}

int main(void)
{
	/* the model's range rate: the rise's, none overhead, the set's; never over v; falling all the way */
	{
		int32_t a = SAT_RangeRate(7180, 315, 6000, 0), mid = SAT_RangeRate(7180, 315, 6000, 3000);
		int32_t b = SAT_RangeRate(7180, 315, 6000, 6000), prev = 99999;
		int mono = 1, bound = 1;
		for (int32_t t = -3000; t <= 9000; t += 7) {
			int32_t r = SAT_RangeRate(7180, 315, 6000, t);
			if (r > prev)
				mono = 0;
			if (r > 7180 || r < -7180)
				bound = 0;
			prev = r;
		}
		printf("     (ISS, a 10-minute pass: %d m/s at the rise, %d overhead, %d at the set)\n", a, mid, b);
		check(a > 6000 && a < 7180 && mid == 0 && b == -a, "SAT: the range rate: closing at the rise, none at the middle, the same opening at the set");
		check(mono && bound, "SAT: it falls all through the pass and before and after it, and never passes the orbit's speed");
		check(SAT_RangeRate(7180, 315, 9000, 0) > 6900 && SAT_RangeRate(7180, 315, 9000, 0) <= 7180,
		      "SAT: a pass longer than an overhead one is taken as overhead");
		check(SAT_RangeRate(7180, 315, 1200, 0) > 1000 && SAT_RangeRate(7180, 315, 1200, 0) < 2500,
		      "SAT: a short low pass starts with little shift");
	}
	/* the shift itself: f (1 + rr / c), to 10 Hz */
	{
		int worst = 0, back = 0;
		srand(7);
		for (int i = 0; i < 200000; i++) {
			uint32_t f = 14000000u + (uint32_t)rand() % 30000000u;
			int32_t rr = (rand() % 14801) - 7400;
			uint32_t h = SAT_Heard(f, rr), s = SAT_ToSend(f, rr);
			double want = f * (1.0 + rr / (CKMS * 1000));
			int d = (int)lrint(fabs(h - want));
			int db = (int)labs((long)SAT_Heard(s, rr) - (long)f);
			if (d > worst)
				worst = d;
			if (db > back)
				back = db;
		}
		check(worst <= 1, "SAT: what is heard, f (1 + rr / c), within 10 Hz (200000 frequencies and speeds)");
		check(back <= 1, "SAT: sent where it is to be heard: heard there within 10 Hz");
		check(abs((int)SAT_Heard(F437, 6873) - 43781004) <= 1 && abs((int)SAT_ToSend(14585000u, 6873) - 14584666) <= 1,
		      "SAT: closing at 6873 m/s: 437.8 MHz heard 10.04 kHz higher; 145.85 MHz sent 3.34 kHz lower");
	}
	pass_test(425, "ISS");
	pass_test(626, "SO-50");
	printf("%s\n", fails ? "FAILED" : "all passed");
	return fails ? 1 : 0;
}
