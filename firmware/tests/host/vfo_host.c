/* WaveX Mini / wavexradio.com: the VFOs' stock records through a power cycle (0.1.1, the review's S4). Stock's VFO
 * record keeps eight digits, up to 999.99999 MHz; app.c's save goes through util.c's wx_vfo_record, which leaves a
 * side above that out (the record keeps what it held), so it never comes back 1000 MHz lower, on a 2 m transmit
 * frequency. Built with util.c and Open UV-5R Mini's store/settings.c (the record's own encoder and decoder). */
#include <stdio.h>
#include <string.h>
#include "wavex/wx.h"
#include "store/settings.h"

void EXTFLASH_Read(uint32_t a, uint8_t *b, uint32_t n) { (void)a; memset(b, 0xFF, n); }
int EXTFLASH_Erase4K(uint32_t a) { (void)a; return 0; }
int EXTFLASH_Program(uint32_t a, const uint8_t *b, uint32_t n) { (void)a; (void)b; (void)n; return 0; }
bool wx_vfo_record(StockVfo_t *v, const WxSide *d, bool had, int s);

static int fails;
#define CHECK(c, m) do { if (c) printf("ok   %s\n", m); else { fails++; printf("FAIL %s\n", m); } } while (0)

/* save (app.c's loop for one side) then a power cycle: the record's bytes decoded as app.c's load() takes them */
static uint32_t save_and_cycle(uint8_t rec[32], StockVfo_t *v, const WxSide *d, bool had, int s, bool *decoded)
{
	StockVfo_t back;
	wx_vfo_record(v, d, had, s);
	SETTINGS_EncodeVfo(rec, v);
	*decoded = SETTINGS_DecodeVfo(rec, &back);
	return *decoded && back.freq >= 1800000u && back.freq <= 130000000u ? back.freq : 0;
}

int main(void)
{
	char b[200];
	int bad = 0;

	/* the guard is exactly the record's reach: every 12.5 kHz from 18 to 1300 MHz, storable <=> it comes back the same */
	for (uint32_t f = 1800000u; f <= 130000000u; f += 1250u) {
		uint8_t rec[32];
		StockVfo_t v = { 0 }, back;
		bool same;
		memset(rec, 0xFF, sizeof rec);
		v.freq = f; v.step = 4; v.squelch = SETTINGS_NO_SQUELCH;
		SETTINGS_EncodeVfo(rec, &v);
		same = SETTINGS_DecodeVfo(rec, &back) && back.freq == f;
		if (same != wx_vfo_storable(f))
			bad++;
	}
	CHECK(!bad, "every 12.5 kHz, 18-1300 MHz: wx_vfo_storable says yes exactly where the stock record gives it back");
	CHECK(wx_vfo_storable(99999999u) && !wx_vfo_storable(100000000u) && wx_vfo_storable(1800000u)
	      && !wx_vfo_storable(1799999u), "the edges: 18.000 and 999.99999 MHz kept, 1000.000 and 17.99999 not");

	/* a side that was saved on 446.000, then tuned above 1000 MHz: after a power cycle, 446.000, never 146.520 */
	{
		static const uint32_t high[] = { 114652000u, 129600000u, 100000000u, 109000000u };
		for (unsigned i = 0; i < sizeof high / sizeof high[0]; i++) {
			uint8_t rec[32];
			StockVfo_t v = { 0 };
			WxSide d;
			bool dec;
			uint32_t got;
			memset(rec, 0xFF, sizeof rec);
			memset(&d, 0, sizeof d);
			d.freq = 44600000u; d.offset = 500000u; d.shift = 1; d.power = 0; d.step = 4;
			got = save_and_cycle(rec, &v, &d, false, 0, &dec);
			CHECK(dec && got == 44600000u, "a side on 446.000 MHz: saved and read back");
			d.freq = high[i]; d.shift = -1; d.offset = 2000000u;
			got = save_and_cycle(rec, &v, &d, true, 0, &dec);
			snprintf(b, sizeof b, "tuned to %lu.%05lu MHz, power cycle: back on 446.000 with its own offset and shift, "
			         "not %lu.%05lu (got %lu)", (unsigned long)(high[i] / 100000u), (unsigned long)(high[i] % 100000u),
			         (unsigned long)(high[i] % 100000000u / 100000u), (unsigned long)(high[i] % 100000u),
			         (unsigned long)got);
			CHECK(dec && got == 44600000u && v.offset == 500000u && v.shift == 1 && v.power == 0, b);
		}
	}

	/* nothing valid saved before (a first start): start-up values for that side, and the record still decodes, so the
	 * other side's VFO is not lost with it (1000.000 alone would encode as eight zeros: both VFOs gone) */
	for (int s = 0; s < 2; s++) {
		uint8_t rec[32];
		StockVfo_t v = { 0 };
		WxSide d;
		bool dec;
		uint32_t got;
		memset(rec, 0xFF, sizeof rec);
		memset(&d, 0, sizeof d);
		d.freq = 100000000u;
		got = save_and_cycle(rec, &v, &d, false, s, &dec);
		snprintf(b, sizeof b, "side %c, nothing saved before, at 1000.000 MHz: its start-up %lu (got %lu)", s ? 'B' : 'A',
		         (unsigned long)WX_VFO_START[s], (unsigned long)got);
		CHECK(dec && got == WX_VFO_START[s] && v.offset == WX_VFO_START_OFS[s] && v.power == 1 && v.narrow == (s == 1), b);
	}

	/* below the top: written as the side has it */
	{
		static const uint32_t ok[] = { 99999999u, 99998750u, 1800000u, 14652000u, 46256250u, 84000000u };
		for (unsigned i = 0; i < sizeof ok / sizeof ok[0]; i++) {
			uint8_t rec[32];
			StockVfo_t v = { 0 };
			WxSide d;
			bool dec;
			memset(rec, 0xFF, sizeof rec);
			memset(&d, 0, sizeof d);
			d.freq = ok[i]; d.step = 4;
			snprintf(b, sizeof b, "%lu: saved and read back the same", (unsigned long)ok[i]);
			CHECK(save_and_cycle(rec, &v, &d, true, 0, &dec) == ok[i] && dec, b);
		}
	}
	printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return fails ? 1 : 0;
}
