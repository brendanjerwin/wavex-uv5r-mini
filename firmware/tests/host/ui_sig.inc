/* WaveX Mini / wavexradio.com: the signalling apps (src/wavex/sig.h) in the screen harness. Included by
 * tests/host/ui_host.c (its helpers: shot, settle, key, frame, bar_check), with the stand-ins these apps need. The
 * stand-ins are weak, so a branch that brings its own (the scratch block, the flash writes) wins without a clash.
 *
 * The radio chip here is a register file with a modem that hands over a burst as the chip does after its sync: "sync
 * found", then "almost full" (and "done" with the last words), the words high byte first. */
#include "wavex/sig.h"
#include "app/scratch.h"
#include "variant.h"

/* (merged) gScratch: src/open/app/scratch.c (apps3_sources.txt), declared in app/scratch.h; a second, weak definition here
 * let the compiler assume a wider alignment than the real one (aligned(4)) */
/* (merged) the flash: ui_host.c's dispatcher keeps the signalling apps' sector (0x1FC000) blank and drops its writes */

/* the transmitter as app.c's data path has it: refused where the transmit gate refuses (the Ham + GMRS plan here, as
 * radio.c has it), else keyed; what was keyed is counted */
static bool sg_keyed, sg_cable;
static uint16_t sg_tone_hz;
static int sg_tx_n;
static uint32_t sg_tx_f, sg_tx_t0, sg_tx_ms;
/* (merged) the transmit gate: ui_uniq.inc's WR_TxRefusal, the same Ham + GMRS plan */
__attribute__((weak)) const char *APP_DataTxBegin(const WxTune *t)
{
	const char *w = WR_TxRefusal(t);
	if (w)
		return w;
	if (r_tx)
		return "Already sending";
	r_tx = sg_keyed = true;
	sg_tx_n++;
	sg_tx_f = t->tx;
	sg_tx_t0 = now_ms;
	return 0;
}
__attribute__((weak)) void APP_DataTxEnd(void) { r_tx = sg_keyed = false; sg_tx_ms = now_ms - sg_tx_t0; }
__attribute__((weak)) bool APP_DataTx(void) { return sg_keyed; }
__attribute__((weak)) bool APP_CableBusy(void) { return sg_cable; }
__attribute__((weak)) bool APP_PttArmed(void) { return true; }
__attribute__((weak)) void WR_TxTone(uint16_t hz) { if (hz) sg_tone_hz = hz; }   /* the tone set (not its end) */
__attribute__((weak)) void BK4819_SetMicGain(uint8_t g) { (void)g; }
__attribute__((weak)) void APP_KeysLetGo(void) {}

static uint16_t sg_reg[128];
static const uint8_t *sg_air;
static unsigned sg_air_n, sg_air_at;
static bool sg_sync;
uint16_t sg_bk_read(uint8_t r)      /* (merged) called by ui_host.c's BK4819_ReadRegister */
{
	if (r == 0x5F && sg_air && sg_air_at + 1u < sg_air_n) {
		uint16_t w = (uint16_t)(sg_air[sg_air_at] << 8 | sg_air[sg_air_at + 1u]);
		sg_air_at += 2u;
		return w;
	}
	return sg_reg[r & 127u];
}
/* the DTMF generator's pairs while keyed: when both generators went on (REG_70 E0E0) with REG_71 / 72, and off */
static struct { uint32_t on, off; uint16_t w71, w72; } sg_pair[40];
static unsigned sg_pairs;
void sg_bk_write(uint8_t r, uint16_t v)   /* (merged) called by ui_host.c's BK4819_WriteRegister */
{
	if (r == 0x70 && sg_keyed && v == 0xE0E0 && sg_reg[0x70] != 0xE0E0 && sg_pairs < 40u) {
		sg_pair[sg_pairs].on = now_ms;
		sg_pair[sg_pairs].off = 0;
		sg_pair[sg_pairs].w71 = sg_reg[0x71];
		sg_pair[sg_pairs++].w72 = sg_reg[0x72];
	} else if (r == 0x70 && v != 0xE0E0 && sg_reg[0x70] == 0xE0E0 && sg_pairs)
		sg_pair[sg_pairs - 1u].off = now_ms;
	sg_reg[r & 127u] = v;
}
__attribute__((weak)) uint16_t BK4819_ToneWord(uint16_t hz) { return (uint16_t)(((uint32_t)hz * 1032444u + 50000u) / 100000u); }
__attribute__((weak)) uint16_t BK4819_TakeFlags(uint16_t mask)
{
	uint16_t f = so_flags(mask);             /* a weather warning (ui_sound.inc) */

	if (f)
		return f;
	if (sg_air && (sg_reg[0x59] & 0x1000u) && (sg_reg[0x3F] & 0x1000u)) {
		unsigned thr = (sg_reg[0x5E] & 7u) * 2u;
		if (sg_sync) {
			f = 2;
			sg_sync = false;
		} else if (sg_air_at < sg_air_n)
			f = (uint16_t)(0x1000u | (sg_air_n - sg_air_at <= thr ? 0x2000u : 0u));
		else
			sg_air = 0;
	}
	return f & mask;
}

