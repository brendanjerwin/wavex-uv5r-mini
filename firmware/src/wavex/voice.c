/* WaveX Mini / wavexradio.com: the talking radio's decoder (voice.h). What each number means is in tools/gen_voice.py,
 * which writes the words the same way round. Our own code. */
#include "wavex/voice.h"

#define LINES 122                            /* the lines sent (up to 3.8 kHz) */

int VOICE_Find(const char *w, unsigned n)
{
	const char *p = VOICE_NAME;
	for (unsigned i = 0; i < VOICE_N; i++) {
		unsigned k = 0;
		while (k < n && p[k] && p[k] == w[k])
			k++;
		if (k == n && !p[k])
			return (int)i;
		while (*p++)
			;
	}
	return -1;
}

unsigned VOICE_Frames(unsigned word) { return word < VOICE_N ? (unsigned)(VOICE_AT[word] >> 20) : 0; }

void VOICE_Start(VoiceDec *d, unsigned word)
{
	for (unsigned i = 0; i < sizeof *d; i++)
		((uint8_t *)d)[i] = 0;
	if (word >= VOICE_N)
		return;
	d->p = VOICE_DATA + (VOICE_AT[word] & 0xFFFFFu);
	d->end = VOICE_DATA + (VOICE_AT[word + 1u] & 0xFFFFFu);
	d->left = (uint8_t)(VOICE_AT[word] >> 20);
	d->tail = 1;
	d->rng = 0xFFFFFFFFu;
	for (int i = 0; i < 4; i++)
		d->code = d->code << 8 | (d->p < d->end ? *d->p++ : 0u);
}

static unsigned bit(VoiceDec *d, uint32_t p0)
{
	uint32_t bound = (d->rng >> 8) * p0;
	unsigned b = d->code >= bound;
	if (b) {
		d->code -= bound;
		d->rng -= bound;
	} else
		d->rng = bound;
	while (d->rng < 1u << 24) {
		d->rng <<= 8;
		d->code = d->code << 8 | (d->p < d->end ? *d->p++ : 0u);
	}
	return b;
}

static __attribute__((noinline)) int32_t cosq(uint32_t a)   /* cos(2 pi a / 1024), 16384 = 1: a quarter turn is kept */
{
	a &= 1023u;
	if (a > 512u)
		a = 1024u - a;
	return a <= 256u ? VOICE_COS[a] : -VOICE_COS[512u - a];
}

static unsigned gain(VoiceDec *d)
{
	unsigned g = d->gain, up = 1, i, lim;

	if (!bit(d, VOICE_P[64u + (g ? 1u : 0u)]))
		return g;
	if (g)
		up = bit(d, VOICE_P[48]);
	lim = (up ? 15u - g : g) - 1u;
	for (i = 0; i < lim && bit(d, VOICE_P[49u + (i > 6u ? 6u : i) + (up ? 7u : 0u)]); i++)
		;
	return up ? g + 1u + i : g - 1u - i;
}

/* one line of the spectrum into the 128 different values its cosine has over the 256 samples (the rest mirror them) */
static void add(int32_t *acc, unsigned k, int32_t c)
{
	uint32_t f = 2u * k + 1u, a = (VOICE_FRAME + 1u) * f, st = 2u * f;
	for (unsigned n = 0; n < 64u; n++, a += st)
		acc[n] += c * cosq(a) >> 3;
	a = (3u * VOICE_FRAME + 1u) * f;
	for (unsigned n = 64; n < 128u; n++, a += st)
		acc[n] += c * cosq(a) >> 3;
}

bool VOICE_Next(VoiceDec *d, int16_t out[VOICE_FRAME])
{
	static const uint8_t ZQ[15] = { 0, 1, 2, 3, 3, 4, 4, 5, 5, 5, 6, 6, 6, 6, 6 };
	int32_t *acc = d->acc;
	unsigned g = 0;

	if (!d->left && !d->tail)
		return false;
	for (unsigned i = 0; i < VOICE_FRAME; i++)
		acc[i] = 0;
	if (d->left) {
		d->left--;
		g = d->gain = (uint8_t)gain(d);
	} else
		d->tail = 0;
	if (g) {
		/* 3 dB a step: 3 x 2^((g-1)/2), in 1/16 (and the weights in 1/16) */
		uint32_t st = (g & 1u ? 48u : 68u) << (g - 1u) / 2u;
		uint8_t *pm = d->mag + 1;            /* mag[k + 1]: line k of the frame before, until this one's is written */
		unsigned a1 = 0, a2 = 0, left = 0;
		for (unsigned k = 0; k < LINES; k++) {
			unsigned m = 2u * a1 + a2 + 2u * pm[k] + left + pm[k + 1u];
			unsigned c = m < 15u ? ZQ[m] : 7u, a = 0;
			int32_t v = 0;
			left = pm[k];
			if (bit(d, VOICE_P[(k < 12u ? 0u : k < 40u ? 8u : k < 80u ? 16u : 24u) + c])) {
				a = 1;
				if (bit(d, VOICE_P[32u + c]))
					for (a = 2; a < 255u && bit(d, VOICE_P[40u + c]); a++)
						;
				v = (int32_t)(a * st * VOICE_W[k] >> 8);
				if (bit(d, 128))
					v = -v;
			} else if (m && k >= 6u && (k & 1u)) {   /* lines beside others rounded to nothing: a little noise, not a hole
			                                  * (every other one: each line costs a thousand instructions) */
				d->noise = (uint8_t)(d->noise * 5u + 57u);
				v = (int32_t)(st * VOICE_W[k] * 3u >> 11);
				if (d->noise & 0x40u)
					v = -v;
			}
			if (v)
				add(acc, k, v);
			pm[k] = (uint8_t)a;
			a2 = a1;
			a1 = a;
		}
	} else
		for (unsigned i = 0; i < sizeof d->mag; i++)
			d->mag[i] = 0;
	/* the window, the overlap with the frame before, and the half kept for the next */
	for (unsigned n = 0; n < VOICE_FRAME; n++) {
		int32_t y = n < 64u ? acc[n] : -acc[127u - n];
		int32_t s = ((y >> 7) * (cosq(256u - (2u * n + 1u)) >> 3) >> 15) + d->over[n];   /* sin(2 pi (2n+1) / 1024) */
		out[n] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
	}
	for (unsigned n = 0; n < VOICE_FRAME; n++) {
		int32_t y = acc[n < 64u ? 64u + n : 191u - n];
		int32_t s = (y >> 7) * (cosq(2u * n + 1u) >> 3) >> 15;
		d->over[n] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
	}
	return true;
}
