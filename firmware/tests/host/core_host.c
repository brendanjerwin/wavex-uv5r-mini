/* WaveX Mini / wavexradio.com: the decisions of 0.2.0's CAN'T TALK?, DOCTOR, the battery's time left and SMART SCAN, on a PC. */
#include <stdio.h>
#include <string.h>
#include "wavex/matchl.h"
#include "wavex/docl.h"
#include "wavex/blifel.h"
#include "wavex/smart.h"
#include "radio/tones.h"

static int fails;
#define CHECK(c, what) do { if (c) printf("ok   %s\n", what); else { printf("FAIL %s\n", what); fails++; } } while (0)

static MatchRes m(uint32_t rx, uint32_t tx, uint16_t rt, uint16_t tt, uint32_t f, uint16_t t)
{
	MatchUs u = { rx, tx, rt, tt };
	MatchRes r;
	memset(&r, 0x55, sizeof r);
	MT_Compare(&u, f, t, &r);
	return r;
}

static void match(void)
{
	MatchRes r = m(14652000, 14652000, 0, 0, 14652000, 0);
	CHECK(r.verdict == MV_SAME && r.tone_ok && r.shift_ok, "match: the same frequency, no tones: the same");
	CHECK(m(14652000, 14652000, 0, 0, 14652150, 0).verdict == MV_SAME, "match: 1.5 kHz off (two crystals): the same");
	r = m(14652000, 14652000, 0, 0, 14655000, 1000);
	CHECK(r.verdict == MV_FREQ && r.fix_rx == 14655000 && r.fix_shift == 0 && r.fix_rx_tone == 1000 && r.fix_tx_tone == 1000, "match: another frequency: taken with its tone, simplex");
	r = m(14652000, 14652000, 1000, 1000, 14652000, 0);
	CHECK(r.verdict == MV_NOTONE && !r.tone_ok && r.our_tone == 1000 && !r.fix_rx_tone && !r.fix_tx_tone, "match: we wait for a tone, they send none");
	r = m(14652000, 14652000, 1000, 1000, 14652000, 1413);
	CHECK(r.verdict == MV_TONE && r.fix_rx_tone == 1413 && r.fix_tx_tone == 1413, "match: another tone");
	r = m(14652000, 14652000, 0, 0, 14652000, 1413);
	CHECK(r.verdict == MV_TXTONE && r.fix_tx_tone == 1413, "match: we send none, they send one: they may not hear us");
	r = m(14652000, 14652000, 1413, 0, 14652000, 1413);
	CHECK(r.verdict == MV_TXTONE && r.our_tone == 0, "match: heard, but no tone sent back");
	CHECK(m(14652000, 14652000, 0, 1000, 14652000, 0).verdict == MV_SAME, "match: a tone sent for nothing does no harm");
	/* D023N = D047I on the air */
	{
		uint16_t n = 0, i = 0;
		for (unsigned k = 0; k < TONE_DCS_COUNT; k++) {
			if (TONE_DcsCodes[k] == 023) n = (uint16_t)(k + 1);
			if (TONE_DcsCodes[k] == 047) i = (uint16_t)(k + 1 + TONE_DCS_COUNT);
		}
		CHECK(n && i && MT_ToneSame(n, i) && !MT_ToneSame(n, (uint16_t)(n + 1)), "match: D023N and D047I are one tone, the next code isn't");
		CHECK(m(14652000, 14652000, n, n, 14652000, i).verdict == MV_SAME, "match: read back as its twin: the same");
	}
	/* a repeater: 147.000, input 147.600 (+0.600), 100.0 */
	r = m(14700000, 14760000, 0, 1000, 14760000, 1000);
	CHECK(r.verdict == MV_SAME_RPT && r.freq == MF_INPUT && r.shift_ok, "match: they send on the repeater's input, as we do");
	r = m(14700000, 14760000, 1000, 1000, 14760000, 1035);
	CHECK(r.verdict == MV_RPT_TONE && r.fix_rx == 14700000 && r.fix_shift == 1 && r.fix_ofs == 60000 && r.fix_tx_tone == 1035 && r.fix_rx_tone == 0,
	      "match: the repeater's tone differs: theirs is sent, any is heard");
	r = m(14700000, 14760000, 0, 1000, 14700000, 0);
	CHECK(r.verdict == MV_DIRECT && !r.shift_ok && r.fix_shift == 0 && r.fix_rx == 14700000, "match: they talk direct on the output");
	r = m(14694000, 14694000, 0, 0, 14634000, 1000);
	CHECK(r.verdict == MV_INPUT && r.fix_shift == -1 && r.fix_ofs == 60000 && r.fix_rx == 14694000 && r.fix_tx_tone == 1000, "match: we listen to the repeater without its offset");
	r = m(46267500, 46267500, 0, 0, 46767500, 1413);
	CHECK(r.verdict == MV_INPUT && r.fix_shift == 1 && r.fix_ofs == 500000, "match: GMRS 20's repeater input");
	r = m(14694000, 14754000, 0, 0, 14634000, 0);
	CHECK(r.verdict == MV_OFFSET && r.fix_shift == -1, "match: our offset goes the wrong way");
	r = m(16255000, 0, 0, 0, 14652000, 0);
	CHECK(r.verdict == MV_FREQ, "match: from a receive-only channel");
	for (uint8_t v = 0; v < MV_COUNT; v++)
		if (!MT_Verdict(v) || !MT_Why(v)) { printf("FAIL a verdict without words %d\n", v); fails++; }
}