/* the DTMF decoder: the digits heard, one an interrupt (REG_3F bit 11), REG_0B's bits 11-8 */
static uint8_t sg_dt[32];
static unsigned sg_dt_n, sg_dt_at;
__attribute__((weak)) const VariantRf_t gVariantRf = { 0 };
__attribute__((weak)) int BK4819_DtmfTake(void)
{
	if (sg_dt_at >= sg_dt_n || !(sg_reg[0x3F] & 0x0800u))
		return -1;
	return sg_dt[sg_dt_at++];
}

static void sg_dtmf(const char *s)
{
	static const char K[] = "0123456789ABCD*#";
	sg_dt_n = sg_dt_at = 0;
	for (; *s && sg_dt_n < sizeof sg_dt; s++)
		sg_dt[sg_dt_n++] = (uint8_t)(strchr(K, *s) - K);
	for (int i = 0; i < 4; i++) {
		now_ms += 10;
		UI_Tick();
	}
}

static void sg_burst(const uint8_t *raw, unsigned n)
{
	sg_air = raw;
	sg_air_n = n;
	sg_air_at = 0;
	sg_sync = true;
	for (int i = 0; i < 6 && sg_air; i++) {
		now_ms += 10;
		UI_Tick();
	}
}

/* tests/sig_wire.py's MDC bursts (see tests/host/sig_host.c) */
static const uint8_t SG_PTT_1234[14] = {
	0xB6, 0x21, 0xC0, 0xC6, 0xFA, 0x2A, 0x4C, 0xF9, 0xFF, 0xED, 0xEB, 0x0C, 0xC5, 0x33 };
static const uint8_t SG_EMERG_0423[14] = {
	0x7A, 0xE3, 0x43, 0xCC, 0xF9, 0xE4, 0xE1, 0xCE, 0x51, 0xD0, 0x76, 0xEE, 0xF9, 0xEE };
static const uint8_t SG_CALL_1701_1400[28] = {
	0xBA, 0x13, 0x2A, 0xD2, 0x3C, 0xB5, 0x7A, 0x83, 0xE3, 0xD9, 0xBA, 0xE1, 0xC9, 0xC5,
	0x5F, 0x13, 0xD9, 0x7E, 0xC9, 0x62, 0x37, 0x3A, 0xA0, 0x8A, 0x76, 0x06, 0xCF, 0x96 };

static void sg_check(bool ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		fails++;
}

/* DTMF (sig_dtmf.c): the dialer. Typed, sent only on MENU: one transmission on the side's own frequency, 300 ms of
 * carrier, each digit's pair for 120 ms with 80 ms between, 200 ms after; refused on GMRS and outside the ham bands;
 * a key or cable bytes end it sooner */
static void dtmf_run(int max_ticks)
{
	for (int i = 0; i < max_ticks && sg_keyed; i++) {
		now_ms += 10;
		UI_Tick();
	}
}

static bool dtmf_pairs(const char *digits)
{
	static const char K[] = "123A456B789C*0#D";
	static const uint16_t LO[4] = { 697, 770, 852, 941 }, HI[4] = { 1209, 1336, 1477, 1633 };
	unsigned n = (unsigned)strlen(digits);

	if (sg_pairs != n)
		return false;
	for (unsigned i = 0; i < n; i++) {
		int k = (int)(strchr(K, digits[i]) - K);
		uint32_t on = sg_pair[i].off - sg_pair[i].on, at = sg_pair[i].on - sg_tx_t0;
		if (sg_pair[i].w71 != BK4819_ToneWord(LO[k >> 2]) || sg_pair[i].w72 != BK4819_ToneWord(HI[k & 3]))
			return false;
		if (on < 110u || on > 130u || at < 300u + i * 200u || at > 310u + i * 200u)
			return false;
	}
	return true;
}

