/* The talking radio's words through the radio's own decoder (voice.c): every word decodes to its length, inside the
 * limits, not silent, and none runs past its bytes. With a folder: each word as 8 kHz 16-bit samples there
 * (tests/voice_check.py listens to them). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wavex/voice.h"

int main(int argc, char **argv)
{
	unsigned bad = 0, frames = 0;
	const char *w = VOICE_NAME;
	static VoiceDec d;

	for (unsigned i = 0; i < VOICE_N; i++, w += strlen(w) + 1) {
		int16_t o[VOICE_FRAME];
		unsigned n = 0;
		double e = 0;
		int pk = 0;
		FILE *f = 0;
		char p[300];
		if (VOICE_Find(w, (unsigned)strlen(w)) != (int)i)
			bad++, printf("  FAIL %s isn't found\n", w);
		if (argc > 1) {
			snprintf(p, sizeof p, "%s/%s.raw", argv[1], w);
			f = fopen(p, "wb");
		}
		VOICE_Start(&d, i);
		while (VOICE_Next(&d, o)) {
			n++;
			for (unsigned k = 0; k < VOICE_FRAME; k++) {
				e += (double)o[k] * o[k];
				if (abs(o[k]) > pk)
					pk = abs(o[k]);
			}
			if (f)
				fwrite(o, 2, VOICE_FRAME, f);
		}
		if (f)
			fclose(f);
		if (n != VOICE_Frames(i) + 1u || n < 8u || n > 90u || e / (n * VOICE_FRAME) < 800.0 * 800.0 || pk > 32000)
			bad++, printf("  FAIL %s: %u frames, peak %d, mean square %.0f\n", w, n, pk, e / (n * VOICE_FRAME));
		frames += n;
	}
	if (VOICE_Find("zzz", 3) >= 0 || VOICE_Find("chan", 4) >= 0 || VOICE_Find("", 0) >= 0)
		bad++, printf("  FAIL a word that isn't there was found\n");
	printf("voice: %u words, %.1f s, %u FAIL\n", VOICE_N, frames * 0.016, bad);
	return bad != 0;
}