static DocIn well(void)
{
	DocIn d;
	memset(&d, 0, sizeof d);
	d.mem = d.calib = d.range_set = d.tx_ok = d.receipts = d.call = true;
	d.batt = 80; d.volume = 10; d.squelch = 3;
	d.rx = d.tx = 14652000;
	return d;
}

static bool only(DocIn d, int id)
{
	uint8_t o[DC_COUNT];
	return DOC_Run(&d, o) == 1 && o[0] == id;
}

static void doctor(void)
{
	uint8_t o[DC_COUNT], n;
	DocIn d = well();
	CHECK(DOC_Run(&d, o) == 0, "doctor: a healthy radio: nothing");
	d = well(); d.listen = true; d.tx_ok = false; CHECK(only(d, DC_LISTEN), "doctor: Listen only, once, not as a refused frequency too");
	d = well(); d.rx_only = true; d.tx_ok = false; d.tx = 0; CHECK(only(d, DC_RXONLY), "doctor: a receive-only channel");
	d = well(); d.tx_ok = false; CHECK(only(d, DC_NOTX), "doctor: a frequency that may not be sent on");
	d = well(); d.range_set = false; d.tx_ok = false; CHECK(only(d, DC_NORANGE), "doctor: TX range not chosen");
	d = well(); d.calib = false; d.tx_ok = false; CHECK(only(d, DC_NOCAL), "doctor: no calibration");
	d = well(); d.mem = d.calib = d.range_set = false; d.tx_ok = false; CHECK(only(d, DC_NOMEM), "doctor: no memory chip, and not what follows from it");
	d = well(); d.volume = 0; CHECK(only(d, DC_VOL0), "doctor: volume 0");
	d = well(); d.squelch = 7; CHECK(only(d, DC_SQ_HIGH), "doctor: squelch 7");
	d = well(); d.squelch = 0; CHECK(only(d, DC_SQ0), "doctor: squelch 0");
	d = well(); d.rx_tone = 1000; CHECK(only(d, DC_RXTONE), "doctor: a receive tone");
	d = well(); d.bcl = d.bcl_ch = true; CHECK(only(d, DC_BCL), "doctor: busy lock, once");
	d = well(); d.bcl_ch = true; CHECK(only(d, DC_BCL_CH), "doctor: the channel's own busy lock");
	d = well(); d.rx = d.tx = 14694000; CHECK(only(d, DC_NOOFFSET), "doctor: a repeater output without its offset");
	d = well(); d.rx = d.tx = 46267500; CHECK(DOC_Run(&d, o) == 0, "doctor: GMRS 20 without an offset is fine");
	d = well(); d.rx = 14694000; d.tx = 14634000; CHECK(only(d, DC_RPT_NOTONE), "doctor: a repeater without a tone");
	d = well(); d.low_power = true; CHECK(only(d, DC_LOWPOWER), "doctor: Low power");
	d = well(); d.dual = true; CHECK(only(d, DC_DUAL), "doctor: dual watch");
	d = well(); d.dual = d.light_always = true; n = DOC_Run(&d, o); CHECK(n == 2 && o[1] == DC_DRAIN, "doctor: and the light always on");
	d = well(); d.batt = 12; CHECK(only(d, DC_BATT_LOW), "doctor: battery low");
	d = well(); d.batt = 0; d.batt_empty = true; CHECK(only(d, DC_BATT_EMPTY), "doctor: battery empty");
	d = well(); d.batt = 0xFF; CHECK(DOC_Run(&d, o) == 0, "doctor: battery not read yet: not a finding");
	d = well(); d.pttb_fn = true; CHECK(only(d, DC_PTTB), "doctor: PTT B as a key");
	d = well(); d.receipts = d.call = false; d.volume = 0; d.listen = true; d.tx_ok = false; d.reverse = true;
	n = DOC_Run(&d, o);
	CHECK(n == 5 && o[0] == DC_LISTEN && o[1] == DC_VOL0 && o[2] == DC_REVERSE && o[3] == DC_NOCALL && o[4] == DC_RECEIPTS, "doctor: the worst first");
	for (int i = 0; i < DC_COUNT; i++)
		if (!DOC_TEXT[i].title || (!DOC_TEXT[i].why && i != DC_NOTX)) { printf("FAIL a finding without words %d\n", i); fails++; }
}