/* (1.0.4) APRS's receive counters and the modem test. A packet as the chip hands it over: two samples a bit, the first
 * in the high bit of a word's low byte */
#include "wavex/ax25.h"
static uint8_t ap_air[4096];
static unsigned ap_n;
static void ap_sample(int v)
{
	unsigned at = (ap_n >> 3) ^ 1u;
	if (!(ap_n & 7u)) ap_air[at] = 0;
	ap_air[at] |= (uint8_t)((v & 1) << (7u - (ap_n & 7u)));
	ap_n++;
}
static uint32_t ap_rnd = 1;
static void ap_noise(unsigned n) { while (n--) { ap_rnd = ap_rnd * 1103515245u + 12345u; ap_sample((int)(ap_rnd >> 16)); } }
static void ap_packet(const char *info, int hurt, unsigned lead)
{
	uint8_t f[AX_MAX];
	AxAddr a[2];
	AxTx tx;
	int t, k = 0;
	uint16_t n;

	AX_ParseCall("APZWXM", &a[0]);
	AX_ParseCall("N0CALL-9", &a[1]);
	n = AX_Build(f, AX_MAX, a, 2, info);
	AX_TxStart(&tx, f, n, (uint16_t)lead, 4);
	while ((t = AX_TxNext(&tx)) >= 0) {
		if (hurt && k == (int)lead * 8 + 200) t ^= 1;
		ap_sample(t); ap_sample(t);
		k++;
	}
}
static void ap_play(void)
{
	while (ap_n & 63u) ap_sample(0);
	sg_air = ap_air; sg_air_n = ap_n / 8u; sg_air_at = 0; sg_sync = true;
	for (int i = 0; i < 600 && sg_air; i++) { now_ms += 10; UI_Tick(); }
	for (int i = 0; i < 60; i++) { now_ms += 10; UI_Tick(); }
	ap_n = 0;
}
#define APW_ST(w)   ((w) & 15u)
#define APW_GOOD(w) ((w) >> 6 & 63u)
#define APW_MISS(w) ((w) >> 22 & 63u)
static void aprs_shots(void)
{
	uint32_t w;
	uint16_t was2b;

	m_state = TXR_IDLE;
	sg_reg[0x2B] = 0x0300;
	gSig.aprs_modem = 0;
	UI_Go(SCR_APRS);
	settle(3);
	shot("95-aprs-empty");
	for (int i = 0; i < 60; i++) { ap_noise(24000); ap_play(); }     /* ten minutes of static */
	w = SIG_Where();
	sg_check(APW_GOOD(w) == 0 && APW_MISS(w) == 0, "APRS: ten minutes of static count as nothing");
	ap_packet("!4903.50N/07201.75W>first", 0, 20); ap_play();        /* the very first packet after opening */
	w = SIG_Where();
	sg_check(APW_GOOD(w) == 1 && APW_MISS(w) == 0 && APW_ST(w) == 1, "APRS: the first packet after opening: one station, one good");
	now_ms += 4000;
	ap_packet("!4903.50N/07201.75W>second", 1, 20); ap_play();
	w = SIG_Where();
	sg_check(APW_GOOD(w) == 1 && APW_MISS(w) == 1, "APRS: a packet with one wrong bit: missed 1");
	shot("95b-aprs-one");
	key(KEY_0);
	w = SIG_Where();
	sg_check(APW_GOOD(w) == 0 && APW_MISS(w) == 0 && APW_ST(w) == 0, "APRS: 0 clears the list and both numbers");
	ap_packet("!4903.50N/07201.75W>third", 1, 20); ap_play();
	settle(1);
	shot("95c-aprs-missed");
	/* the modem test: 0 in the middle of a window, then Best is a number a window can have */
	key(KEY_STAR);
	for (int i = 0; i < 10; i++) key(KEY_DOWN);
	key(KEY_MENU);
	ap_noise(8000); ap_packet("!4903.50N/07201.75W>fourth", 0, 40); ap_noise(8000);
	sg_air = ap_air; sg_air_n = ap_n / 8u & ~7u; sg_air_at = 0; sg_sync = true;
	for (int i = 0; i < 260; i++) { now_ms += 10; UI_Tick(); if (i == 150) key(KEY_0); }
	ap_n = 0; sg_air = 0;
	settle(60);
	now_ms += 4000;
	ap_packet("!4903.50N/07201.75W>fifth", 0, 20); ap_play();
	settle(1);
	shot("95d-aprs-test");
	sg_check(!(SIG_Where() >> 28 & 1u) && APW_GOOD(SIG_Where()) == 1, "APRS: 0 in the modem test: Best stays a real number, counting goes on");
	key(KEY_EXIT);
	key(KEY_UP);                                  /* Modem: four set-ups, round */
	was2b = sg_reg[0x2B];
	key(KEY_MENU); settle(2);
	sg_check(gSig.aprs_modem == 1 && sg_reg[0x58] == 0x33C7 && sg_reg[0x2B] == was2b, "APRS modem: 1200/2400");
	key(KEY_MENU); settle(2);
	shot("95e-aprs-modem");
	sg_check(gSig.aprs_modem == 2 && sg_reg[0x58] == 0x3FC3 && sg_reg[0x2B] == (was2b ^ 0x0700), "APRS modem: 1800 flat, the audio filters the other way");
	key(KEY_MENU); settle(2);
	sg_check(gSig.aprs_modem == 3 && sg_reg[0x58] == 0x33C7 && sg_reg[0x2B] == (was2b ^ 0x0700), "APRS modem: 2400 flat");
	UI_Go(SCR_MAIN);
	sg_check(sg_reg[0x2B] == was2b, "APRS left: the audio filters as they were");
	gSig.aprs_modem = 0;
	m_state = TXR_LISTEN;
}

