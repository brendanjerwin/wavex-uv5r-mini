/* WaveX Mini / wavexradio.com: how long the battery still lasts, and how it is: the arithmetic. blife.c feeds it once a
 * second. Our own code; no hardware here (tests/host/core_host.c).
 *
 * The radio can't measure current. So it counts what it does (listening, the speaker, the light, sending) with a guess in
 * mA for each, averages that over half an hour, and corrects the guess with how fast the percentage really falls (scale,
 * kept over power-off). Charging can't be read from the hardware either: it is a voltage that rises. */
#ifndef WAVEX_BLIFEL_H
#define WAVEX_BLIFEL_H

#include <stdbool.h>
#include <stdint.h>

#define BL_CAP     1600u              /* mAh, the Mini's pack */
#define BL_UNKNOWN 0xFFFFu
enum { BLU_TXHI = 1, BLU_TXLO = 2, BLU_OPEN = 4, BLU_LIGHT = 8, BLU_EXTRA = 16 /* Bluetooth or the FM radio */ };
enum { BLH_NONE = 0, BLH_GOOD, BLH_WORN, BLH_WEAK };

typedef struct {
	uint32_t avg;                     /* mA x 256 */
	uint32_t used;                    /* mA s since the anchor, by the guess */
	uint16_t secs;                    /* since power-on, or since the charger went */
	uint16_t ref, peak;               /* centivolts: the lowest lately; the highest while charging */
	uint16_t creep;
	uint8_t  scale;                   /* percent: how the guess compares with what the battery says */
	uint8_t  from;                    /* the percentage at the anchor; 0xFF none */
	uint8_t  settle;                  /* seconds after sending in which the voltage says nothing */
	uint8_t  pct;
	bool     charging, learned;       /* learned: the scale changed since it was last kept */
} Blife;

void     BL_Init(Blife *b, uint8_t scale, uint8_t avg4);      /* what was kept (0: nothing) */
void     BL_Second(Blife *b, uint16_t cv, uint8_t pct, uint8_t doing);
uint16_t BL_Minutes(const Blife *b);
uint8_t  BL_Avg4(const Blife *b);                             /* to keep: the average, mA / 4 */
uint8_t  BL_Health(uint8_t sag);                              /* the drop at High in centivolts, 0: not measured */
void     BL_Text(char *b, uint16_t minutes, bool charging);   /* "About 6 h left"; b >= 24 */

#endif