/* a made-up pack: mAh out of 1600, the current really drawn is `real` percent of the guess */
static void drain(Blife *b, double *mah, int secs, uint8_t doing, double ma, bool charge, int *bad)
{
	for (int i = 0; i < secs; i++) {
		double pct, v;
		*mah += (charge ? -ma : ma) / 3600.0;
		if (*mah < 0) *mah = 0;
		pct = 100.0 - *mah / 16.0;
		if (pct < 0) pct = 0;
		v = 600 + pct * 1.7 + (charge ? 18 : 0);
		BL_Second(b, (uint16_t)v, (uint8_t)(v >= 770 ? 100 : (v - 600) / 1.7), doing);
		if (bad && BL_Minutes(b) != BL_UNKNOWN)
			(*bad)++;
	}
}

static void battery(void)
{
	Blife b;
	double mah = 320;             /* 80 % */
	uint16_t t;
	char s[24];
	int bad = 0;

	BL_Init(&b, 0, 0);
	drain(&b, &mah, 100, 0, 70, false, &bad);
	CHECK(!bad, "battery: the first minutes: unknown");
	BL_Text(s, BL_Minutes(&b), false);
	CHECK(!strcmp(s, "Working it out"), "battery: and says so");
	drain(&b, &mah, 3600, BLU_LIGHT, 100, false, 0);
	t = BL_Minutes(&b);
	printf("     after an hour of 100 mA at %d %%: %u min\n", b.pct, t);
	CHECK(t > 600 && t < 800, "battery: 1180 mAh at 100 mA is about 12 h");
	/* the radio draws twice the guess: learned */
	drain(&b, &mah, 3 * 3600, BLU_LIGHT, 200, false, 0);
	t = BL_Minutes(&b);
	{
		double left = (1600 - mah) / 200 * 60;
		printf("     draws twice the guess: scale %u, says %u min, really %.0f\n", b.scale, t, left);
		CHECK(b.learned && t > left * 0.75 && t < left * 1.35, "battery: twice the current: learned from the percentage");
	}
	/* sending: the voltage's sag never reads as anything, nor its climb back */
	for (int i = 0; i < 20; i++)
		BL_Second(&b, 560, 0, BLU_TXHI);
	for (int i = 0; i < 40; i++)
		BL_Second(&b, (uint16_t)(600 + i), 5, 0);
	CHECK(!b.charging && b.pct > 5, "battery: sending: the sag and the climb back count for nothing");
	/* the charger: seen as a rise; nothing about time meanwhile; its end */
	bad = 0;
	drain(&b, &mah, 60, 0, 400, true, 0);
	CHECK(b.charging && BL_Minutes(&b) == BL_UNKNOWN, "battery: the voltage jumps up: charging");
	drain(&b, &mah, 3600, 0, 400, true, &bad);
	CHECK(b.charging && !bad, "battery: for an hour of charging no time left is shown");
	drain(&b, &mah, 30, 0, 100, false, 0);
	CHECK(!b.charging, "battery: the charger pulled: no longer");
	drain(&b, &mah, 200, 0, 100, false, 0);
	CHECK(BL_Minutes(&b) != BL_UNKNOWN, "battery: and the time is worked out again");
	BL_Text(s, 360, false); CHECK(!strcmp(s, "About 6 h left"), "battery: 360 min: About 6 h left");
	BL_Text(s, 43, false); CHECK(!strcmp(s, "About 45 min left"), "battery: 43 min: About 45 min left");
	BL_Text(s, 700, false); CHECK(!strcmp(s, "About 12 h left"), "battery: 700 min: About 12 h left");
	CHECK(BL_Health(0) == BLH_NONE && BL_Health(25) == BLH_GOOD && BL_Health(60) == BLH_WORN && BL_Health(110) == BLH_WEAK, "battery: health from the drop at High");
	/* a gap in the reading */
	BL_Init(&b, 0, 0);
	for (int i = 0; i < 300; i++)
		BL_Second(&b, 0, 0xFF, 0);
	CHECK(BL_Minutes(&b) == BL_UNKNOWN && !b.charging, "battery: no reading: unknown");
}