static void dtmf_shots(void)
{
	UI_Go(SCR_DTMF);
	settle(2);
	shot("94-dtmf-empty-dialer");
	bar_check("DTMF");
	key(KEY_MENU);                                /* nothing typed: nothing sent */
	sg_check(sg_tx_n == 0 && !sg_keyed, "DTMF: MENU with nothing typed sends nothing");
	key(KEY_1); key(KEY_2); key(KEY_3); key(KEY_HASH);
	settle(1);
	shot("94b-dtmf-typed");
	/* MENU: one transmission on A's 146.520, the pairs of 1 2 3 # in order, 120 ms each, 1.3 s in all */
	sg_pairs = 0;
	sg_tx_n = 0;
	key(KEY_MENU);
	sg_check(sg_keyed && sg_tx_n == 1 && sg_tx_f == 14652000u, "DTMF: MENU keys once, on A's own 146.520");
	for (int i = 0; i < 52; i++) {                /* 520 ms in: the second digit's pair on */
		now_ms += 10;
		UI_Tick();
	}
	shot("94c-dtmf-sending");
	dtmf_run(300);
	printf("     (keyed %u ms, %u pairs:", (unsigned)sg_tx_ms, sg_pairs);
	for (unsigned i = 0; i < sg_pairs; i++)
		printf(" %04X/%04X at %u for %u", sg_pair[i].w71, sg_pair[i].w72, (unsigned)(sg_pair[i].on - sg_tx_t0),
		       (unsigned)(sg_pair[i].off - sg_pair[i].on));
	printf(")\n");
	sg_check(!sg_keyed && sg_tx_n == 1 && dtmf_pairs("123#") && sg_tx_ms >= 1290u && sg_tx_ms <= 1310u,
	         "DTMF: 1 2 3 # sent as their tone pairs, 120 ms each from 300 ms, 200 ms apart, unkeyed at 1.3 s");
	sg_check(sg_reg[0x70] == 0, "DTMF: the generators off after");
	settle(1);
	shot("94d-dtmf-sent");
	/* the letters: up adds an A and turns it over to B, C, D; EXIT deletes */
	key(KEY_UP); key(KEY_UP); key(KEY_UP); key(KEY_UP);
	key(KEY_STAR);
	key(KEY_EXIT);
	settle(1);
	shot("94e-dtmf-letters");
	/* a key while it is sent ends it at once */
	sg_pairs = 0;
	key(KEY_MENU);
	for (int i = 0; i < 40; i++) {
		now_ms += 10;
		UI_Tick();
	}
	key(KEY_5);
	for (int i = 0; i < 20 && sg_keyed; i++) {    /* (the key waits while a pair is on: 120 ms at most) */
		now_ms += 10;
		UI_Tick();
	}
	sg_check(!sg_keyed && sg_tx_n == 2 && sg_tx_ms < 600u, "DTMF: any key ends it sooner");
	/* cable bytes end it */
	key(KEY_MENU);
	now_ms += 100;
	UI_Tick();
	sg_cable = true;
	now_ms += 10;
	UI_Tick();
	sg_check(!sg_keyed && sg_tx_n == 3, "DTMF: cable bytes end it");
	sg_cable = false;
	now_ms += 1100;
	/* 16 digits at most */
	for (int i = 0; i < 20; i++)
		key(KEY_9);
	settle(1);
	shot("94f-dtmf-full");
	sg_check((SIG_Where() & 31u) == 16, "DTMF: 16 digits at most");
	/* GMRS 20 (channel 7): refused; 151.820 (MURS): not a ham band; nothing keyed */
	gSide[0].mode = MODE_CH; gSide[0].ch = 7; side_tune(0);
	settle(2);
	key(KEY_MENU);
	settle(1);
	shot("94g-dtmf-gmrs");
	sg_check(sg_tx_n == 3 && !sg_keyed, "DTMF: nothing on GMRS");
	gSide[0].mode = MODE_VFO; gSide[0].freq = 15182000; side_tune(0);
	settle(2);
	key(KEY_MENU);
	sg_check(sg_tx_n == 3 && !sg_keyed, "DTMF: nothing outside the ham bands (151.820)");
	gSide[0].freq = 14652000; side_tune(0);
	for (int i = 0; i < 20; i++)
		key(KEY_EXIT);                          /* deleted one by one, then back to the grid */
	UI_Go(SCR_MAIN);
	now_ms += 2100;
}

