/* WaveX Mini / wavexradio.com: the FM radio's sound, block by block into the DAC's ring, on a PC (dacpace.h). Counts the times
 * the DAC finds the ring empty, with the receiver's clock a little off and its interrupt late now and then, as before 1.0.5
 * (no reserve) and with it. Our own code. */
#include <stdio.h>
#include <stdlib.h>
#include "platform/jl_sdk/dacpace.h"
static int fails;
typedef struct { long dry, dropped, pads; int lo, hi, adj; } R;
static R run(int paced, double ppm, int late_us, double secs)
{
	DacPace p; R r = { 0, 0, 0, 1024, 0, 0 };
	double t = 0, period = 32.0 / 37500.0 / (1 + ppm / 1e6), took = 0;
	long level = 0; uint32_t phase = 0;
	srand(4); DACPACE_Reset(&p);
	for (long i = 0; i * period < secs; i++) {
		double now = i * period + (late_us && rand() % 40 == 0 ? rand() % late_us / 1e6 : 0);
		if (now < t) now = t;
		took += (now - t) * 48000.0; t = now;
		long k = (long)took; took -= k;
		if (k > level) { if (t > 1) r.dry++; k = level; }
		level -= k;
		uint32_t step = 51200;
		if (paced) {
			uint32_t pad = DACPACE_Look(&p, (uint32_t)level);
			if (pad) { level += pad; if (t > 1) r.pads++; }
			step += (uint32_t)DACPACE_Adj(&p);
			if (abs(DACPACE_Adj(&p)) > r.adj) r.adj = abs(DACPACE_Adj(&p));
		}
		for (int f = 0; f < 32; f++) { while (phase < 65536) { if (level < 1024) level++; else r.dropped++; phase += step; } phase -= 65536; }
		if (t > 3) { if (level < r.lo) r.lo = (int)level; if (level > r.hi) r.hi = (int)level; }
	}
	return r;
}
int main(void)
{
	static const double PPM[] = { 0, 200, -200, 3000, -3000, 4500 };
	static const int LATE[] = { 0, 1500, 6000 };
	for (int a = 0; a < 6; a++)
		for (int b = 0; b < 3; b++) {
			R o = run(0, PPM[a], LATE[b], 60), n = run(1, PPM[a], LATE[b], 60);
			int ok = n.dry == 0 && n.dropped == 0 && n.pads == 0 && n.adj <= 256;
			printf("%s receiver %+5.0f ppm, late up to %4d us, a minute: before %5ld gaps %6ld lost; now %ld gaps %ld lost, %d to %d of 1024 kept\n",
			       ok ? "ok  " : "FAIL", PPM[a], LATE[b], o.dry, o.dropped, n.dry, n.dropped, n.lo, n.hi);
			fails += !ok;
		}
	{	/* a stop of 40 ms (a retune): filled again once, then steady */
		DacPace p; DACPACE_Reset(&p); uint32_t pad = DACPACE_Look(&p, 0);
		int ok = pad == DACPACE_FILL && DACPACE_Look(&p, DACPACE_FILL) == 0 && DACPACE_Adj(&p) == 0;
		printf("%s empty: filled to half once\n", ok ? "ok  " : "FAIL"); fails += !ok;
	}
	printf(fails ? "FAILED %d\n" : "all passed\n", fails);
	return fails != 0;
}
