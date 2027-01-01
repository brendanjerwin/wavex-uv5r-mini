/* WaveX Mini / wavexradio.com: the newer tool apps (src/wavex/uniq.h) in the screen harness. Included by
 * tests/host/ui_host.c (its helpers: shot, settle, key, frame), with the stand-ins these apps need. */
#include "wavex/uniq.h"
#include "wavex/qr.h"
#include "app/scratch.h"
#include "radio/rds.h"
#include "wavex/wxtime.h"

/* the external flash: blank, but TIME MACHINE's space (0x180000-0x1BFFFF) and the kept scores' sector (0x1FD000, keep.c),
 * a NOR flash model; anything else written counts as outside */
#include "wavex/tmring.h"
static uint8_t uq_tm[TM_END - TM_BASE];
static uint8_t uq_keep[0x1000];
static int uq_tm_outside;
#define UQ_KEEP 0x1FD000u
__attribute__((constructor)) static void uq_keep_blank(void) { memset(uq_keep, 0xFF, sizeof uq_keep); }
static uint8_t *uq_cell(uint32_t a)
{
	if (a >= TM_BASE && a < TM_END)
		return &uq_tm[a - TM_BASE];
	if (a >= UQ_KEEP && a < UQ_KEEP + 0x1000u)
		return &uq_keep[a - UQ_KEEP];
	return 0;
}
int uq_owns(uint32_t a) { return uq_cell(a) != 0; }
void uq_flash_read(uint32_t a, uint8_t *b, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		uint8_t *c = uq_cell(a + i);
		b[i] = c ? *c : 0xFF;
	}
}
int uq_program(uint32_t a, const uint8_t *b, uint32_t n)
{
	if (!(uq_cell(a) && uq_cell(a + n - 1) && ((a >= TM_BASE && a + n <= TM_END) || (a >= UQ_KEEP && a + n <= UQ_KEEP + 0x1000u)))) {
		uq_tm_outside++;
		return -1;
	}
	for (uint32_t i = 0; i < n; i++)
		*uq_cell(a + i) &= b[i];
	return 0;
}
int uq_erase(uint32_t a)
{
	uint8_t *c = uq_cell(a);
	if (!c || (a & 0xFFFu)) {
		uq_tm_outside++;
		return -1;
	}
	memset(c, 0xFF, 0x1000u);
	return 0;
}

/* the MCU's DAC beeps (fmrx.c): counted (RFI HUNTER's clicks) */
static int uq_clicks;
#define uq_dac_open m_dac_open                  /* the DAC's open / prepare / off / tick are ui_host.c's (0.1.2 sounds) */
void FMRX_BeepCancel(void) {}
bool FMRX_Beep(uint16_t hz, uint16_t ms) { (void)hz; (void)ms; uq_clicks++; return true; }

static RdsInfo_t uq_rds;                         /* what the RDS decoder has (radio/rds.c), made up */
const RdsInfo_t *RDS_Info(void) { return &uq_rds; }

static FILE *share_expect;

/* the transmit gate as radio.c has it in Ham + GMRS, for the channels these apps look at: 144-148, 430-450, GMRS
 * 462.550-462.725 (1-7, 15-22) and its repeater inputs; not 467.5625-467.7125 (8-14), not MURS */
const char *WR_TxRefusal(const WxTune *t)
{
	uint32_t f = t->tx;
	if (!f)
		return "RX only";
	if ((f >= 14400000u && f <= 14800000u) || (f >= 43000000u && f <= 45000000u))
		return 0;
	if (f >= 46255000u && f <= 46272500u)
		return 0;
	if (f >= 46755000u && f <= 46772500u && (f - 46755000u) % 2500u == 0)
		return 0;
	return "No TX here";
}

/* CHANNEL CHECK's air: on which channels something talks, how often, with which tone */
typedef struct { uint32_t f; uint32_t on_ms, period_ms; uint16_t tone; } UqTalk;
static const UqTalk *uq_air;
static int uq_air_n;
static bool uq_busy(uint32_t f, uint32_t t, uint16_t *tone)
{
	for (int i = 0; i < uq_air_n; i++)
		if (uq_air[i].f == f && t % uq_air[i].period_ms < uq_air[i].on_ms) {
			*tone = uq_air[i].tone;
			return true;
		}
	return false;
}
static uint16_t uq_tone_now;
static uint16_t uq_tone(uint32_t f) { (void)f; return uq_tone_now; }