/* SIGNALS (sig_signals.c): sg_where's fields */
#define SGW_LINES(w)  ((w) & 15u)
#define SGW_GOOD(w)   ((w) >> 4 & 15u)
#define SGW_BAD(w)    ((w) >> 8 & 3u)
#define SGW_READY(w)  ((w) >> 11 & 1u)
#define SGW_DIGITS(w) ((w) >> 13 & 15u)
#define SGW_LAST(w)   ((w) >> 17 & 15u)
#define SGW_UNIT(w)   ((w) >> 21 & 0x7FFu)

static void sig_shots(void)
{
	uint32_t w;

	reset();
	/* the grid's page with the signalling apps, SIGNALS chosen (the tile in the third place) */
	UI_Go(SCR_APPS);
	key(KEY_0); key(KEY_0);
	key(KEY_DOWN); key(KEY_DOWN);
	settle(2);
	shot("89-apps-signals");
	/* SIGNALS: TEXT still listening in the background, then idle: the modem is ours, the DTMF decoder on */
	m_state = TXR_LISTEN;
	UI_Go(SCR_SIGNALS);
	settle(2);
	shot("90-signals-waiting-for-text");
	sg_check(!SGW_READY(SIG_Where()) && !(sg_reg[0x3F] & 0x0800u), "SIGNALS: the modem and the DTMF decoder left alone while TEXT isn't idle");
	m_state = TXR_IDLE;
	sg_reg[0x24] = 0x1234;                        /* the receive set-up's REG_24, to be put back */
	settle(2);
	shot("90b-signals-listening");
	bar_check("SIGNALS");
	sg_check(SGW_READY(SIG_Where()) && sg_reg[0x58] == 0x3FC3 && sg_reg[0x5A] == MDC_SYNC_HI && sg_reg[0x5B] == MDC_SYNC_LO
	         && (sg_reg[0x59] & 0x1008u) == 0x1008u && (sg_reg[0x3F] & 0x3802u) == 0x3802u && sg_reg[0x24] == gVariantRf.dtmf_rx,
	         "SIGNALS: once TEXT is idle, the modem set up (FFSK 1200/1800, the MDC sync, 32 bits, receiving) and the DTMF decoder on");
	/* DTMF: a string, and after a pause of more than 2 s a second one */
	r_dbm = -81;
	sg_dtmf("D123D");
	w = SIG_Where();
	sg_check(SGW_DIGITS(w) == 5 && SGW_LAST(w) == 13, "SIGNALS: DTMF D123D heard, five digits, the last D");
	now_ms += 1500;
	sg_dtmf("9");
	sg_check(SGW_DIGITS(SIG_Where()) == 6, "SIGNALS: a digit 1.5 s later goes on the same string");
	now_ms += 2500;
	r_dbm = -70;
	sg_dtmf("*456#");
	w = SIG_Where();
	sg_check(SGW_DIGITS(w) == 5 && SGW_LAST(w) == 15, "SIGNALS: 2.5 s later a new string: *456#");
	/* MDC bursts: a PTT ID twice, an emergency, a call */
	r_dbm = -77;
	sg_burst(SG_PTT_1234, 14);
	now_ms += 4000;
	sg_burst(SG_PTT_1234, 14);
	now_ms += 25000;
	r_dbm = -96;
	sg_burst(SG_EMERG_0423, 14);
	now_ms += 70000;
	r_dbm = -64;
	sg_burst(SG_CALL_1701_1400, 28);
	now_ms += 9000;
	r_dbm = -130;
	settle(2);
	shot("91-signals-heard");
	w = SIG_Where();
	sg_check(SGW_LINES(w) == 3 && SGW_GOOD(w) == 4 && SGW_UNIT(w) == 0x400,
	         "SIGNALS: four MDC bursts decoded, three lines (the PTT ID twice on one), the call to 1400 on top");
	key(KEY_DOWN);
	settle(1);
	shot("91b-signals-mdc-scrolled");
	key(KEY_UP);
	/* a damaged burst: counted bad, nothing listed */
	{
		static uint8_t bad[14];
		memcpy(bad, SG_PTT_1234, 14);
		bad[5] ^= 0x10;
		sg_burst(bad, 14);
		settle(1);
		w = SIG_Where();
		sg_check(SGW_LINES(w) == 3 && SGW_BAD(w) == 1, "SIGNALS: an MDC burst with one tone wrong refused (bad 1), the list as it was");
	}
	/* a long DTMF string: its newest digits kept and shown */
	now_ms += 3000;
	r_dbm = -85;
	sg_dtmf("0123456789ABCD*#0123456789");
	settle(1);
	shot("91c-signals-long-dtmf");
	sg_check(SGW_DIGITS(SIG_Where()) == 15 && SGW_LAST(SIG_Where()) == 9, "SIGNALS: a 26-digit string, its newest 20 kept");
	key(KEY_HASH);                                /* invert the chip's FSK data: REG_59 bit 10 */
	now_ms += 2500;
	settle(2);
	shot("92-signals-inverted");
	sg_check((sg_reg[0x59] & 0x0400u) && gSig.mdc_inv, "SIGNALS: # inverts the chip's FSK data (REG_59 bit 10)");
	key(KEY_HASH);
	now_ms += 2500;
	UI_Go(SCR_MAIN);                              /* leaving: the registers put back, the FSK and DTMF interrupts out */
	sg_check(!(sg_reg[0x3F] & 0x3802u) && !(sg_reg[0x59] & 0xF800u) && sg_reg[0x24] == 0x1234,
	         "SIGNALS: left, the FSK and DTMF interrupts off, REG_59's control bits clear, REG_24 as it was");
	UI_Go(SCR_SIGNALS);
	settle(2);
	sg_check(SGW_LINES(SIG_Where()) == 3 && SGW_DIGITS(SIG_Where()) == 15,
	         "SIGNALS: opened again, both lists still there (nobody used the scratch block)");
	key(KEY_0);
	settle(1);
	sg_check(SGW_LINES(SIG_Where()) == 0 && SGW_DIGITS(SIG_Where()) == 0, "SIGNALS: 0 clears both");
	now_ms += 2500;
	settle(1);
	shot("93-signals-cleared");
	sg_burst(SG_PTT_1234, 14);
	UI_Go(SCR_MAIN);
	memset(gScratch + SIG_MEM_OFF, 0x5A, 64);     /* another app used the block meanwhile */
	UI_Go(SCR_SIGNALS);
	settle(2);
	sg_check(SGW_LINES(SIG_Where()) == 0, "SIGNALS: another app used the scratch block: it starts from empty lists");
	sg_check(sg_tx_n == 0 && !r_tx, "SIGNALS: nothing keyed, ever");
	UI_Go(SCR_MAIN);
	m_state = TXR_LISTEN;
	dtmf_shots();
	aprs_shots();
}
/* (0.1.3) APRS's AFSK sender: the clock and the cable look */
uint32_t SYSTEM_TicksPerSec(void) { return 375000u; }
void SYSTEM_DelayUs(uint32_t us) { (void)us; }
bool APP_CableByte(void) { return false; }
