/* WaveX Mini / wavexradio.com: how full the DAC's ring is kept while the FM radio plays (1.0.5; fmrx.c). Our own code.
 *
 * The FM receiver hands over 32 samples every 0.85 ms and the DAC takes 48000 a second. Its ring holds 1024 (21 ms). The level is
 * looked at with every block; the resampler makes up to 0.5 % more or less of them so that it stays at half. When it has run
 * dry, it is filled with silence up to half first: one short gap instead of a click with every block after it. */
#ifndef DACPACE_H
#define DACPACE_H
#include <stdint.h>
#define DACPACE_FILL 512u                /* the level aimed at, samples */
#define DACPACE_LOW  48u                 /* under this it counts as dry: a block is 41 */
typedef struct { int32_t avg; } DacPace;     /* how far over the aim, averaged over about 32 blocks (27 ms), times 256 */

static inline void DACPACE_Reset(DacPace *p) { p->avg = 0; }

/* the level now; returns how many samples of silence to put in first */
static inline uint32_t DACPACE_Look(DacPace *p, uint32_t level)
{
	if (level < DACPACE_LOW) {
		p->avg = 0;
		return DACPACE_FILL - level;
	}
	p->avg += (((int32_t)level - (int32_t)DACPACE_FILL) * 256 - p->avg) / 32;
	return 0;
}

/* added to the resampler's step (Q16, about 51200): 1 for each sample over, at most 0.5 % */
static inline int32_t DACPACE_Adj(const DacPace *p)
{
	int32_t a = p->avg / 256;
	return a > 256 ? 256 : a < -256 ? -256 : a;
}
#endif