/* cos of degrees, without libm (the harness links none) */
static double uq_cos(double deg)
{
	double x, x2, r = 1, t = 1;
	while (deg > 180) deg -= 360;
	while (deg < -180) deg += 360;
	x = deg * 3.14159265358979 / 180;
	x2 = x * x;
	for (int i = 1; i < 12; i++) {
		t *= -x2 / ((2 * i - 1) * (2 * i));
		r += t;
	}
	return r;
}

/* DIRECTION: the level as the body shades a transmitter at `at` degrees right of the start: 18 dB front to back,
 * the null sharper than the peak (a cardioid), plus a little noise */
static int uq_df_at;
static int uq_df_level(int facing)
{
	double c = uq_cos(facing - uq_df_at);
	static unsigned seed = 7;
	seed = seed * 1103515245u + 12345u;
	return (int)(-112 + 18 * (0.5 + 0.5 * c) * (0.5 + 0.5 * c) + 0.5) + (int)((seed >> 16) % 3) - 1;
}

/* REPEATER CHECK's air: users key up (start, length), the repeater adds its tail; its tone on the output while a user
 * talks, and (keep) through the tail as well */
static const uint32_t (*uq_rpt)[2];
static int uq_rpt_n;
static uint32_t uq_rpt_t0, uq_rpt_tail;
static bool uq_rpt_keep;
static bool uq_rpt_air(uint32_t t, bool *tone)
{
	t -= uq_rpt_t0;
	for (int i = 0; i < uq_rpt_n; i++) {
		uint32_t a = uq_rpt[i][0], z = a + uq_rpt[i][1];
		if (t >= a && t < z) {
			*tone = true;
			return true;
		}
		if (t >= z && t < z + uq_rpt_tail) {
			*tone = uq_rpt_keep;
			return true;
		}
	}
	*tone = false;
	return false;
}
static bool uq_css_now;
bool BK4819_CssHeard(BK4819_Tone_t k) { (void)k; return uq_css_now; }
static void uq_run_rpt(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 10) {
		bool tone;
		now_ms += 10;
		r_carrier = uq_rpt_air(now_ms, &tone);
		uq_css_now = tone;
		uq_tone_now = tone ? 1000 : 0;
		UI_Tick();
	}
	r_carrier = uq_css_now = false;
	uq_tone_now = 0;
}

/* run an app for ms, 10 ms a pass as the radio does, the air as above */
static void uq_run(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 10) {
		uint16_t tone = 0;
		now_ms += 10;
		r_carrier = uq_busy(m_tuned, now_ms, &tone);
		uq_tone_now = tone;
		UI_Tick();
	}
	r_carrier = false;
}

static void uq_check(bool ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		fails++;
}

static void url_is(const ShareCh *c, const char *want, const char *what)
{
	char b[SHARE_URL_MAX];
	int n = SHARE_Url(b, c);
	if (n != (int)strlen(want) || strcmp(b, want)) {
		printf("FAIL the link, %s: %s (%d), expected %s\n", what, b, n, want);
		fails++;
	} else
		printf("ok   the link, %s: %s\n", what, b);
}

