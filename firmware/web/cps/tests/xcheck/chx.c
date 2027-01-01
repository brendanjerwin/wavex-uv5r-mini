/* WaveX Mini CPS, wavexradio.com: tests only. Open UV-5R Mini's channel and VFO record code (channels.c,
 * settings.c, tones.c from the firmware tree), built on the PC, answering one line at a time so the tool's JavaScript
 * can be compared with it byte for byte.
 *   D <64 hex>                      decode a channel record
 *   E <64 hex old> <rx10> <tx10> <rxt> <txt> <low> <narrow> <scan> <ptt> <name hex>   encode onto old (ext from old)
 *   V <64 hex>                      decode a VFO record
 *   W <64 hex base> <freq10> <off10> <shift> <rxt> <txt> <low> <narrow> <step> <sq>  encode a VFO record onto base */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "store/channels.h"
#include "store/settings.h"
#include "radio/tones.h"
void EXTFLASH_Read(uint32_t a, uint8_t *b, uint32_t n) { (void)a; memset(b, 0xFF, n); }
int EXTFLASH_Erase4K(uint32_t a) { (void)a; return -1; }
int EXTFLASH_Program(uint32_t a, const uint8_t *b, uint32_t n) { (void)a; (void)b; (void)n; return -1; }
static void unhex(const char *s, uint8_t *o, int n) { for (int i = 0; i < n; i++) { unsigned v; sscanf(s + 2 * i, "%2x", &v); o[i] = (uint8_t)v; } }
static void hex(const uint8_t *p, int n) { for (int i = 0; i < n; i++) printf("%02x", p[i]); putchar('\n'); }
int main(void)
{
	static char line[1024];
	while (fgets(line, sizeof line, stdin)) {
		uint8_t r[32], o[32];
		char h[128], nm[64];
		if (line[0] == 'D') {
			Channel_t c; memset(&c, 0, sizeof c); unhex(line + 2, r, 32);
			if (!CHANNEL_Decode(r, &c)) { puts("null"); continue; }
			printf("%u %u %u %u %d %d %d %u %d %u %u %u %u %u |%s|\n", c.rx, c.tx, c.rx_tone, c.tx_tone, c.low_power, c.narrow, c.scan, c.ptt_id, c.has_ext, c.mode, c.mod, c.mode_idx, c.step, c.squelch, c.name);
		} else if (line[0] == 'E') {
			unsigned rx, tx, rxt, txt, low, nar, scan, ptt; Channel_t c; memset(&c, 0, sizeof c);
			if (sscanf(line + 2, "%64s %u %u %u %u %u %u %u %u %63s", h, &rx, &tx, &rxt, &txt, &low, &nar, &scan, &ptt, nm) != 10) { puts("bad"); continue; }
			unhex(h, o, 32);
			if (!CHANNEL_Decode(o, &c)) memset(&c, 0, sizeof c);
			c.rx = rx; c.tx = tx; c.rx_tone = (uint16_t)rxt; c.tx_tone = (uint16_t)txt; c.low_power = low; c.narrow = nar; c.scan = scan; c.ptt_id = (uint8_t)ptt;
			memset(c.name, 0, sizeof c.name);
			if (strcmp(nm, "-")) for (int i = 0; i < 12 && nm[2 * i]; i++) { unsigned v; sscanf(nm + 2 * i, "%2x", &v); c.name[i] = (char)v; }
			CHANNEL_Encode(r, &c, o); hex(r, 32);
		} else if (line[0] == 'V') {
			StockVfo_t v; unhex(line + 2, r, 32);
			if (!SETTINGS_DecodeVfo(r, &v)) { puts("null"); continue; }
			printf("%u %u %d %u %u %u %d %u %u\n", v.freq, v.offset, v.shift, v.rx_tone, v.tx_tone, v.power, v.narrow, v.step, v.squelch);
		} else if (line[0] == 'W') {
			unsigned f, off, rxt, txt, low, nar, step, sq; int sh; StockVfo_t v;
			if (sscanf(line + 2, "%64s %u %u %d %u %u %u %u %u %u", h, &f, &off, &sh, &rxt, &txt, &low, &nar, &step, &sq) != 10) { puts("bad"); continue; }
			unhex(h, r, 32);
			v.freq = f; v.offset = off; v.shift = (int8_t)sh; v.rx_tone = (uint16_t)rxt; v.tx_tone = (uint16_t)txt; v.power = (uint8_t)low; v.narrow = nar; v.step = (uint8_t)step; v.squelch = (uint8_t)sq;
			SETTINGS_EncodeVfo(r, &v); hex(r, 32);
		}
		fflush(stdout);
	}
	return 0;
}
