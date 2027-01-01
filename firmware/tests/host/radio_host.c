/* WaveX Mini / wavexradio.com: src/wavex/radio.c on a PC: the transmit plan's edges, the refusals, and the squelch state
 * machine (Factory and Classic, with a CTCSS tone), against a model of the chip's squelch bit, RSSI and tone flag. */
#include <stdio.h>
#include <string.h>
#include "wavex/wx.h"
#include "driver/bk4819.h"
#include "radio/tones.h"
#include "store/calib.h"
#include "variant.h"
#include "bsp/ac695n.h"

/* the chip, as far as radio.c sees it */
static uint16_t reg[0x80];
static bool sq_bit, tone_heard, calib = true;
static uint16_t tail_bits;          /* 0.1.5: REG_0C's tail bits (11: 55 Hz, 10: the DCS turn-off code) */
static int css_sets;                /* 0.1.5: how often the tone decoder was set up */
static uint16_t rssi = 60;
static int pa_on, txon;
void BK4819_WriteRegister(uint8_t r, uint16_t v) { reg[r & 0x7F] = v; }
uint16_t BK4819_ReadRegister(uint8_t r) { return r == 0x0C ? (uint16_t)((sq_bit ? 2 : 0) | tail_bits) : reg[r & 0x7F]; }
bool BK4819_SquelchOpen(void) { return sq_bit; }
uint16_t BK4819_GetRSSI(void) { return rssi; }
static uint32_t ms = 1000, css_v;            /* the clock, and what the chip's tone scan shows (0: measuring) */
uint32_t SYSTEM_Ms(void) { return ms; }
void SYSTEM_DelayMs(uint32_t n) { ms += n; }
void BK4819_CssScanStart(void) {}
BK4819_Tone_t BK4819_CssScanRead(uint32_t *v) { *v = css_v; return css_v ? BK4819_TONE_CTCSS : BK4819_TONE_OFF; }
/* a call of n ms with the scan read every 10 ms: the first tone read twice, and when */
static uint16_t css_call(unsigned n, unsigned fresh_at, uint32_t fresh, unsigned *at)
{
	uint16_t a = 0, r;
	for (unsigned i = 0; i < n; i += 10u, ms += 10u) {
		if (i == fresh_at)
			css_v = fresh;
		r = WR_CssTake(true);
		if (r && r == a) {
			*at = i;
			return r;
		}
		if (r)
			a = r;
	}
	*at = n;
	return 0;
}
bool BK4819_CssHeard(BK4819_Tone_t k) { (void)k; return tone_heard; }
void BK4819_SetFrequency(uint32_t f) { reg[0x38] = (uint16_t)f; reg[0x39] = (uint16_t)(f >> 16); }
void BK4819_SetFilterBandwidth(bool n) { (void)n; }
void BK4819_SetVolume(uint8_t v) { (void)v; }
void BK4819_SetGpio(uint8_t m, bool on) { if (on) reg[0x33] |= m; else reg[0x33] &= (uint16_t)~m; }
void BK4819_SetPa(uint8_t b, uint8_t g) { pa_on = b != 0; (void)g; }
void BK4819_RxOn(void) { txon = 0; }
void BK4819_TxOn(void) { txon = 1; }
void BK4819_TxMute(bool on) { (void)on; }
static int mic_set = -1;
uint16_t BK4819_ToneWord(uint16_t hz) { return (uint16_t)(hz * 1032444u / 100000u); }   /* as the chip: hz x 10.32444 */
void BK4819_TxToneMode(bool on) { reg[0x30] = on ? 0xC3FA : 0xC1FE; }
void BK4819_SetMicGain(uint8_t g) { mic_set = g; }
void BK4819_SetAF(BK4819_AF_t af) { reg[0x47] = af; }
void BK4819_SetCtcss(uint16_t t, uint8_t l) { (void)t; (void)l; css_sets++; }
void BK4819_SetDcs(uint32_t w, bool i, uint8_t l) { (void)w; (void)i; (void)l; css_sets++; }
void BK4819_CssOff(void) {}
void BK4819_RxBand(uint32_t f) { (void)f; }
bool CALIB_Present(void) { return calib; }
static int pa_force = -1;           /* >= 0: the calibration's PA value everywhere (0 = none, 0xFF = erased) */
uint8_t CALIB_PaBias(uint32_t f, uint8_t p)
{
	(void)p;
	if (pa_force >= 0)
		return (uint8_t)pa_force;
	return f >= 13000000u && f < 17500000u ? 40 : f >= 40000000u && f < 52000000u ? 50 : 0;
}
uint8_t CALIB_PaGain(uint8_t p) { (void)p; return 0x80; }
void CALIB_Squelch(uint32_t f, uint8_t l, uint8_t *o, uint8_t *c) { (void)f; *o = (uint8_t)(100 + l); *c = (uint8_t)(*o - 3); }
uint8_t CALIB_CtcssLevel(void) { return 0x40; }
uint8_t CALIB_DcsLevel(void) { return 0x40; }
uint8_t CALIB_MicGain(void) { return 20; }
static uint8_t amp, led_rx, led_tx;
void IO_Init(void) {}
void IO_Amp(uint8_t who, bool on) { amp = on ? (amp | who) : (amp & (uint8_t)~who); }
void IO_LedRx(bool on) { led_rx = on; }
void IO_LedTx(bool on) { led_tx = on; }
void GPIO_ConfigOutput(uint8_t p, bool i) { (void)p; (void)i; }
const Variant_t gVariant = { "test", 0x95000u, 0xFD000u, 0x9D1Fu, 0x3Fu };
/* tones.c is linked as it is */

GPIO_Port_t host_gpio[4];
static int fails;
#define CHECK(c, what) do { if (c) printf("ok   %s\n", what); else { printf("FAIL %s\n", what); fails++; } } while (0)
/* gfx.c is not linked: radio.c doesn't draw */

static void ticks(int n) { while (n--) WR_Tick(); }

