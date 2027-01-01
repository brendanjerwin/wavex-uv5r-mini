/* fifopace.h against a model of the chip's FIFO (a ring of 8 words, a flag at every 4th), real packets and a radio that
 * is busy now and then: the packets that come through, read as up to 1.0.5 and as from 1.0.6 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wavex/ax25.h"
#include "wavex/fifopace.h"

static uint32_t rnd = 1;
static unsigned R(unsigned n) { rnd = rnd * 1103515245u + 12345u; return (rnd >> 12) % n; }
static uint8_t smp[40000];
static int ns;
static uint16_t ring[8];
static int wr, rd;
static bool flag;
#define WT 2500u                                       /* a word's time at 375 kHz */

static void chip(uint32_t now, int words)              /* what has arrived by now */
{
	while (wr < words && (uint32_t)(wr + 1) * WT <= now) {
		uint16_t w = 0;
		for (int k = 0; k < 16; k++)
			w |= (uint16_t)(smp[wr * 16 + k] << ((k & 8) + 7 - (k & 7)));
		ring[wr & 7] = w;
		wr++;
		if (!(wr & 3))
			flag = true;
	}
}

static int run(bool neu, unsigned busy_every, unsigned busy_for, unsigned *late)   /* ms; packets heard of 20 */
{
	int ok = 0;
	*late = 0;
	rnd = 7;
	for (int w = 0; w < 5; w++) {                      /* five windows, four packets in each */
		char info[4][60];
		uint8_t f[4][AX_MAX];
		uint16_t len[4];
		bool got[4] = { 0 };
		AxRx rx[2];
		FifoPace fp = { 0, 0, WT, 0, 0 };
		uint32_t t = R(400), busy = R(busy_every) * 375u;
		int ph = 0;
		AxAddr a[3];
		AX_ParseCall("APZWXM", &a[0]); AX_ParseCall("N0CALL-9", &a[1]); AX_ParseCall("WIDE1-1", &a[2]);
		ns = 0;
		for (int k = 0; k < 4; k++) {
			AxTx x;
			int tone;
			sprintf(info[k], ">packet %d of window %d, %u", k, w, R(100000));
			len[k] = AX_Build(f[k], AX_MAX, a, 3, info[k]);
			for (unsigned i = 0, n = 100u + R(700); i < n; i++)
				smp[ns++] = (uint8_t)R(2);
			AX_TxStart(&x, f[k], len[k], 25, 4);
			while ((tone = AX_TxNext(&x)) >= 0) {
				smp[ns++] = (uint8_t)tone;
				smp[ns++] = (uint8_t)tone;
			}
		}
		while (ns < 16000 || ns & 127)
			smp[ns++] = (uint8_t)R(2);
		wr = rd = 0;
		flag = false;
		AX_RxFree(&rx[0]); AX_RxFree(&rx[1]);
		while (rd < ns / 16 - 8) {
			unsigned n;
			bool fl;
			t += 375u * 2u + R(375u * 9u);             /* looked at every 2 to 11 ms */
			if (t >= busy) {                           /* a screen drawn */
				t += busy_for * 375u;
				busy += busy_every * 375u;
			}
			chip(t, ns / 16);
			fl = flag;
			flag = false;
			n = neu ? FP_Due(&fp, t, fl) : fl ? 4u : 0u;
			if (t > (uint32_t)ns / 16u * WT + 400000u)
				break;
			for (; n; n--, rd++) {
				uint16_t v;
				t += 30u;                              /* a word read takes 80 us */
				chip(t, ns / 16);
				v = ring[rd & 7];
				for (int k = 0; k < 16; k++) {
					uint16_t l = AX_RxTone(&rx[ph], (uint8_t)(v >> ((k & 8) + 7 - (k & 7)) & 1));
					for (int j = 0; l && j < 4; j++)
						if (l == len[j] - 2u && !memcmp(rx[ph].buf, f[j], l))
							got[j] = true;
					ph ^= 1;
				}
			}
		}
		for (int k = 0; k < 4; k++)
			ok += got[k];
		*late += fp.late;
	}
	return ok;
}

int main(void)
{
	static const unsigned B[][2] = { { 100000, 0 }, { 500, 15 }, { 500, 25 }, { 500, 30 }, { 500, 40 }, { 500, 60 }, { 500, 90 } };
	int bad = 0;

	for (unsigned i = 0; i < sizeof B / sizeof B[0]; i++) {
		unsigned l0, l1;
		int o = run(false, B[i][0], B[i][1], &l0), n = run(true, B[i][0], B[i][1], &l1);
		printf("busy %2u ms, twice a second: 1.0.5 %2d of 20, 1.0.6 %2d of 20 (late %u)\n", B[i][1], o, n, l1);
		if (B[i][1] <= 40u && n != 20)
			bad = 1;
		if (n < o)
			bad = 1;
	}
	puts(bad ? "fifopace: FAIL" : "fifopace: ok");
	return bad;
}