/* n channels, look: 80 ms; talk on some of them: a pause of `pause` ms each time one is looked at while it talks */
static void scan(int n, int busy_every, uint32_t pause, unsigned *looks_busy, unsigned *looks_other, uint32_t *worst)
{
	Smart s;
	static uint32_t last[1000];
	static unsigned cnt[1000];
	uint32_t now = 1000;
	int p = 0;

	memset(&s, 0, sizeof s);
	memset(cnt, 0, sizeof cnt);
	for (int i = 0; i < n; i++)
		last[i] = now;
	SM_Start(&s, 7, now);
	*worst = 0;
	while (now < 1800000u) {
		uint16_t k;
		uint32_t ms = 80;
		if (!SM_Hot(&s, &k)) {
			k = (uint16_t)p;
			p = (p + 1) % n;
			if (!p)
				SM_Round(&s);
		}
		if (now - last[k] > *worst)
			*worst = now - last[k];
		last[k] = now;
		cnt[k]++;
		if (busy_every && k % (unsigned)busy_every == 0) {
			SM_Heard(&s, k, 12);
			ms += pause;
		}
		now += ms;
		SM_Looked(&s, k, ms);
		SM_Fade(&s, now);
	}
	*looks_busy = cnt[0];
	*looks_other = cnt[n > 1 ? 1 : 0];
}

static void smart(void)
{
	unsigned a, b;
	uint32_t w;
	CHECK(sizeof(Smart) <= 160, "smart scan: at most 160 bytes");
	scan(100, 0, 0, &a, &b, &w);
	CHECK(w <= 100 * 80 + 80, "smart scan: nobody talks: the plain round");
	scan(100, 50, 0, &a, &b, &w);
	printf("     2 busy of 100: looked at %u times, the others %u; the longest wait %u ms (plain round 8000)\n", a, b, w);
	CHECK(a > 6 * b && w <= 4 * 8000, "smart scan: busy ones far more often, nobody waits over 4 rounds");
	scan(100, 50, 5000, &a, &b, &w);
	printf("     with 5 s of talk at each look: %u, %u; the longest wait %u ms (plain round 18000)\n", a, b, w);
	CHECK(a >= 2 * b && w <= 4 * 18000, "smart scan: the same while every look at one takes 5 s");
	scan(100, 100, 5000, &a, &b, &w);
	printf("     one station that never stops: %u, %u; the longest wait %u ms (plain round 13000)\n", a, b, w);
	CHECK(w <= 4 * 13000, "smart scan: one that never stops can't hold the scan");
	scan(200, 2, 0, &a, &b, &w);
	printf("     100 busy of 200: the longest wait %u ms (plain round 16000)\n", w);
	CHECK(w <= 4 * 16000, "smart scan: more busy ones than it can remember");
	scan(3, 3, 0, &a, &b, &w);
	CHECK(a <= b + 1, "smart scan: a short list is just scanned");
	{
		Smart s;
		memset(&s, 0, sizeof s);
		SM_Start(&s, 1, 0);
		SM_Heard(&s, 5, 12);
		for (uint32_t t = 0; t <= 60000u * 30u; t += 1000)
			SM_Fade(&s, t);
		CHECK(!SM_Busy(&s), "smart scan: half an hour of quiet: forgotten");
		SM_Heard(&s, 5, 12);
		SM_Start(&s, 1, 0);
		CHECK(SM_Busy(&s) == 1, "smart scan: the same list again: remembered");
		SM_Start(&s, 2, 0);
		CHECK(!SM_Busy(&s), "smart scan: another list: afresh");
	}
}

int main(void)
{
	match();
	doctor();
	battery();
	smart();
	printf(fails ? "core: %d FAILED\n" : "core: all ok\n", fails);
	return fails != 0;
}