int main(void)
{
	/* the plan: f, wide, narrow (the whole channel inside the band: +-12.5 kHz wide, +-6.25 kHz narrow) */
	static const struct { uint32_t f; bool w, n; const char *what; } plan[] = {
		{ 14399375u, 0, 0, "143.99375" },           { 14400000u, 0, 0, "144.000 (the edge itself)" },
		{ 14400625u, 0, 1, "144.00625 (narrow fits)" }, { 14401000u, 1, 1, "144.0100" },
		{ 14401250u, 1, 1, "144.0125 (wide fits)" },   { 14652000u, 1, 1, "146.520" },
		{ 14798750u, 1, 1, "147.9875 (wide fits)" },   { 14799000u, 1, 1, "147.9900 (147.390 + 0.600)" },  { 14799500u, 0, 0, "147.9950" },
		{ 14400750u, 0, 1, "144.0075" },
		{ 14799375u, 0, 1, "147.99375 (narrow fits)" }, { 14800000u, 0, 0, "148.000 (the edge itself)" },
		{ 14800625u, 0, 0, "148.00625" },             { 15182000u, 0, 0, "151.820 (MURS)" },
		{ 2718500u, 0, 0, "27.185 (CB)" },            { 16255000u, 0, 0, "162.550 (NOAA)" },
		{ 22300000u, 0, 0, "223.000 (220 band)" },   { 42000000u, 0, 0, "420.000 (420-430: no)" },
		/* 1.25 m: no transmit path on this radio (stock V0.05 switches both PA paths off at 200-300 MHz): off */
		{ 21990000u, 0, 0, "219.900 (1.25 m: no)" },  { 22200000u, 0, 0, "222.000 (1.25 m: no)" },
		{ 22201250u, 0, 0, "222.0125 (1.25 m: no)" }, { 22350000u, 0, 0, "223.500 (1.25 m: no)" },
		{ 22498750u, 0, 0, "224.9875 (1.25 m: no)" }, { 22500000u, 0, 0, "225.000 (1.25 m: no)" },
		{ 42500000u, 0, 0, "425.000 (420-430: no)" }, { 42998750u, 0, 0, "429.9875" },
		{ 43000000u, 0, 0, "430.000 (the edge itself)" }, { 43000625u, 0, 1, "430.00625 (narrow fits)" },
		{ 43001250u, 1, 1, "430.0125 (wide fits)" },   { 44600625u, 1, 1, "446.00625" },
		{ 44998750u, 1, 1, "449.9875 (wide fits)" },   { 44999375u, 0, 1, "449.99375 (narrow fits)" },
		{ 45000000u, 0, 0, "450.000 (the edge itself)" }, { 45000625u, 0, 0, "450.00625" },
		{ 46254375u, 0, 0, "462.54375" },             { 46255000u, 1, 1, "462.5500 (GMRS 15)" },
		{ 46255625u, 0, 0, "462.55625 (off the raster)" }, { 46256250u, 1, 1, "462.5625 (GMRS 1)" },
		{ 46265000u, 1, 1, "462.6500 (GMRS 19)" },    { 46271250u, 1, 1, "462.7125 (GMRS 7)" },
		{ 46272500u, 1, 1, "462.7250 (GMRS 22)" },    { 46273750u, 0, 0, "462.7375" },
		{ 46500000u, 0, 0, "465.000" },               { 46754375u, 0, 0, "467.54375" },
		{ 46755000u, 1, 1, "467.5500 (repeater input)" }, { 46756250u, 0, 0, "467.5625 (GMRS 8: 0.5 W only)" },
		{ 46757500u, 1, 1, "467.5750 (repeater input)" }, { 46766250u, 0, 0, "467.6625 (GMRS 12)" },
		{ 46767500u, 1, 1, "467.6750 (repeater input)" }, { 46771250u, 0, 0, "467.7125 (GMRS 14)" },
		{ 46772500u, 1, 1, "467.7250 (repeater input)" }, { 46773750u, 0, 0, "467.7375" },
	};
	WxTune t;
	char b[96];

	/* (0.1.1 review S1) until the TX range is chosen (the first start's screen, app.c), nothing transmits, in any
	 * range; odd range values are Ham + GMRS, never Full */
	memset(&t, 0, sizeof t);
	t.rx = t.tx = 14652000u;
	t.squelch = 3;
	for (unsigned v = 0; v < 6; v++) {
		WR_SetTxRange((uint8_t)v);
		snprintf(b, sizeof b, "range not chosen, WR_SetTxRange(%u): 146.520 refused (Choose TX range)", v);
		CHECK(WR_TxRefusal(&t) && !strcmp(WR_TxRefusal(&t), "Choose TX range") && !WR_TxAllowed(14652000u, true)
		      && !WR_TxStart(&t) && !pa_on && !txon, b);
	}
	WR_SetTxRange(0xFF);
	CHECK(WR_TxRange() == TXRANGE_HAM, "WR_SetTxRange(0xFF): Ham + GMRS, not Full");
	WR_SetTxRange(3);
	CHECK(WR_TxRange() == TXRANGE_HAM, "WR_SetTxRange(3): Ham + GMRS, not Full");
	WR_SetTxRange(TXRANGE_HAM);
	WR_SetTxRangeChosen(true);                  /* the rest: chosen */

	for (unsigned i = 0; i < sizeof plan / sizeof plan[0]; i++) {
		snprintf(b, sizeof b, "plan wide: %s %s", plan[i].what, plan[i].w ? "yes" : "no");
		CHECK(WR_TxAllowed(plan[i].f, false) == plan[i].w, b);
		snprintf(b, sizeof b, "plan narrow: %s %s", plan[i].what, plan[i].n ? "yes" : "no");
		CHECK(WR_TxAllowed(plan[i].f, true) == plan[i].n, b);
	}
	/* the gate sees the bandwidth: 144.0100 narrow may send, wide may not */
	memset(&t, 0, sizeof t);
	t.rx = t.tx = 14401000u;
	t.narrow = true;
	CHECK(WR_TxRefusal(&t) == 0, "refusal: 144.0100 narrow sends");
	t.rx = t.tx = 14400700u;
	CHECK(WR_TxRefusal(&t) == 0, "refusal: 144.0070 narrow sends");
	t.narrow = false;
	CHECK(WR_TxRefusal(&t) != 0, "refusal: 144.0070 wide does not (its channel would reach under 144)");
	t.rx = 14739000u;
	t.tx = 14799000u;
	CHECK(WR_TxRefusal(&t) == 0, "refusal: the repeater pair 147.390 / 147.990 wide sends (1.0.4)");
	/* the calibration's PA value: 0 (none) and 0xFF (erased) are refused inside the plan; TX doesn't start */
	t.rx = t.tx = 14652000u;
	pa_force = 0;
	CHECK(WR_TxRefusal(&t) != 0 && !WR_TxStart(&t) && !pa_on && !txon, "refusal: PA calibration 0 on 146.520: no TX");
	pa_force = 0xFF;
	CHECK(WR_TxRefusal(&t) != 0 && !WR_TxStart(&t) && !pa_on && !txon, "refusal: PA calibration 0xFF (erased): no TX");
	pa_force = 0x40;
	CHECK(WR_TxRefusal(&t) == 0, "refusal: none with a PA value");
	/* 1.25 m: refused even with a PA value (a radio's calibration has a 200 MHz row): no transmit path there */
	t.rx = t.tx = 22350000u;
	t.narrow = true;
	CHECK(WR_TxRefusal(&t) != 0 && !WR_TxStart(&t) && !pa_on && !txon, "refusal: 223.500 narrow with a PA value: no TX");
	t.narrow = false;
	pa_force = -1;
	/* Tools: reverse and talkaround change what is sent, and the gate checks the result */
	t.rx = 14700000u; t.tx = 14760000u;                 /* a repeater: hear 147.000, send 147.600 */
	WR_TxMode(&t, true, false);
	CHECK(t.rx == 14760000u && t.tx == 14700000u && WR_TxRefusal(&t) == 0, "reverse: repeater 147.000 +0.6: hear 147.600, send 147.000");
	t.rx = 14700000u; t.tx = 14760000u;
	WR_TxMode(&t, false, true);
	CHECK(t.rx == 14700000u && t.tx == 14700000u && WR_TxRefusal(&t) == 0, "talkaround: send 147.000");
	t.rx = 46267500u; t.tx = 46767500u;                 /* GMRS 20 through a repeater */
	WR_TxMode(&t, true, false);
	CHECK(t.tx == 46267500u && WR_TxRefusal(&t) == 0, "reverse: GMRS repeater: send 462.675 (a GMRS channel)");
	t.rx = 15182000u; t.tx = 14652000u;                 /* odd split: hear 151.820, send 146.520 */
	CHECK(WR_TxRefusal(&t) == 0, "split 151.820 / 146.520 sends on 146.520");
	WR_TxMode(&t, true, false);
	CHECK(t.tx == 15182000u && WR_TxRefusal(&t) != 0 && !WR_TxStart(&t), "reverse: would send 151.820: refused");
	t.rx = 15182000u; t.tx = 14652000u;
	WR_TxMode(&t, false, true);
	CHECK(t.tx == 15182000u && WR_TxRefusal(&t) != 0 && !WR_TxStart(&t), "talkaround: would send 151.820: refused");
	t.rx = 46256250u; t.tx = 46756250u;                 /* hear GMRS 1, send 467.5625 (channel 8): refused */
	CHECK(WR_TxRefusal(&t) != 0, "467.5625 (GMRS 8) as a split: refused");
	WR_TxMode(&t, false, true);
	CHECK(t.tx == 46256250u && WR_TxRefusal(&t) == 0, "talkaround onto GMRS 1: sends 462.5625");
	t.rx = 16255000u; t.tx = 0;                         /* receive only stays so */
	WR_TxMode(&t, true, true);
	CHECK(t.tx == 0 && t.rx == 16255000u && WR_TxRefusal(&t) != 0, "reverse / talkaround: a receive-only side stays so");
	t.rx = 14652000u; t.tx = 14652000u;                 /* simplex: nothing to change */
	WR_TxMode(&t, true, false);
	CHECK(t.rx == 14652000u && t.tx == 14652000u, "reverse: simplex unchanged");
	t.narrow = false;
	memset(&t, 0, sizeof t);
	t.rx = t.tx = 14652000u;
	t.squelch = 3;
	CHECK(WR_TxRefusal(&t) == 0, "refusal: none on 146.520 with calibration");
	t.am = true;
	CHECK(WR_TxRefusal(&t) != 0, "refusal: AM");
	t.am = false;
	t.tx = 0;
	CHECK(WR_TxRefusal(&t) != 0, "refusal: receive-only");
	t.tx = 44600625u;
	calib = false;
	CHECK(WR_TxRefusal(&t) != 0, "refusal: no calibration");
	calib = true;
	t.tx = 46256250u;
	CHECK(WR_TxRefusal(&t) == 0, "refusal: none on GMRS 1 (calibrated)");
	t.tx = 22300000u;
	CHECK(WR_TxRefusal(&t) != 0, "refusal: 223.000 (no path, not in the plan)");
	t.tx = 46756250u;
	CHECK(WR_TxRefusal(&t) != 0, "refusal: 467.5625 (GMRS 8)");
	t.tx = 42500000u;
	CHECK(WR_TxRefusal(&t) != 0, "refusal: 425.000");

	/* transmit and back */
	t.tx = 14652000u;
	WR_Init();
	WR_Tune(&t);
	CHECK(WR_TxStart(&t) && txon && pa_on && led_tx && (reg[0x33] & 0x08) && !(reg[0x33] & 0x10), "TX on 146.520: VHF path, PA on, LED");
	WR_TxEnd();
	CHECK(!txon && !pa_on && !led_tx && !(reg[0x33] & 0x18), "TX end: PA off, TX paths off, receive again");
	t.tx = 15182000u;
	CHECK(!WR_TxStart(&t) && !pa_on, "no TX start outside the plan");
	t.tx = 46756250u;
	CHECK(!WR_TxStart(&t) && !pa_on, "no TX start on GMRS 8");

	/* Factory squelch: three looks to open, the tail cut, 15 looks to close */
	gWxSqKind = SQ_FACTORY;
	t.tx = t.rx;
	WR_Tune(&t);
	ticks(4);                      /* the settle */
	sq_bit = true; rssi = 180;
	ticks(2);
	CHECK(!WR_Open(), "factory: not open after 2 looks");
	ticks(1);
	CHECK(WR_Open() && (amp & 1) && led_rx, "factory: open after 3 looks, speaker and green LED on");
	sq_bit = false; rssi = 60;
	ticks(3);
	CHECK(WR_Open() && !(amp & 1), "factory: tail: audio cut after 30 ms of the signal gone, still open");
	ticks(12);
	CHECK(!WR_Open() && !led_rx, "factory: closed after 150 ms");
	/* a dip: 2 looks gone and back: never cut */
	sq_bit = true; rssi = 180; ticks(5);
	sq_bit = false; rssi = 170; ticks(2);
	sq_bit = true; ticks(1);
	CHECK(WR_Open() && (amp & 1), "factory: a short dip in a strong signal is not cut");
	sq_bit = false; rssi = 60; ticks(20);

	/* 1.0 (testers): loud speech reads as noise to the chip and shut a full signal */
	sq_bit = true; rssi = 180; ticks(5);
	{
		int cut = 0;
		for (int i = 0; i < 40; i++) {        /* syllables: 300 ms loud, 100 ms not */
			sq_bit = false; for (int k = 0; k < 30; k++) { ticks(1); cut += !WR_Open() || !(amp & 1); }
			sq_bit = true; for (int k = 0; k < 10; k++) { ticks(1); cut += !WR_Open() || !(amp & 1); }
		}
		CHECK(!cut, "1.0 loud speech on a strong signal: 16 s without a cut");
		sq_bit = false; ticks(90); CHECK(WR_Open(), "1.0 0.9 s of it in one go: still heard");
		ticks(40); CHECK(!WR_Open(), "1.0 past 1 s with the chip shut all along: closes (never stuck open)");
	}
	rssi = 60; ticks(20); sq_bit = true; rssi = 180; ticks(5);
	sq_bit = false; ticks(20); rssi = 60; ticks(4);
	CHECK(!(amp & 1), "1.0 the station stops during it: the sound is cut in 40 ms, no noise burst");
	ticks(14); CHECK(!WR_Open(), "1.0 and the squelch shuts 150 ms on");
	sq_bit = true; rssi = 105; ticks(5);
	sq_bit = false; ticks(17); CHECK(!WR_Open(), "1.0 a weak signal (under -105 dBm): the chip decides, as before");
	rssi = 60; ticks(20);
	/* tone squelch: a carrier without the tone stays closed; with it, opens */
	t.rx_tone = 1000;              /* 100.0 Hz */
	WR_Tune(&t);
	ticks(4);
	sq_bit = true; rssi = 180; tone_heard = false;
	ticks(10);
	CHECK(!WR_Open(), "tone: a carrier without our tone stays closed");
	tone_heard = true;
	ticks(4);
	CHECK(!WR_Open(), "0.1.5 tone: 40 ms of a tone isn't enough (a beep or a noise burst can show one that long)");
	ticks(7);
	CHECK(WR_Open(), "0.1.5 tone: opens once the tone has been heard 100 ms");
	tone_heard = false;
	ticks(21);
	CHECK(!WR_Open(), "tone: closes 200 ms after the tone goes");
	sq_bit = false; rssi = 60; ticks(20);
	/* 0.1.5: the other station's tail (55 Hz, bit 11) shuts at once: its noise burst and end beep not played */
	sq_bit = true; rssi = 180; tone_heard = true; ticks(12);
	CHECK(WR_Open(), "0.1.5 tone: open on the right tone");
	tail_bits = 0x0800; ticks(1);
	CHECK(!WR_Open() && !(amp & 1), "0.1.5 tone: the 55 Hz tail shuts at once");
	tail_bits = 0; tone_heard = false; ticks(2);
	CHECK(!WR_Open(), "0.1.5 tone: stays shut while the carrier is still there");
	/* 0.1.7: the decoder is set once at the tune and left alone, as stock does (0.1.5 set it again after every signal) */
	{
		int before = css_sets;
		sq_bit = false; rssi = 60; ticks(4);
		sq_bit = true; rssi = 180; ticks(4);
		sq_bit = false; rssi = 60; ticks(4);
		CHECK(css_sets == before, "0.1.7 tone: the decoder isn't touched while receiving");
	}
	/* 0.1.7: squelch 0 with a tone asks for the tone (it was open to everything) */
	{
		uint8_t sq = t.squelch;
		uint16_t r0, tn;
		t.squelch = 0; WR_Tune(&t); ticks(4);
		sq_bit = true; rssi = 180; tone_heard = false; ticks(30);
		CHECK(!WR_Open() && !(amp & 1), "0.1.7 squelch 0 with a tone: a signal without it stays shut");
		CHECK((WR_ToneWhy(&r0, &tn) & 0x7Au) == 0 && tn == 1000, "0.1.7 the live line: a signal, not our tone, shut");
		tone_heard = true; ticks(12);
		CHECK(WR_Open(), "0.1.7 squelch 0 with a tone: the right one opens");
		CHECK((WR_ToneWhy(&r0, &tn) & 0x7Au) == 0x0Au, "0.1.7 the live line: the right tone, open");
		tone_heard = false; ticks(21);
		CHECK(!WR_Open(), "0.1.7 squelch 0 with a tone: shuts when it goes");
		WR_Monitor(true); CHECK(WR_Open(), "0.1.7 ... the monitor still hears all");
		WR_Monitor(false); CHECK(!WR_Open(), "0.1.7 ... and shuts again");
		t.rx_tone = 0; WR_Tune(&t); ticks(6);
		CHECK(WR_Open(), "0.1.7 squelch 0 without a tone: open, as before");
		t.squelch = sq; t.rx_tone = 1000; WR_Tune(&t); ticks(4);
		sq_bit = false; rssi = 60; ticks(20);
	}
	/* a short false tone reading as a carrier drops: no blip */
	sq_bit = true; rssi = 180; tone_heard = false; ticks(5);
	tone_heard = true; ticks(5); tone_heard = false; ticks(3);
	CHECK(!WR_Open(), "0.1.5 tone: 50 ms of a tone in a wrong-tone signal (a beep, its tail) doesn't open");
	sq_bit = false; rssi = 60; ticks(20);
	/* DCS: a whole code word (171 ms) before it opens */
	t.rx_tone = 1;                 /* D023N (the first in the list) */
	if (TONE_Kind(t.rx_tone) == TONE_DCS_N || TONE_Kind(t.rx_tone) == TONE_DCS_I) {
		WR_Tune(&t); ticks(4);
		sq_bit = true; rssi = 180; tone_heard = true; ticks(15);
		CHECK(!WR_Open(), "0.1.5 DCS: 150 ms of the code isn't enough (a word is 171 ms)");
		ticks(4);
		CHECK(WR_Open(), "0.1.5 DCS: opens after 180 ms");
		tail_bits = 0x0400; ticks(1);
		CHECK(!WR_Open(), "0.1.5 DCS: the turn-off code shuts at once");
		tail_bits = 0; sq_bit = false; tone_heard = false; rssi = 60; ticks(20);
	} else
		CHECK(0, "0.1.5 DCS: the test's code form");
	t.rx_tone = 0;

	/* Classic: the reading against 78 + 12 x level (114 at level 3) */
	gWxSqKind = SQ_CLASSIC;
	WR_Tune(&t);
	ticks(4);
	rssi = 110; ticks(5);
	CHECK(!WR_Open(), "classic: 110 under 114 stays closed");
	rssi = 120; ticks(2);
	CHECK(WR_Open(), "classic: 120 opens after 2 looks");
	rssi = 108; ticks(8);
	CHECK(WR_Open(), "classic: 108 holds (8 under the level)");
	rssi = 100; ticks(6);
	CHECK(!WR_Open(), "classic: 100 closes after 6 looks");

	/* monitor */
	WR_Monitor(true);
	CHECK(WR_Open(), "monitor opens");
	WR_Monitor(false);
	CHECK(!WR_Open(), "monitor off closes");

	/* 0.1.1: TX range. Ham + GMRS (all of the above ran in it: radio.c's own default), Listen only, Full (the factory
	 * limits at 0xF230: sample bytes in its format, BCD MHz pairs at 1-4, 6-9, 11-14, 17-20: 136-174, 400-520,
	 * 220-260, 350-355); every range keeps the transmit paths, AM, the PA calibration and the whole channel inside */
	{
		static const uint8_t LIM[21] = { 0x01, 0x01, 0x36, 0x01, 0x74, 0x01, 0x04, 0x00, 0x05, 0x20, 0x01,
		                                 0x02, 0x20, 0x02, 0x60, 0x00, 0x01, 0x03, 0x50, 0x03, 0x55 };
		static const struct { uint32_t f; bool narrow, ok; const char *why, *what; } full[] = {
			{ 13600000u, false, false, "No TX here", "136.000 (the edge itself)" },
			{ 13600625u, true,  true,  0,            "136.00625 narrow (the channel inside)" },
			{ 13600625u, false, false, "No TX here", "136.00625 wide (its channel would reach under 136)" },
			{ 13601250u, false, true,  0,            "136.0125 wide" },
			{ 14652000u, false, true,  0,            "146.520 (2 m)" },
			{ 15182000u, false, true,  0,            "151.820 (MURS: Full sends there)" },
			{ 16255000u, false, true,  0,            "162.550" },
			{ 17398750u, false, true,  0,            "173.9875 wide" },
			{ 17400000u, false, false, "No TX here", "174.000 (the edge itself)" },
			{ 17500000u, false, false, "No TX here", "175.000" },
			{ 11810000u, false, false, "No TX here", "118.100 FM (outside the limits; no path either)" },
			{ 2718500u,  false, false, "No TX here", "27.185 (CB)" },
			{ 22350000u, true,  false, "No TX path", "223.500 (inside 220-260: no transmit path)" },
			{ 25000000u, true,  false, "No TX path", "250.000 (inside 220-260: no transmit path)" },
			{ 35200000u, true,  false, "No TX path", "352.000 (inside 350-355: no transmit path)" },
			{ 39999375u, true,  false, "No TX here", "399.99375" },
			{ 40000625u, true,  true,  0,            "400.00625 narrow" },
			{ 42500000u, false, true,  0,            "425.000 (Line A only in Ham + GMRS)" },
			{ 46256250u, true,  true,  0,            "462.5625 (GMRS 1)" },
			{ 46756250u, true,  true,  0,            "467.5625 (GMRS 8: only Ham + GMRS leaves 8-14 out)" },
			{ 51998750u, false, true,  0,            "519.9875 wide" },
			{ 52000000u, false, false, "No TX here", "520.000 (the edge itself)" },
			{ 60000000u, false, false, "No TX here", "600.000" },
		};
		WxTune u;
		const char *r;
		memset(&u, 0, sizeof u);
		u.squelch = 3;
		WR_SetFactoryLimits(LIM);
		{
			uint32_t lo, hi;
			CHECK(WR_FactoryLimit(0, &lo, &hi) && lo == 13600000u && hi == 17400000u && WR_FactoryLimit(1, &lo, &hi)
			      && lo == 40000000u && hi == 52000000u && WR_FactoryLimit(3, &lo, &hi) && lo == 35000000u
			      && !WR_FactoryLimit(4, &lo, &hi), "factory limits: the four BCD pairs read");
		}
		CHECK(WR_TxRange() == TXRANGE_HAM, "radio.c's own default before app.c sets one: Ham + GMRS");
		WR_SetTxRange(TXRANGE_FULL);
		pa_force = 0x40;                               /* a PA value everywhere: the limits and paths decide */
		for (unsigned i = 0; i < sizeof full / sizeof full[0]; i++) {
			u.rx = u.tx = full[i].f;
			u.narrow = full[i].narrow;
			r = WR_TxRefusal(&u);
			snprintf(b, sizeof b, "Full: %s %s (%s)", full[i].what, full[i].ok ? "sends" : "refused", r ? r : "-");
			CHECK(full[i].ok ? r == 0 : (r && !strcmp(r, full[i].why)), b);
		}
		u.narrow = false;
		u.rx = u.tx = 11810000u;
		u.am = true;
		r = WR_TxRefusal(&u);
		CHECK(r && !strcmp(r, "No TX in AM"), "Full: 118.100 AM (the airband): never");
		u.am = false;
		u.rx = u.tx = 14652000u;
		pa_force = 0;
		r = WR_TxRefusal(&u);
		CHECK(r && !strcmp(r, "Not calibrated") && !WR_TxStart(&u) && !pa_on && !txon, "Full: PA value 0: no TX");
		pa_force = 0xFF;
		CHECK(WR_TxRefusal(&u) != 0 && !WR_TxStart(&u), "Full: PA value 0xFF (erased): no TX");
		pa_force = 0x40;
		calib = false;
		CHECK(WR_TxRefusal(&u) != 0, "Full: no calibration: no TX");
		calib = true;
		u.tx = 0;
		CHECK(WR_TxRefusal(&u) != 0, "Full: a receive-only side stays so");
		u.tx = 14652000u;
		/* Listen only: nothing, anywhere */
		WR_SetTxRange(TXRANGE_LISTEN);
		{
			static const uint32_t any[] = { 14652000u, 44600625u, 46256250u, 15182000u };
			for (unsigned i = 0; i < sizeof any / sizeof any[0]; i++) {
				u.rx = u.tx = any[i];
				r = WR_TxRefusal(&u);
				snprintf(b, sizeof b, "Listen only: %lu refused (%s)", (unsigned long)any[i], r ? r : "-");
				CHECK(r && !strcmp(r, "Listen only") && !WR_TxAllowed(any[i], true) && !WR_TxStart(&u), b);
			}
		}
		/* back to Ham + GMRS: the plan again (MURS, Line A and GMRS 8 refused) */
		WR_SetTxRange(TXRANGE_HAM);
		u.rx = u.tx = 15182000u;
		CHECK(WR_TxRefusal(&u) != 0, "Ham + GMRS: 151.820 refused");
		u.rx = u.tx = 42500000u;
		CHECK(WR_TxRefusal(&u) != 0, "Ham + GMRS: 425.000 (Line A) refused");
		u.rx = u.tx = 46756250u;
		u.narrow = true;
		CHECK(WR_TxRefusal(&u) != 0, "Ham + GMRS: 467.5625 (GMRS 8) refused");
		u.rx = u.tx = 14652000u;
		u.narrow = false;
		CHECK(WR_TxRefusal(&u) == 0, "Ham + GMRS: 146.520 sends");
		/* Full with no valid factory limits (erased): the Ham + GMRS plan */
		{
			uint8_t ff[21];
			memset(ff, 0xFF, sizeof ff);
			WR_SetFactoryLimits(ff);
			WR_SetTxRange(TXRANGE_FULL);
			u.rx = u.tx = 15182000u;
			CHECK(WR_TxRefusal(&u) != 0, "Full, no factory limits: 151.820 refused (the Ham + GMRS plan)");
			u.rx = u.tx = 14652000u;
			CHECK(WR_TxRefusal(&u) == 0, "Full, no factory limits: 146.520 sends");
			WR_SetTxRange(TXRANGE_HAM);
		}
		/* (0.1.1, the review's B1) a split that wrapped below 0 Hz (a VFO with shift - and an offset at or above its
		 * frequency: app.c's side_tune now makes it receive only, and the gate refuses it anyway), a frequency above
		 * the chip's 1300 MHz, and the edges compared without f + half (which wrapped) */
		{
			static const struct { uint32_t f; const char *what; } wrap[] = {
				{ 1999500u - 2000000u, "19.995 shift - 20.000 (wraps to 42,949.66 MHz)" },
				{ 4999000u - 5000000u, "49.990 shift - 50.000" },
				{ 1800000u - 1800010u, "18.000 shift - 18.0001" },
				{ 0xFFFFFFFFu, "0xFFFFFFFF" },
				{ 130000001u, "1300.00001 MHz" },
				{ 1799999u, "17.99999 MHz" },
			};
			static const uint8_t ALL[21] = { 0, 0x00, 0x18, 0x13, 0x00, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0xFF, 0xFF, 0xFF,
			                                 0xFF, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF };   /* 18-1300 MHz */
			static const uint8_t RANGES[3] = { TXRANGE_HAM, TXRANGE_FULL, TXRANGE_LISTEN };
			pa_force = 0x40;
			for (unsigned k = 0; k < 2; k++) {
				WR_SetFactoryLimits(k ? ALL : LIM);
				for (unsigned m = 0; m < 3; m++) {
					WR_SetTxRange(RANGES[m]);
					for (unsigned i = 0; i < sizeof wrap / sizeof wrap[0]; i++)
						for (unsigned n = 0; n < 2; n++) {
							u.rx = 1999500u;
							u.tx = wrap[i].f;
							u.narrow = n;
							r = WR_TxRefusal(&u);
							snprintf(b, sizeof b, "wrap: %s, range %u, limits %s, %s: refused (%s)", wrap[i].what,
							         RANGES[m], k ? "18-1300" : "136-174/400-520", n ? "narrow" : "wide", r ? r : "-");
							CHECK(r && !WR_TxAllowed(wrap[i].f, n) && !WR_TxStart(&u) && !pa_on && !txon, b);
						}
				}
			}
			WR_SetFactoryLimits(LIM);
			WR_SetTxRange(TXRANGE_HAM);
			CHECK(!WR_TxAllowed(14800000u - 625u + 1u, true) && WR_TxAllowed(14800000u - 625u, true)
			      && !WR_TxAllowed(14400000u + 799u, false) && WR_TxAllowed(14400000u + 800u, false),
			      "Ham + GMRS: the band edges exact (148.000 - half, 144.000 + half)");
			u.rx = u.tx = 14652000u;
			u.narrow = false;
		}
		/* (0.1.1, the review's S2) Full never trusts 0xF230 alone: whatever it says, a transmission goes only through
		 * the transmit paths, 136-174 and 400-520 MHz (stock's), the whole channel inside, with the PA value from the
		 * calibration's own tables. Limits of 400-1300 / 136-174 MHz and of 18-1300 MHz, and a PA value everywhere
		 * (what Open UV-5R Mini's CALIB_PaBias gives past its tables): nothing above 520 or at 174-400 MHz sends,
		 * 750, 869, 1030, 1090, 1296 MHz, nor 902 / 1240 (33 cm, 23 cm: TEXT sends only through this gate, so it
		 * can't send there either, with or without a call sign); the path edges hold with the channel's width. Every
		 * range refuses 200-300 MHz; Ham + GMRS is unchanged. */
		{
			static const uint8_t HI[21] = { 0x01, 0x04, 0x00, 0x13, 0x00, 0x01, 0x01, 0x36, 0x01, 0x74, 0x01, 0xFF,
			                                0xFF, 0xFF, 0xFF, 0x00, 0x01, 0xFF, 0xFF, 0xFF, 0xFF };   /* 400-1300, 136-174 */
			static const uint8_t ALL18[21] = { 0, 0x00, 0x18, 0x13, 0x00, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0xFF, 0xFF,
			                                   0xFF, 0xFF, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF };   /* 18-1300 */
			static const struct { uint32_t f; bool narrow, ok; const char *what; } cap[] = {
				{ 75000000u,  false, false, "750.000" },      { 86900000u,  false, false, "869.000" },
				{ 103000000u, false, false, "1030.000" },     { 109000000u, false, false, "1090.000" },
				{ 129600000u, false, false, "1296.000" },     { 90200000u,  false, false, "902.000 (33 cm)" },
				{ 124000000u, false, false, "1240.000 (23 cm)" }, { 53000000u, true, false, "530.000" },
				{ 52500000u,  true,  false, "525.000 (the PA table's 520 row, past the path)" },
				{ 52000625u,  true,  false, "520.00625" },    { 52000000u,  true,  false, "520.000 (the edge)" },
				{ 51999375u,  true,  true,  "519.99375 narrow" }, { 51999375u, false, false, "519.99375 wide" },
				{ 51998750u,  false, true,  "519.9875 wide" },  { 40000000u, true, false, "400.000 (the edge)" },
				{ 40000625u,  true,  true,  "400.00625 narrow" }, { 39999375u, true, false, "399.99375" },
				{ 13600000u,  false, false, "136.000 (the edge)" }, { 13600625u, true, true, "136.00625 narrow" },
				{ 17399375u,  true,  true,  "173.99375 narrow" }, { 17398750u, false, true, "173.9875 wide" },
				{ 17400000u,  true,  false, "174.000 (the edge)" }, { 17500000u, false, false, "175.000" },
				{ 17800000u,  false, false, "178.000" },       { 19990000u, false, false, "199.900" },
				{ 22350000u,  true,  false, "223.500" },       { 25000000u, true,  false, "250.000" },
				{ 35000000u,  true,  false, "350.000" },       { 14652000u, false, true,  "146.520" },
				{ 44600000u,  false, true,  "446.000" },       { 46256250u, true,  true,  "462.5625" },
			};
			pa_force = 0x40;
			for (unsigned k = 0; k < 2; k++) {
				WR_SetFactoryLimits(k ? ALL18 : HI);
				WR_SetTxRange(TXRANGE_FULL);
				for (unsigned i = 0; i < sizeof cap / sizeof cap[0]; i++) {
					u.rx = u.tx = cap[i].f;
					u.narrow = cap[i].narrow;
					r = WR_TxRefusal(&u);
					snprintf(b, sizeof b, "S2: Full, limits %s, %s %s: %s (%s)", k ? "18-1300" : "400-1300/136-174",
					         cap[i].what, cap[i].narrow ? "narrow" : "wide", cap[i].ok ? "sends" : "refused", r ? r : "-");
					if (cap[i].ok)
						CHECK(r == 0 && WR_TxAllowed(cap[i].f, cap[i].narrow), b);
					else
						CHECK(r && !WR_TxAllowed(cap[i].f, cap[i].narrow) && !WR_TxStart(&u) && !pa_on && !txon, b);
				}
				{   /* what Settings > TX bands shows: each pair cut to its path; a pair with none says so */
					uint32_t lo, hi;
					CHECK(WR_FactoryLimit(0, &lo, &hi) && WR_TxCap(&lo, &hi) && lo == (k ? 13600000u : 40000000u)
					      && hi == (k ? 17400000u : 52000000u), k ? "S2: TX bands: 18-1300 shows as 136-174"
					                                             : "S2: TX bands: 400-1300 shows as 400-520");
				}
			}
			{
				uint32_t lo = 22000000u, hi = 26000000u, lo2 = 35000000u, hi2 = 35500000u;
				CHECK(!WR_TxCap(&lo, &hi) && !WR_TxCap(&lo2, &hi2), "S2: 220-260 and 350-355 have no transmit path");
			}
			for (unsigned m = 0; m < 3; m++) {   /* 200-300 MHz: never, in any range */
				static const uint8_t RG[3] = { TXRANGE_HAM, TXRANGE_FULL, TXRANGE_LISTEN };
				WR_SetTxRange(RG[m]);
				for (uint32_t f = 20000000u; f <= 30000000u; f += 125000u) {
					u.rx = u.tx = f;
					u.narrow = true;
					if (WR_TxRefusal(&u) == 0 || WR_TxAllowed(f, true)) {
						snprintf(b, sizeof b, "S2: %lu sends in range %u", (unsigned long)f, RG[m]);
						CHECK(0, b);
					}
				}
			}
			CHECK(1, "S2: 200-300 MHz refused in every range, every 1.25 MHz, with 18-1300 MHz limits");
			WR_SetFactoryLimits(HI);
			WR_SetTxRange(TXRANGE_HAM);   /* Ham + GMRS unchanged whatever 0xF230 says */
			{
				static const struct { uint32_t f; bool narrow, ok; } ham[] = {
					{ 14652000u, false, true }, { 15182000u, false, false }, { 44600000u, false, true },
					{ 42500000u, false, false }, { 46256250u, true, true }, { 46756250u, true, false },
					{ 46772500u, false, true }, { 75000000u, false, false },
				};
				for (unsigned i = 0; i < sizeof ham / sizeof ham[0]; i++) {
					u.rx = u.tx = ham[i].f;
					u.narrow = ham[i].narrow;
					r = WR_TxRefusal(&u);
					snprintf(b, sizeof b, "S2: Ham + GMRS with 400-1300 limits: %lu %s", (unsigned long)ham[i].f,
					         ham[i].ok ? "sends" : "refused");
					CHECK(ham[i].ok ? r == 0 : r != 0, b);
				}
			}
			WR_SetFactoryLimits(LIM);
			u.rx = u.tx = 14652000u;
			u.narrow = false;
		}
		pa_force = -1;
		WR_TxEnd();
	}

	/* 0.1.1: the roger's tone (WR_TxTone): only while sending; tone 1 on with the microphone out; off again, and off
	 * with the PA when a transmission ends with it still on */
	{
		WxTune u;
		memset(&u, 0, sizeof u);
		u.rx = u.tx = 14652000u;
		u.squelch = 3;
		reg[0x70] = reg[0x71] = 0;
		WR_TxTone(1200);
		CHECK(reg[0x70] == 0 && reg[0x71] == 0, "roger tone: nothing while not sending");
		CHECK(WR_TxStart(&u), "roger tone: TX starts");
		WR_TxTone(1200);
		CHECK(reg[0x70] == 0xBC00 && reg[0x71] == BK4819_ToneWord(1200) && reg[0x30] == 0xC3FA,
		      "roger tone: 1200 Hz on tone 1, the microphone out");
		WR_TxTone(1600);
		CHECK(reg[0x71] == BK4819_ToneWord(1600), "roger tone: 1600 Hz");
		WR_TxTone(0);
		CHECK(reg[0x70] == 0 && reg[0x71] == 0 && reg[0x30] == 0xC1FE, "roger tone: off, the microphone back");
		WR_TxTone(1200);
		WR_TxEnd();
		CHECK(reg[0x70] == 0 && reg[0x71] == 0 && !pa_on, "roger tone: a transmission ended with it on: tone and PA off");
	}

	/* 0.1.1: Mic gain 1-5 around the calibration's own (20 here): two of the chip's steps a level, within its 6 bits */
	{
		static const struct { uint8_t level; int want; } mic[] = { { 3, 20 }, { 1, 16 }, { 2, 18 }, { 4, 22 }, { 5, 24 }, { 0, 20 }, { 9, 20 } };
		WxTune u;
		memset(&u, 0, sizeof u);
		u.rx = u.tx = 14652000u;
		u.squelch = 3;
		for (unsigned i = 0; i < sizeof mic / sizeof mic[0]; i++) {
			WR_SetMic(mic[i].level);
			mic_set = -1;
			CHECK(WR_TxStart(&u), "mic: TX starts");
			snprintf(b, sizeof b, "mic gain level %u: the chip's gain %d (want %d)", mic[i].level, mic_set, mic[i].want);
			CHECK(mic_set == mic[i].want, b);
			WR_TxEnd();
		}
		WR_SetMic(3);
	}

	/* 0.1.1: a frequency typed on home (whole kHz) onto the 5 or the 6.25 kHz grid, the nearer (a tie: 6.25), util.c
	 * wx_snap_entry (ui.c entry_commit); then the transmit gate, unchanged, on what it became */
	{
		static const struct { uint32_t typed, want; int gate; const char *what; } snap[] = {
			{ 46256200u, 46256250u, 1, "462562 -> 462.5625 (GMRS 1): the gate lets it send" },
			{ 46258700u, 46258750u, 1, "462587 -> 462.5875 (GMRS 2): the gate lets it send" },
			{ 46256000u, 46256000u, 0, "462560 -> 462.5600 (on the 5 kHz grid, off the GMRS raster): refused" },
			{ 46756200u, 46756250u, 0, "467562 -> 467.5625 (GMRS 8): the gate still refuses it" },
			{ 46755000u, 46755000u, 1, "467550 -> 467.5500 (a repeater input) stays" },
			{ 44600600u, 44600625u, 1, "446006 -> 446.00625" },
			{ 14652000u, 14652000u, 1, "146520 -> 146.520 stays" },
			{ 14523000u, 14523000u, 1, "145230 -> 145.230 stays" },
			{ 16255000u, 16255000u, 0, "162550 -> 162.550 (NOAA) stays, receive only" },
			{ 14652100u, 14652000u, 1, "146521 -> 146.520 (5 kHz nearer)" },
			{ 14652300u, 14652500u, 1, "146523 -> 146.525 (on both grids)" },
			{ 14651900u, 14651875u, 1, "146519 -> 146.51875 (6.25 kHz nearer)" },
			{ 46271200u, 46271250u, 1, "462712 -> 462.7125 (GMRS 7)" },
			{ 46256125u, 46256250u, 1, "a tie: 462.56125 is 125 Hz from 462.560 and from 462.5625: 6.25 kHz" },
		};
		uint32_t f;
		memset(&t, 0, sizeof t);
		t.squelch = 3;
		t.narrow = true;
		for (unsigned i = 0; i < sizeof snap / sizeof snap[0]; i++) {
			f = wx_snap_entry(snap[i].typed);
			snprintf(b, sizeof b, "snap: %s (got %lu)", snap[i].what, (unsigned long)f);
			CHECK(f == snap[i].want, b);
			t.rx = t.tx = f;
			snprintf(b, sizeof b, "snap then gate: %s", snap[i].what);
			CHECK((WR_TxRefusal(&t) == 0) == (snap[i].gate != 0), b);
		}
		/* seven digits typed (100 Hz): as typed, or onto 6.25 kHz within 50 Hz (wx_snap_fine) */
		{
			static const struct { uint32_t typed, want; const char *what; } fine[] = {
				{ 46256250u, 46256250u, "4625625 -> 462.5625 (GMRS 1)" },
				{ 44600620u, 44600625u, "4460062 -> 446.00625" },
				{ 44600630u, 44600625u, "4460063 -> 446.00625" },
				{ 44601870u, 44601875u, "4460187 -> 446.01875" },
				{ 14652250u, 14652250u, "1465225 stays 146.5225 (a 2.5 kHz point)" },
				{ 14652000u, 14652000u, "1465200 stays 146.5200" },
				{ 12345670u, 12345670u, "1234567 stays 123.4567" },
				{ 46256200u, 46256200u, "4625620 stays 462.5620 (500 Hz from a 6.25 kHz point)" },
				{ 44612500u, 44612500u, "4461250 stays 446.1250 (on the grid)" },
				{ 99999950u, 99999950u, "9999995 stays 999.9995 (1000.000 is past the top: review N8)" },
				{ 99999990u, 99999990u, "9999999 stays 999.9999" },
			};
			for (unsigned i = 0; i < sizeof fine / sizeof fine[0]; i++) {
				f = wx_snap_fine(fine[i].typed);
				snprintf(b, sizeof b, "seven digits: %s (got %lu)", fine[i].what, (unsigned long)f);
				CHECK(f == fine[i].want, b);
			}
		}
		/* ties in general: wherever the two grids are equally near, 6.25 kHz; every result on one of the grids, and
		 * never more than 2.5 kHz away */
		{
			int bad = 0;
			int top = 0;
			for (uint32_t v = 1800000u; v <= 99999900u; v += 100u) {
				uint32_t s5 = (v + 250u) / 500u * 500u, s6 = (v + 312u) / 625u * 625u, r = wx_snap_entry(v);
				uint32_t d5 = s5 > v ? s5 - v : v - s5, d6 = s6 > v ? s6 - v : v - s6, dr = r > v ? r - v : v - r;
				if ((d6 <= d5 ? s6 : s5) > WX_FREQ_REC_TOP) {   /* the nearer point is past 999.99999 MHz: as typed (N8) */
					top++;
					if (r != v)
						bad++;
					continue;
				}
				if ((r % 500u && r % 625u) || dr > 250u || dr > (d5 < d6 ? d5 : d6) || (d5 == d6 && r != s6))
					bad++;
			}
			CHECK(!bad && top == 2, "snap: every typed kHz from 18 to 999.999 MHz lands on a grid, the nearer, ties on "
			                        "6.25 kHz; 999.998 and 999.999, whose nearer point is 1000.000 MHz, stay as typed "
			                        "(review N8)");
			CHECK(wx_snap_entry(99999900u) == 99999900u && wx_snap_entry(99999000u) == 99999000u
			      && wx_snap_entry(99999600u) == 99999500u,
			      "snap: 999999 # is 999.999 MHz, inside the range (review N8); 999.999 / 999.996 as before");
		}
	}
	/* 0.2.3: the tone scan's old value (a tester: 77.0 shown, 100.0 sent) */
	{
		unsigned at;
		WR_CssScan();
		css_v = 770;                         /* left over from an earlier call */
		CHECK(css_call(3000, 250, 1000, &at) == 1000 && at <= 800u, "tone scan: 77.0 left over, 100.0 sent: 100.0");
		for (int i = 0; i < 30; i++, ms += 10)
			WR_CssTake(false);
		CHECK(css_call(3000, 700, 1318, &at) == 1318, "tone scan: the call before's tone isn't the next one's, even 0.7 s late");
		WR_CssTake(false);
		CHECK(css_call(3000, 0, 1318, &at) == 1318 && at >= 1000u && at <= 1500u, "tone scan: the same tone again counts, after a second");
		WR_CssScan();
		css_v = 0;
		CHECK(css_call(3000, 200, 885, &at) == 885 && at <= 600u, "tone scan: nothing left over: 0.5 s");
		WR_CssTake(false);
		CHECK(css_call(250, 0, 885, &at) == 0, "tone scan: a blip of 0.25 s is no tone");
		ms += 5000;                          /* nobody asked for a while: starts over */
		CHECK(css_call(3000, 400, 2035, &at) == 2035, "tone scan: a new page starts over");
	}
	printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return fails ? 1 : 0;
}