static void share_links(void)
{
	ShareCh c;
	memset(&c, 0, sizeof c);
	c.rx = c.tx = 14652000;
	url_is(&c, "https://wavexradio.com/c#f=146.52", "simplex VFO");
	c.rx = 14694000; c.tx = 14634000; c.rx_tone = c.tx_tone = 1000; strcpy(c.name, "RPT 146.940");
	url_is(&c, "https://wavexradio.com/c#f=146.94&o=-0.6&t=100.0&r=100.0&n=RPT+146.940", "a repeater, tones, a name");
	memset(&c, 0, sizeof c);
	c.rx = 46267500; c.tx = 46767500; c.rx_tone = c.tx_tone = 1413; c.narrow = true; strcpy(c.name, "GMRS 20");
	url_is(&c, "https://wavexradio.com/c#f=462.675&o=5&t=141.3&r=141.3&w=n&n=GMRS+20", "GMRS, +5 MHz, narrow");
	memset(&c, 0, sizeof c);
	c.rx = 11830000; c.am = true; strcpy(c.name, "AIR TWR");
	url_is(&c, "https://wavexradio.com/c#f=118.3&x=1&m=am&n=AIR+TWR", "receive only, AM");
	memset(&c, 0, sizeof c);
	c.rx = c.tx = 44600625; c.tx_tone = 1; c.rx_tone = 106; c.narrow = true;
	url_is(&c, "https://wavexradio.com/c#f=446.00625&t=D023N&r=D023I&w=n", "DCS normal and inverted, 6.25 kHz");
	memset(&c, 0, sizeof c);
	c.rx = 129600000; c.tx = 129600000;
	url_is(&c, "https://wavexradio.com/c#f=1296", "1296 MHz");
	memset(&c, 0, sizeof c);
	c.rx = 44210000; c.tx = 44710000; strcpy(c.name, "A&B=C D+%#/");
	url_is(&c, "https://wavexradio.com/c#f=442.1&o=5&n=A%26B%3DC+D%2B%25%23%2F", "a name with signs, coded");
	memset(&c, 0, sizeof c);
	c.rx = 44600625; c.tx = 14600625; c.tx_tone = 1; c.rx_tone = 106; c.narrow = true; c.am = true;
	strcpy(c.name, "%%%%%%%%%%%%");
	{
		/* 71 bytes before the name: 11 of its 12 signs (3 bytes each) fit in the 106 */
		char b[SHARE_URL_MAX];
		int n = SHARE_Url(b, &c);
		uq_check(n == 104 && !strncmp(b, "https://wavexradio.com/c#f=446.00625&o=-300&t=D023N&r=D023I&w=n&m=am&n=%25", 74)
		         && !strcmp(b + 101, "%25"), "the link: a long one keeps to 106 bytes, the name cut at a whole sign");
		printf("     (%d bytes: %s)\n", n, b);
	}
}

static void share_shot(const char *name)
{
	char b[SHARE_URL_MAX];
	ShareCh c;
	now_ms += 1600;                     /* the side's label has gone */
	settle(2);
	shot(name);
	SHARE_Of(&c, gActive);
	SHARE_Url(b, &c);
	fprintf(share_expect, "%s %s\n", name, b);
}

