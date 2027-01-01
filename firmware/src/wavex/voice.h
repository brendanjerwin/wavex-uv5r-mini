/* WaveX Mini / wavexradio.com: the talking radio's words: finding them and decoding them (voice.c, pure: tested on the
 * PC), the data (voicedata.c, made by tools/gen_voice.py, in flash2). Our own coder: 8 kHz, a 256-point MDCT every
 * 16 ms, about 10 kbit/s. Our own code. */
#ifndef WAVEX_VOICE_H
#define WAVEX_VOICE_H

#include <stdbool.h>
#include <stdint.h>

#define VOICE_FRAME 128u                     /* samples a frame, 8 kHz */

extern const uint16_t VOICE_N;
extern const char     VOICE_NAME[];
extern const uint32_t VOICE_AT[];
extern const uint8_t  VOICE_P[], VOICE_W[], VOICE_DATA[];
extern const int16_t  VOICE_COS[];

typedef struct {
	const uint8_t *p, *end;                  /* the range coder's bytes */
	uint32_t rng, code;
	uint8_t  left, tail, gain;               /* frames still to come; the last overlap to give out; the gain before */
	uint8_t  noise;
	uint8_t  mag[VOICE_FRAME + 2];           /* the frame before: its sizes, by line */
	int16_t  over[VOICE_FRAME];              /* the half that overlaps the next frame */
	int32_t  acc[VOICE_FRAME];               /* working */
} VoiceDec;

int  VOICE_Find(const char *w, unsigned n);          /* a word of n letters (small ones): its number, or -1 */
void VOICE_Start(VoiceDec *d, unsigned word);
bool VOICE_Next(VoiceDec *d, int16_t out[VOICE_FRAME]);   /* the next 16 ms; false: the word is over */
unsigned VOICE_Frames(unsigned word);

#endif