static void uniq_shots(void)
{
	char path[256];

	snprintf(path, sizeof path, "%s/share-expect.txt", out);
	share_expect = fopen(path, "w");
	reset();
	UI_Go(SCR_MAIN);
	settle(2);
	/* SHARE */
	share_links();
	UI_Go(SCR_SHARE);
	settle(1);
	shot("90-share-label");
	uq_check(UQ_NoBar(SCR_SHARE), "SHARE: the code is drawn without the status bar");
	share_shot("90b-share-qr-vfo");
	key(KEY_MENU);
	settle(1);
	shot("91-share-info-vfo");
	uq_check(!UQ_NoBar(SCR_SHARE), "SHARE: the details have the status bar");
	key(KEY_EXIT);
	uq_check(UI_Now() == SCR_SHARE, "SHARE: EXIT from the details goes back to the code");
	gSide[0].mode = MODE_CH; gSide[0].ch = 7; side_tune(0);      /* "GMRS 20": +5 MHz, 141.3 both ways */
	UI_Go(SCR_SHARE);
	share_shot("92-share-qr-gmrs20");
	key(KEY_MENU);
	settle(1);
	shot("93-share-info-gmrs20");
	key(KEY_EXIT);
	gSide[1].mode = MODE_CH; gSide[1].ch = 5; side_tune(1);      /* "RPT TEST": +600 kHz, tone 100.0 */
	key(KEY_DOWN);
	gActive = 1;
	share_shot("94-share-qr-b-repeater");
	gActive = 0;
	gSide[0].ch = 107; side_tune(0);                             /* "LONG NAME HERE" */
	UI_Go(SCR_SHARE);
	share_shot("95-share-qr-long-name");
	key(KEY_EXIT);
	uq_check(UI_Now() == SCR_APPS, "SHARE: EXIT leaves");
	gSide[0].mode = MODE_VFO; side_tune(0);
	gSide[1].mode = MODE_VFO; side_tune(1);
	fclose(share_expect);
	UI_Go(SCR_MAIN);

	/* CHANNEL CHECK on GMRS / FRS: 1 busy half the time (67.0 Hz), 2 a fifth (no tone), 15 (141.3) and the others
	 * of 1-7 and 15-22 busy from a tenth to a third of the time; one quiet channel the radio may send on: 19; FRS
	 * 8-14 (no transmit there in Ham + GMRS) quiet. 2 minutes. */
	{
		static const UqTalk AIR[] = {
			{ 46256250, 3000, 6000, 670 }, { 46258750, 2000, 10000, 0 }, { 46255000, 1500, 9000, 1413 },
			{ 46261250, 1200, 11000, 1622 }, { 46263750, 1700, 13000, 1679 }, { 46266250, 1800, 17000, 0 },
			{ 46268750, 3600, 19000, 1000 }, { 46271250, 3000, 23000, 0 }, { 46257500, 2700, 12000, 0 },
			{ 46260000, 2500, 14000, 0 }, { 46262500, 1900, 16000, 1862 }, { 46267500, 2600, 11000, 0 },
			{ 46270000, 3800, 13000, 0 }, { 46272500, 4100, 15000, 0 },
		};
		uq_air = AIR; uq_air_n = (int)(sizeof AIR / sizeof AIR[0]);
		m_tone = uq_tone;
		UI_Go(SCR_CHCHECK);
		settle(1);
		shot("100-chcheck-setup");
		key(KEY_MENU);
		uq_run(45000);
		shot("101-chcheck-running");
		uq_run(80000);
		settle(1);
		shot("102-chcheck-done");
		{
			uint16_t tone = 0;
			uint8_t best = CK_Best(gScratch + 0, &tone);
			static const uint16_t USED[] = { 670, 1413, 1622, 1679, 1000, 1862 };
			bool free_tone = tone >= 974;
			for (unsigned i = 0; i < sizeof USED / sizeof USED[0]; i++)
				if (tone == USED[i])
					free_tone = false;
			/* the channels in their order: 1-7 (0-6), 8-14 (7-13), 15-22 (14-21): 19 is index 18 */
			uq_check(best == 18, "CHANNEL CHECK: the quietest channel the radio may send on (GMRS 19; FRS 8-14 are as quiet but not allowed)");
			uq_check(free_tone, "CHANNEL CHECK: a standard tone from 97.4 Hz up that nobody used");
			printf("     (best %d, tone %d)\n", best, tone);
		}
		key(KEY_UP); key(KEY_UP); key(KEY_UP);
		shot("103-chcheck-done-cursor");
		gSide[0].mode = MODE_VFO; gSide[0].freq = 14652000; side_tune(0);
		key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN);
		key(KEY_MENU);
		uq_check(UI_Now() == SCR_MAIN && gSide[0].freq == 46265000 && gSide[0].rx_tone && gSide[0].rx_tone == gSide[0].tx_tone
		         && gSide[0].shift == 0, "CHANNEL CHECK: MENU tunes A's VFO there, simplex, the tone both ways, home");
		UI_Go(SCR_CHCHECK);
		settle(1);
		shot("104-chcheck-kept");
		key(KEY_0);
		key(KEY_DOWN); key(KEY_DOWN);
		shot("105-chcheck-setup-ham");
		key(KEY_DOWN);
		key(KEY_HASH);
		shot("106-chcheck-setup-mine-5min");
		key(KEY_MENU);
		uq_run(20000);
		shot("107-chcheck-mine-running");
		key(KEY_EXIT);
		settle(1);
		shot("108-chcheck-mine-stopped");
		key(KEY_EXIT);
		m_tone = 0; uq_air_n = 0;
		gSide[0].rx_tone = gSide[0].tx_tone = 0; side_tune(0);
	}

	/* the FM radio with RDS: the clock time and the RadioText under the card, a line at a time */
	{
		const char *t = "NOW PLAYING: SONG TITLE BY THE ARTIST ON WAVE FM";
		memset(&uq_rds, 0, sizeof uq_rds);
		memset(uq_rds.rt, ' ', 64);
		memcpy(uq_rds.rt, t, strlen(t));
		m_fm_name = "WAVE FM"; m_fm = FM_PLAY; m_fm_khz = 100700;
		UI_Go(SCR_FM);
		settle(1);
		shot("120-fm-rds-text-no-time");
		WXT_Set(2026, 12, 19, 23, 58, -16, now_ms);
		now_ms = (now_ms / 2500 + 1) * 2500;
		settle(1);
		shot("121-fm-rds-time-text-1");
		now_ms += 2500;
		settle(1);
		shot("122-fm-rds-time-text-2");
		memset(uq_rds.rt, ' ', 64);
		settle(1);
		shot("123-fm-rds-time-only");
		uq_check(WXT_TimeValid() && WXT_Seconds() / 60 == 15 * 60 + 58, "FM: the clock time from RDS: 15:58 local");
		m_fm = FM_OFF;
		UI_Go(SCR_MAIN);
	}

	/* REPEATER CHECK: a repeater whose tone (100.0) stops when the user lets go, a 1.5 s tail; then one that keeps it */
	{
		static const uint32_t CALLS[][2] = {
			{ 2000, 6000 }, { 16000, 300 }, { 30000, 12000 }, { 50000, 4000 }, { 63000, 2500 }, { 80000, 9000 },
			{ 99000, 700 }, { 110000, 5000 },
		};
		uint16_t med[3] = { 15, 12, 18 };
		uq_check(RC_Median(med, 3) == 15 && RC_Median(med, 2) == 14 && RC_Median(med, 0) == 0, "REPEATER CHECK: the middle value");
		m_tone = uq_tone;
		uq_rpt = CALLS; uq_rpt_n = 8; uq_rpt_tail = 1500; uq_rpt_keep = false;
		gSide[0].freq = 14694000; gSide[0].shift = -1; gSide[0].offset = 60000; side_tune(0);
		UI_Go(SCR_RPTCHK);
		uq_rpt_t0 = now_ms;
		settle(1);
		shot("125-rptchk-start");
		uq_run_rpt(5000);
		shot("126-rptchk-first-call");
		uq_run_rpt(120000);
		shot("127-rptchk-tail");
		key(KEY_MENU);
		shot("128-rptchk-cant-hear");
		key(KEY_MENU);
		/* the same calls, the tone kept through the tail */
		key(KEY_0);
		uq_rpt_t0 = now_ms; uq_rpt_keep = true;
		uq_run_rpt(125000);
		shot("129-rptchk-tone-kept");
		key(KEY_EXIT);
		m_tone = 0;
		gSide[0].freq = 14652000; gSide[0].shift = 0; side_tune(0);
	}

	/* RFI HUNTER: the floor at -121 dBm, then a noise source nearer and nearer: the clicks speed up */
	{
		int c0, c4, c12;
		uq_check(RFI_Rate(0) == 0 && RFI_Rate(1) == 0 && RFI_Rate(2) == 1 && RFI_Rate(8) == 3 && RFI_Rate(20) == 12
		         && RFI_Rate(32) == 40 && RFI_Rate(60) == 40, "RFI HUNTER: clicks a second: none under 1 dB, doubling every 3 dB, 40 at most");
		gSide[0].freq = 12150000; side_tune(0);
		r_dbm = -121;
		UI_Go(SCR_RFI);
		uq_check(uq_dac_open == 1, "RFI HUNTER: the DAC opened for the clicks (not the radio chip's tone)");
		for (int i = 0; i < 600; i++) { r_dbm = -121; now_ms += 10; UI_Tick(); }
		uq_clicks = 0;
		for (int i = 0; i < 500; i++) { r_dbm = -121; now_ms += 10; UI_Tick(); }
		c0 = uq_clicks;
		shot("130-rfi-floor");
		uq_clicks = 0;
		for (int i = 0; i < 500; i++) { r_dbm = -117; now_ms += 10; UI_Tick(); }
		c4 = uq_clicks;
		uq_clicks = 0;
		for (int i = 0; i < 500; i++) { r_dbm = -109 + (i / 13) % 3; now_ms += 10; UI_Tick(); }
		c12 = uq_clicks;
		shot("131-rfi-source-near");
		printf("     (clicks in 5 s: %d at the floor, %d at +4 dB, %d at +12 dB)\n", c0, c4, c12);
		/* expected: 0 a second at the floor, 3 at +4 dB, 24-40 at +12-14 dB (5 s each) */
		uq_check(c0 == 0 && c4 >= 6 && c4 <= 30 && c12 >= 100 && c12 <= 210, "RFI HUNTER: the clicks speed up as the noise rises");
		for (int i = 0; i < 300; i++) { r_dbm = -116; now_ms += 10; UI_Tick(); }
		shot("132-rfi-peak-hold");
		key(KEY_MENU);
		for (int i = 0; i < 300; i++) { r_dbm = -116; now_ms += 10; UI_Tick(); }
		shot("133-rfi-zeroed");
		key(KEY_STAR);
		shot("134-rfi-how-to");
		key(KEY_STAR);
		key(KEY_HASH);
		shot("135-rfi-quiet");
		key(KEY_EXIT);
		uq_check(uq_dac_open == 0, "RFI HUNTER: the DAC closed when it leaves");
		r_dbm = -130;
		gSide[0].freq = 14652000; side_tune(0);
	}

	/* TIME MACHINE: a blank space; record the Scope round 146.520 (made-up stations), play it back; then another
	 * firmware's data in the space: asked before erasing */
	{
		memset(uq_tm, 0xFF, sizeof uq_tm);
		UI_Go(SCR_TMACH);
		settle(1);
		shot("140-tmach-empty");
		WXT_Set(2026, 12, 19, 23, 5, -16, now_ms);   /* (a clock time from RDS: 3:05 PM) */
		m_air = air_2m;
		key(KEY_MENU);
		uq_check(UI_Now() == SCR_SCOPE && TM_Recording(), "TIME MACHINE: MENU on Record opens the Scope, recording");
		for (int i = 0; i < 160 * 121; i++) {
			now_ms += 10;
			APPS2_Tick(SCR_SCOPE);
			if (i == 40 * 121)
				key(KEY_HASH);                   /* the span wider: a new plan, the same recording */
		}
		settle(1);
		shot("141-tmach-scope-recording");
		uq_check(TM_Rows() >= 150, "TIME MACHINE: a row a sweep");
		key(KEY_EXIT);
		uq_check(UI_Now() == SCR_TMACH && !TM_Recording(), "TIME MACHINE: leaving the Scope stops it, back to the list");
		settle(1);
		shot("142-tmach-list");
		key(KEY_DOWN);
		key(KEY_MENU);
		settle(1);
		shot("143-tmach-play-start");
		key(KEY_MENU);
		for (int i = 0; i < 60; i++)
			frame();
		key(KEY_MENU);
		shot("144-tmach-play-later");
		for (int i = 0; i < 4; i++)
			key(KEY_HASH);
		shot("145-tmach-play-new-span");
		key(KEY_EXIT);
		key(KEY_EXIT);
		/* the Scope's 5: recording on and off there */
		UI_Go(SCR_SCOPE);
		key(KEY_5);
		uq_check(TM_Recording(), "TIME MACHINE: 5 in the Scope starts recording");
		for (int i = 0; i < 3 * 121; i++) { now_ms += 10; APPS2_Tick(SCR_SCOPE); }
		key(KEY_5);
		uq_check(!TM_Recording(), "TIME MACHINE: 5 again stops it");
		UI_Go(SCR_TMACH);
		settle(1);
		shot("146-tmach-two");
		m_air = 0;
		/* someone else's data in the space */
		for (unsigned i = 0; i < sizeof uq_tm; i += 7)
			uq_tm[i] = (uint8_t)(i * 31u);
		UI_Go(SCR_TMACH);
		settle(1);
		shot("147-tmach-other-data");
		key(KEY_MENU);
		shot("148-tmach-erase-ask");
		key(KEY_EXIT);
		uq_check(uq_tm[7] == (uint8_t)(7u * 31u), "TIME MACHINE: EXIT keeps the other data untouched");
		key(KEY_MENU);
		key(KEY_MENU);
		for (int i = 0; i < 20; i++) { now_ms += 10; UI_Tick(); }
		shot("149-tmach-erasing");
		for (int i = 0; i < 80; i++) { now_ms += 10; UI_Tick(); }
		settle(1);
		shot("149b-tmach-erased");
		uq_check(TM_Space() == TMS_OURS && !uq_tm_outside, "TIME MACHINE: erased on MENU, the mark written, nothing outside its space");
		key(KEY_EXIT);
	}

	/* DIRECTION: the bearing from sector levels (cardioids pointing every way, 16 and 8 sectors), then whole turns */
	{
		int worst16 = 0, worst8 = 0;
		for (int at = 0; at < 360; at += 7) {
			for (int n = 8; n <= 16; n += 8) {
				uint16_t lvl[16], weak, spread, b;
				int err;
				for (int i = 0; i < n; i++) {
					double c = uq_cos(i * 360.0 / n - at);
					lvl[i] = (uint16_t)(2 * (48 + 18 * (0.5 + 0.5 * c) * (0.5 + 0.5 * c)) + 0.5);
				}
				b = DF_Bearing(lvl, (uint8_t)n, &weak, &spread);
				err = (int)b - at;
				err = err > 180 ? err - 360 : err < -180 ? err + 360 : err;
				err = err < 0 ? -err : err;
				if (n == 16 && err > worst16) worst16 = err;
				if (n == 8 && err > worst8) worst8 = err;
			}
		}
		uq_check(worst16 <= 6 && worst8 <= 12, "DIRECTION: the bearing from 16 sectors within 6 degrees, from 8 within 12");
		printf("     (worst %d and %d degrees)\n", worst16, worst8);
	}
	{
		int facing;
		uint32_t t0;
		uq_df_at = 125;
		UI_Go(SCR_DFIND);
		settle(1);
		shot("110-direction-intro");
		key(KEY_MENU);
		settle(5);
		shot("111-direction-count-in");
		settle(25);                               /* the 3 s count-in is over */
		t0 = now_ms;
		for (uint32_t t = 0; t < 20500; t += 10) {   /* the turn: steady, right, 20 s */
			facing = (int)((now_ms - t0) * 360 / 20000);
			r_dbm = uq_df_level(facing);
			now_ms += 10;
			UI_Tick();
			if (t == 9000)
				shot("112-direction-turning");
		}
		settle(1);
		shot("113-direction-result");
		{
			/* the result's arrow, from the screen: the orange pixels' mean direction from the centre */
			double sx = 0, sy = 0;
			int n = 0;
			for (int y = 30; y < 108; y++)
				for (int x = 20; x < 108; x++) {
					uint16_t v = lcd[y * 128 + x];
					if (v == C_ORANGE) {
						sx += x - 64; sy += y - 69; n++;
					}
				}
			uq_check(n > 20 && sx > 0 && sy > 0 && sy * 0.4 < sx * 1.0 && sx * 0.3 < sy * 1.0,
			         "DIRECTION: a turn with the transmitter 125 degrees right: the arrow points down and right");
		}
		key(KEY_HASH);
		settle(1);
		shot("114-direction-steps-intro");
		key(KEY_MENU);
		uq_df_at = 270;
		for (int i = 0; i < 8; i++) {
			r_dbm = uq_df_level(i * 45);
			if (i == 3)
				shot("115-direction-step-4");
			key(KEY_MENU);
			for (int t = 0; t < 110; t++) {
				r_dbm = uq_df_level(i * 45);
				now_ms += 10;
				UI_Tick();
			}
		}
		settle(1);
		shot("116-direction-steps-result");
		key(KEY_MENU);                            /* again, close to it (S9+40): the readings flatten */
		for (int i = 0; i < 8; i++) {
			key(KEY_MENU);
			for (int t = 0; t < 110; t++) {
				r_dbm = -33 + uq_df_level(i * 45) / 40;
				now_ms += 10;
				UI_Tick();
			}
		}
		settle(1);
		shot("117-direction-too-strong");
		r_dbm = -130;
		key(KEY_EXIT);
	}

	/* SAT: the table; SO-50 followed: at the rise's shift with its arming tone, the clock from AOS, a transmission
	 * (armed: its access tone after it), the middle marked, the downlink trimmed, the app left and come back to; a rise
	 * typed on the RDS clock starting itself; ISS voice (listen only); the side given back */
	{
		WxTune own;
		const WxTune *t = &gSide[0].t;
		gActive = 0;
		gSide[0].mode = MODE_VFO; gSide[0].freq = 14652000; side_tune(0);
		own = gSide[0].t;
		UI_Go(SCR_SAT);
		settle(1);
		shot("160-sat-list");
		uq_check(!UQ_Ptt(), "SAT: PTT does nothing from the table");
		key(KEY_DOWN);
		key(KEY_DOWN);
		shot("161-sat-list-so50");
		key(KEY_MENU);
		shot("162-sat-so50-ready");
		uq_check(t->rx == 43680501u && t->tx == 14584666u && t->tx_tone == 744 && !t->rx_tone && !t->narrow,
		         "SAT: SO-50 at the rise: hears 436.8050 (+10.0 kHz), sends 145.8467 (-3.3 kHz) with 74.4 Hz to arm it, wide");
		uq_check(UQ_Ptt(), "SAT: PTT talks from the pass page (app.c: on the shown side, through the gate)");
		key(KEY_1);
		for (int i = 0; i < 18000; i++) { now_ms += 10; UI_Tick(); }
		shot("163-sat-so50-pass-3min");
		printf("     (3:00 into an 11:00 pass: hears %u, sends %u)\n", (unsigned)t->rx, (unsigned)t->tx);
		uq_check(t->rx + 50u >= 43680069u && t->rx <= 43680069u + 50u && t->tx == 14584810u,
		         "SAT: 3 minutes into the pass: the downlink within 0.5 kHz of the model's +5.7 kHz, the uplink on it");
		r_tx = true;
		for (int i = 0; i < 100; i++) { now_ms += 10; UI_Tick(); }
		shot("164-sat-so50-tx");
		for (int i = 0; i < 120; i++) { now_ms += 10; UI_Tick(); }
		r_tx = false;
		now_ms += 10; UI_Tick();
		shot("165-sat-so50-armed");
		uq_check(t->tx_tone == 670, "SAT: after 2 s sent with 74.4 Hz (armed), its access tone 67.0 Hz");
		for (int i = 0; i < 11780; i++) { now_ms += 10; UI_Tick(); }   /* 5:00 since the rise */
		key(KEY_2);
		uq_check(t->rx == 43679500u && t->tx == 14585000u, "SAT: 2 at 5:00: the middle of a 10:00 pass now, no shift");
		key(KEY_UP);
		key(KEY_UP);
		shot("166-sat-so50-trim");
		printf("     (up twice at the middle: hears %u, sends %u)\n", (unsigned)t->rx, (unsigned)t->tx);
		uq_check(t->rx >= 43679595u && t->rx <= 43679605u && t->tx >= 14584998u && t->tx <= 14585002u,
		         "SAT: up twice while the clock runs: the downlink 1.0 kHz up, the uplink on the model");
		key(KEY_MENU);
		shot("167-sat-help");
		key(KEY_MENU);
		UI_Go(SCR_MAIN);
		uq_check(!memcmp(t, &own, sizeof own), "SAT: leaving gives the side its own tune back");
		UI_Go(SCR_SAT);
		settle(1);
		uq_check(t->rx > 43679000u && t->rx < 43681100u && UQ_Ptt(), "SAT: opened again: the same pass, its clock ran on");
		WXT_Set(2026, 12, 19, 23, 30, -16, now_ms);   /* the RDS clock: 3:30 PM */
		key(KEY_4);
		key(KEY_1); key(KEY_5); key(KEY_4);
		shot("168-sat-rise-at");
		key(KEY_2);
		key(KEY_MENU);
		for (int i = 0; i < 100; i++) { now_ms += 10; UI_Tick(); }
		shot("169-sat-rises-in");
		uq_check(t->rx == 43680261u, "SAT: a rise typed for 15:42 (12 minutes on): waiting at the rise's shift");
		for (int i = 0; i < 72000 + 12000; i++) { now_ms += 10; UI_Tick(); }
		shot("170-sat-pass-by-itself");
		printf("     (2 minutes after the typed rise: hears %u)\n", (unsigned)t->rx);
		uq_check(t->rx + 50u >= 43680075u && t->rx <= 43680075u + 50u, "SAT: the clock started by itself at 15:42: 2 minutes on, +5.7 kHz");
		key(KEY_EXIT);
		uq_check(!memcmp(t, &own, sizeof own), "SAT: EXIT to the table gives the side its own tune back");
		key(KEY_UP);
		key(KEY_MENU);
		shot("171-sat-iss-voice");
		uq_check(t->rx == 14580349u && !t->tx && !UQ_Ptt(), "SAT: ISS voice: hears 145.8035 at the rise, nothing to send, PTT does nothing");
		key(KEY_EXIT);
		key(KEY_EXIT);
		uq_check(UI_Now() != SCR_SAT && !memcmp(t, &own, sizeof own), "SAT: closed, the side as it was");
	}
}
