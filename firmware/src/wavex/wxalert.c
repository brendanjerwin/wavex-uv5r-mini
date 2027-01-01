/* WaveX Mini / wavexradio.com: WEATHER WARNINGS IN WORDS (0.2.0; SCR_ALERTS). NOAA Weather Radio sends each warning's
 * data as a burst of tones (SAME, wxsame.h) three times, then a 1050 Hz tone for about ten seconds, then the voice.
 * This listens for both and says the warning in plain words: on the screen, with an alarm, and with the voice if that is
 * on. Off by default. Receive only. Our own code.
 *
 * What the radio can hear: the received sound doesn't reach the CPU. So the tones have to be read by the radio chip:
 *  - the data by its FSK modem. The register notes the UV-K5 community keeps for this chip (BK4819) name a "NOAA SAME"
 *    receive setting (REG_58: receive mode 0 with bandwidth 2) and the rate in REG_72; nobody is known to have used it on
 *    the air. SET[] has it and two other settings that might hear it. When a warning's tone was heard and no data before
 *    it, the next setting is used from then on (gX.wx_same), so the weekly tests find the one that works by themselves.
 *  - the 1050 Hz tone by the chip's selective-call decoder (REG_24 without its DTMF bit, REG_09's sixteen tones set to
 *    ours), and by the sound's level (REG_6F), which nothing but a tone keeps still for seconds.
 * The Check page shows live what comes of each.
 *
 * gX.wx_alert: 1 while the Weather app or this page is open; 2 also in the background: with nothing going on (home or
 * the apps' page, squelch shut, no scan, no FM radio, no text) the receiver looks at the weather channel for 0.7 s every
 * 8 s. The 1050 Hz tone lasts longer than that, so one look always meets it; a header only when a look happens to meet
 * its start, so in the background it is mostly "a warning was sent, listen" and then the broadcast itself. The cost: a
 * call can be heard up to 0.7 s late. A weekly test only gives a line in the list. */
#include "wavex/ext.h"
#include "wavex/snd.h"
#include "wavex/wxsame.h"
#include "wavex/wxtime.h"
#include "driver/bk4819.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "store/settings.h"

#define R(r)     BK4819_ReadRegister(r)
#define W(r, v)  BK4819_WriteRegister(r, (uint16_t)(v))

#define EVERY_MS 8000u                       /* the background's looks */
#define NONE_MS  30000u                      /* no weather station there: seldom */
#define LOOK_MS  700u
#define STAY_MS  4000u                       /* something is there: this long after its last sign */
#define LISTEN_MS 240000u                    /* the broadcast after a warning, at most */
#define KEEP     4u

/* ways to set the chip's modem up for 520.83 bit/s, 1562.5 / 2083.3 Hz: REG_58, REG_70, REG_71 */
static const uint16_t SET[][3] = {
	{ 0x00C5, 0x00E0, 0 },                   /* "NOAA SAME": receive mode 0, bandwidth 2 */
	{ 0x3FC3, 0x80E0, 21507 },               /* as Bell 202 is heard with it (1200/1800, the other tone in REG_71: 2083.3 Hz) */
	{ 0x33C7, 0x00E0, 0 },                   /* 1200/2400, bandwidth 3 */
};
#define SETS (sizeof SET / sizeof SET[0])
#define RATE 0x1501u                         /* 520.83 x 10.32444 */
#define SYNC 0xD5D5u                         /* AB AB, lowest bit first */
static const uint8_t KEPT[] = { 0x24, 0x58, 0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x70, 0x71, 0x72 };
#define FLAGS (BK4819_INT_FSK_RX | 0x0800u)

/* REG_09: 128 cos(2 pi f / 8463 Hz) for sixteen tones: number 5 is 1050 Hz, none of the others near it or the data's */
static const uint8_t TONES[16] = { 0x7D, 0x77, 0x70, 0x69, 0x63, 0x5B, 0x50, 0x3C, 0x27, 0x13, 0xEF, 0xD3, 0xBA, 0xA7, 0x98, 0x8A };
/* 270 520 690 820 930 1050 1210 1460 1700 1910 2300 2600 2900 3150 3400 3700 Hz */
static const uint8_t DTMF[16] = { 0x6F, 0x6B, 0x67, 0x62, 0x50, 0x47, 0x3A, 0x2C, 0x41, 0x37, 0x25, 0x17, 0xE4, 0xCB, 0xB5, 0x9F };
#define TONE_1050 5u

enum { W_IDLE = 0, W_ASK, W_LOOK, W_STAY, W_ALARM, W_SAY, W_LISTEN };   /* from W_ASK on the receiver is ours */
static uint8_t  s_w;
static bool     s_modem, s_sync;
static uint16_t s_keep[sizeof KEPT];
static uint32_t s_t, s_next, s_sign, s_since;/* this state's start; the next look; the last sign of data or tone; hearing since */
static WxSame   s_same;
static WxAlert  s_al[KEEP];
static uint8_t  s_n, s_new;                  /* kept; not looked at yet */
static uint32_t s_data_ms, s_tone_ms;        /* the last header begun, the last alert tone reported (0: none) */
static uint8_t  s_step;
/* the sound's level */
static uint8_t  s_lv, s_lo, s_hi, s_loud, s_quiet, s_code;
static uint32_t s_still;                     /* the level hasn't moved since */
static bool     s_cthit;
/* for the check page */
static uint16_t s_syncs, s_words, s_raw[4], s_kcodes;
enum { V_LIST = 0, V_CARD, V_CHECK };
static uint8_t  s_view, s_sel, s_card;

extern const uint32_t WX_FREQ[7];            /* apps.c */
static uint32_t freq(void) { return WX_FREQ[gX.wx_ch < 7u ? gX.wx_ch : 0]; }

/* ------------------------------------------------------------------------------------------- the chip */
static void rearm(void)
{
	W(0x59, 0x4000);
	BK4819_TakeFlags(FLAGS);
	W(0x59, 0x1000);
	s_sync = false;
}

static void modem(bool on)
{
	if (on == s_modem)
		return;
	if (on) {
		const uint16_t *s = SET[gX.wx_same < SETS ? gX.wx_same : 0];
		for (unsigned i = 0; i < sizeof KEPT; i++)
			s_keep[i] = R(KEPT[i]);
		W(0x70, s[1]);
		if (s[2])
			W(0x71, s[2]);
		W(0x72, RATE);
		W(0x58, s[0]);
		W(0x5A, SYNC);
		W(0x5B, SYNC);
		W(0x5C, 0x5625);                     /* no CRC of the chip's */
		W(0x5D, 0x2B20);                     /* 300 bytes at most (bits 7-5: the length's top bits) */
		W(0x5E, 0x0201);                     /* a word at a time */
		for (unsigned i = 0; i < 16u; i++)
			W(0x09, i << 12 | TONES[i]);
		W(0x24, 0x87EF);                     /* the selective-call decoder: as DTMF's setting, bit 4 clear */
		W(0x3F, R(0x3F) | FLAGS);
		WXS_Reset(&s_same);
		s_lv = 0;
		s_still = s_since = SYSTEM_Ms();
		s_lo = s_hi = 0;
		s_cthit = false;
		rearm();
	} else {
		W(0x59, 0);
		W(0x3F, R(0x3F) & ~FLAGS);
		for (unsigned i = 0; i < 16u; i++)
			W(0x09, i << 12 | DTMF[i]);
		for (unsigned i = 0; i < sizeof KEPT; i++)
			W(KEPT[i], KEPT[i] == 0x59 ? s_keep[i] & 0x07FFu : s_keep[i]);
		BK4819_TakeFlags(FLAGS);
	}
	s_modem = on;
}

/* on the weather channel; shut: nothing on the speaker whatever is heard (a tone asked for that is never there) */
static void tune(bool open)
{
	WxTune t = { 0 };
	t.rx = freq();
	t.squelch = gStock.raw[SET_SQUELCH] > 9 ? 3 : gStock.raw[SET_SQUELCH];
	if (!open)
		t.rx_tone = 670;
	WR_Tune(&t);
}

/* ------------------------------------------------------------------------------------------- the list */
static bool alarm_worth(const WxAlert *a) { return WXS_Kind(a) == WXS_K_WARNING; }

/* "Severe Storm Warning": for the island, and for the voice (it has that word) */
static void short_name(const WxAlert *a, char *b, int max)
{
	int k = 0;

	WXS_Name(a, b, max);
	for (int i = 0; b[i]; i++) {
		if (b[i] == 'T' && b[i + 1] == 'h' && b[i + 2] == 'u') {
			i += 7;                          /* Thunder-storm */
			b[k++] = 'S';
			continue;
		}
		b[k++] = b[i];
	}
	b[k] = 0;
}

static void say(const WxAlert *a)
{
	char b[52] = "weather warning, ";

	short_name(a, b + 17, 30);
	TALK_Say(b);
}

static void raise_it(WxAlert *a, uint32_t now)
{
	char n[30];
	uint8_t kind = WXS_Kind(a);

	a->ms = now;
	for (uint8_t i = 0; i < s_n; i++) {      /* the third copy of one that two had given already */
		WxAlert *o = &s_al[i];
		if (a->copies && o->copies && o->code[0] == a->code[0] && o->code[1] == a->code[1] && o->code[2] == a->code[2]
		    && o->day == a->day && o->hh == a->hh && o->mm == a->mm && o->place[0] == a->place[0])
			return;
	}
	for (uint8_t i = s_n < KEEP ? s_n : KEEP - 1u; i; i--)
		s_al[i] = s_al[i - 1u];
	s_al[0] = *a;
	if (s_n < KEEP)
		s_n++;
	if (s_new < KEEP)
		s_new++;
	s_sel = 0;
	short_name(a, n, sizeof n);
	if (kind == WXS_K_TEST) {
		UI_Note(n, C_DIM);                   /* the weekly test: a line, no sound */
		return;
	}
	APP_Beep();                              /* the light on */
	UI_Note(n, kind == WXS_K_WARNING ? C_RED : C_ORANGE);
	if (!alarm_worth(a)) {
		SND_Play(1320, 180);
		return;
	}
	s_card = 0;
	if (UI_Now() != SCR_ALERTS)
		UI_Open(SCR_ALERTS);
	if (UI_Now() == SCR_ALERTS)
		s_view = V_CARD;
	/* the alarm, then the voice, then the broadcast, until EXIT */
	modem(false);
	s_w = W_ALARM;
	s_t = now;
	s_step = 0;
	WR_Cover(false);
	tune(false);
}

/* ------------------------------------------------------------------------------------------- what the chip gives */
static void hear(uint32_t now)
{
	WxAlert a;
	uint16_t f;
	uint8_t lv;
	bool got = false;

	if (R(0x58) != SET[gX.wx_same < SETS ? gX.wx_same : 0][0] || (R(0x3F) & FLAGS) != FLAGS) {
		s_modem = false;                     /* someone else set the chip up: ours again */
		modem(true);
	}
	for (int i = 0; i < 4 && (f = BK4819_TakeFlags(FLAGS)) != 0; i++) {
		if (f & BK4819_INT_FSK_SYNC) {
			s_sync = true;
			s_syncs++;
			s_sign = now;
		}
		if ((f & BK4819_INT_FSK_FULL) && s_sync) {
			uint16_t w = R(0x5F);
			s_words++;
			for (int k = 3; k; k--)
				s_raw[k] = s_raw[k - 1];
			s_raw[0] = w;
			got |= WXS_Word(&s_same, w, now, &a);
			if (s_same.on)
				s_data_ms = s_sign = now;
		}
		if (f & 0x0800u) {
			s_code = (uint8_t)(R(0x0B) >> 8 & 15u);
			if (s_code == TONE_1050) {
				s_kcodes++;
				s_cthit = true;
				s_sign = now;
			}
		}
		if (f & BK4819_INT_FSK_RX_DONE) {
			WXS_Lost(&s_same, now);
			rearm();
		}
	}
	/* data that has turned into nothing: ready for the next preamble */
	if (s_sync && !s_same.on && now - s_sign > 600u) {
		WXS_Lost(&s_same, now);
		rearm();
	} else if (s_sync && !s_same.on && s_same.copy && now - s_same.last < 60u)
		rearm();                             /* a header has ended: the next one's sync */
	got |= WXS_Tick(&s_same, now, &a);

	/* the level: still for seconds, and as loud as speech gets, is the alert tone */
	lv = (uint8_t)(R(0x6F) & 0x7Fu);
	s_lv = lv;
	if (lv > s_loud)
		s_loud = lv;
	if (lv < s_quiet || !s_quiet)
		s_quiet = lv;
	if (lv < s_lo)
		s_lo = lv;
	if (lv > s_hi)
		s_hi = lv;
	if (s_hi - s_lo > 2) {
		s_lo = s_hi = lv;
		s_still = now;
		s_cthit = false;
	} else if (now - s_still >= 400u && lv + 6u >= s_loud)
		s_sign = now;
	if (got) {
		s_since = now;
		raise_it(&a, now);
		return;
	}
	if (lv + 6u >= s_loud && now - s_still >= (s_cthit ? 1200u : 2500u) && (s_cthit || s_loud >= s_quiet + 8u)
	    && !s_same.on && (!s_tone_ms || now - s_tone_ms > 60000u) && (!s_n || !s_al[0].copies || now - s_al[0].ms > 60000u)) {
		s_tone_ms = now | 1u;
		if ((!s_data_ms || now - s_data_ms > 30000u) && now - s_since > 20000u) {
			gX.wx_same = (uint8_t)((gX.wx_same + 1u) % SETS);       /* its data went by unheard: another setting */
			EXT_SaveSoon();
		}
		for (unsigned i = 0; i < sizeof a; i++)
			((uint8_t *)&a)[i] = 0;
		raise_it(&a, now);
	}
}

/* ------------------------------------------------------------------------------------------- the background */
bool ALERT_Holds(void) { return s_w != W_IDLE || s_modem; }   /* (the modem is one: TEXT lets go of it) */
bool ALERT_Hold(void) { return s_modem && s_same.on; }

static void release(void)
{
	bool was = s_w > W_ASK;
	modem(false);
	WR_Cover(false);
	s_w = W_IDLE;
	s_next = SYSTEM_Ms() + EVERY_MS;
	if (was) {
		WR_Mute(false);
		gListen = gActive;
		DW_Reset();
		if (UI_Now() != SCR_ALERTS || s_view != V_CHECK)
			APP_Retune();
	}
}

bool ALERT_TxBegin(void)                     /* PTT or data is about to send: the chip as it was, the receiver back */
{
	bool held = s_w > W_ASK;
	if (held)
		release();
	else
		modem(false);
	return held;
}

static bool idle(uint32_t now)               /* nothing that a look at the weather would disturb */
{
	Screen_t s = UI_Now();
	(void)now;
	return (s == SCR_MAIN || s == SCR_APPS) && !APP_Transmitting() && !WR_Open() && !WR_Carrier() && !WR_MonitorOn() && !SCAN_On()
	       && !FM_On() && !gEntryN && gListen == gActive && !TALK_Speaking() && !SND_Playing() && TXR_State() <= TXR_LISTEN && !BATT_Empty();
}

static bool app_here(void)                   /* the Weather app, or this page's list: hears while the radio is on the channel */
{
	uint32_t f = WR_TunedRx();
	return UI_Now() == SCR_WEATHER && gX.wx_alert && f >= 16240000u && f <= 16255000u && !APP_Transmitting();
}

void ALERT_Tick(void)
{
	uint32_t now = SYSTEM_Ms();

	if (s_w > W_ASK && s_w != W_ALARM && s_w != W_SAY && WR_TunedRx() != freq()) {
		WR_Cover(false);
		modem(false);                        /* a key moved the receiver: it is where it was asked to be */
		WR_Mute(false);
		s_w = W_IDLE;
		s_next = now + EVERY_MS;
		return;
	}
	switch (s_w) {
	case W_IDLE:
		if (app_here() || (UI_Now() == SCR_ALERTS && s_view == V_CHECK)) {
			modem(true);
			hear(now);
			return;
		}
		modem(false);
		if (gX.wx_alert != 2u) {
			s_next = now + EVERY_MS;
			return;
		}
		if ((int32_t)(now - s_next) < 0 || !idle(now))
			return;
		s_w = W_ASK;                         /* TEXT and dual watch let go (APPS2_HoldsRadio): the next tick it is ours */
		return;
	case W_ASK:
		if (!idle(now)) {
			s_w = W_IDLE;
			s_next = now + 1000u;
			return;
		}
		tune(false);
		WR_Cover(true);
		s_w = W_LOOK;
		s_t = now;
		s_sign = 0;
		return;
	case W_LOOK:
		if (UI_Now() != SCR_MAIN && UI_Now() != SCR_APPS) {
			release();
			return;
		}
		if (now - s_t < 60u)
			return;                          /* the synthesizer and the level settle */
		if (!s_modem) {
			if (BK4819_GetRSSI() < 2u * (160u - 118u)) {
				release();                   /* no weather station there */
				s_next = now + NONE_MS;
				return;
			}
			modem(true);
		}
		hear(now);
		if (s_w == W_LOOK && now - s_t >= LOOK_MS) {
			if (s_sign && now - s_sign < 300u) {
				s_w = W_STAY;
				s_t = now;
			} else
				release();
		}
		return;
	case W_STAY:
		hear(now);
		if (s_w == W_STAY && (now - s_sign > STAY_MS || now - s_t > 25000u || (UI_Now() != SCR_MAIN && UI_Now() != SCR_APPS)))
			release();
		return;
	case W_ALARM:                            /* two tones in turn for 4 s */
		if (UI_Now() != SCR_ALERTS) {
			release();
			return;
		}
		if (now - s_t >= s_step * 250u) {
			if (s_step++ < 16u)
				SND_Play(s_step & 1u ? 960 : 1280, 250);
			else {
				SND_Stop();
				s_w = W_SAY;
				s_t = now;
				s_step = 0;
			}
		}
		return;
	case W_SAY:
		if (!s_step && now - s_t >= 100u) {
			s_step = 1;
			if (s_card < s_n)
				say(&s_al[s_card]);
		}
		if (s_step && !TALK_Speaking()) {
			tune(true);                      /* the broadcast */
			s_w = W_LISTEN;
			s_t = now;
		}
		if (UI_Now() != SCR_ALERTS)
			release();
		return;
	default:                                 /* W_LISTEN */
		modem(true);
		hear(now);
		if (UI_Now() != SCR_ALERTS || now - s_t > LISTEN_MS)
			release();
		return;
	}
}

/* ------------------------------------------------------------------------------------------- the screen */
static void clock_text(char *b, int m)       /* minutes of the day: "5:45 PM" */
{
	int h;
	m = (m % 1440 + 1440) % 1440;
	h = m / 60;
	wx_dec(b, (uint32_t)(h % 12 ? h % 12 : 12), 0);
	wx_cat(b, ":");
	wx_dec(b + wx_strlen(b), (uint32_t)(m % 60), 2);
	wx_cat(b, h < 12 ? " AM" : " PM");
}

static void span_text(char *b, unsigned min) /* "45 min", "1 h 30 min" */
{
	b[0] = 0;
	if (min >= 60u) {
		wx_dec(b, min / 60u, 0);
		wx_cat(b, " h");
		if (!(min % 60u))
			return;
		wx_cat(b, " ");
	}
	wx_dec(b + wx_strlen(b), min % 60u, 0);
	wx_cat(b, " min");
}

static void ago_text(char *b, uint32_t ms)
{
	unsigned m = (SYSTEM_Ms() - ms) / 60000u;
	if (!m) {
		wx_strcpy(b, "just now", 24);
		return;
	}
	span_text(b, m);
	wx_cat(b, " ago");
}

static uint16_t col_of(const WxAlert *a)
{
	switch (WXS_Kind(a)) {
	case WXS_K_WARNING: return C_RED;
	case WXS_K_WATCH:   return C_ORANGE;
	case WXS_K_TEST:    return C_GRAY;
	default:            return C_YELLOW;
	}
}

/* rows: how, the channel, the alerts, the check page */
static uint8_t rows(void) { return (uint8_t)(3u + s_n); }
#define ROW_H 17

static void draw_list(void)
{
	static const char *const HOW[3] = { "Off", "Weather app", "Watch" };
	uint8_t n = rows(), top = s_sel >= 5u ? (uint8_t)(s_sel - 4u) : 0;
	char b[32], v[24];

	UI_Title("Warnings");
	gfx_rrect(3, 30, 122, (n < 5 ? n : 5) * ROW_H, 10, C_CARD);
	for (uint8_t r = 0; r < 5 && top + r < n; r++) {
		uint8_t i = (uint8_t)(top + r);
		int y = 30 + r * ROW_H, right = 120;
		if (i == s_sel)
			gfx_rrect(4, y + (r == 0), 120, ROW_H - 1, 8, C_SEL);
		v[0] = 0;
		if (i == 0) {
			gfx_tile(IC_ALERT, 7, y + 2, 13, 9, C_ORANGE);
			wx_strcpy(b, "Listen", sizeof b);
			wx_strcpy(v, HOW[gX.wx_alert <= 2 ? gX.wx_alert : 0], sizeof v);
		} else if (i == 1) {
			gfx_tile(IC_WEATHER, 7, y + 2, 13, 9, C_CYAN);
			wx_strcpy(b, "Channel", sizeof b);
			wx_strcpy(v, "WX1", sizeof v);
			v[2] = (char)('1' + gX.wx_ch);
		} else if (i == n - 1u) {
			gfx_tile(IC_CHECK, 7, y + 2, 13, 9, C_GREEN);
			wx_strcpy(b, "Check", sizeof b);
			wx_strcpy(v, "what it hears", sizeof v);
		} else {
			const WxAlert *a = &s_al[i - 2u];
			gfx_tile(IC_ALERT, 7, y + 2, 13, 9, col_of(a));
			short_name(a, b, sizeof b);
			gfx_text_fit(gfx_text_w(&F_ROW, b) <= 96 ? &F_ROW : &F_SMALLB, 24, y + 12, 98, b, C_TEXT);
			continue;
		}
		right = gfx_text_r(&F_SMALL, right, y + 12, v, i == s_sel ? C_TEXT : C_DIM);
		gfx_text_fit(&F_ROW, 24, y + 12, right - 28, b, C_TEXT);
	}
	wx_freq(b, freq());
	b[7] = 0;
	wx_cat(b, " MHz   MENU next");
	UI_Hint(s_sel == 0 ? (gX.wx_alert == 2 ? "A call may start 0.7 s late" : gX.wx_alert ? "While Weather is open" : "MENU turns it on")
	        : s_sel == 1 ? b : "MENU open   EXIT back");
}

static void draw_card(void)
{
	const WxAlert *a = &s_al[s_card < s_n ? s_card : 0];
	char b[40], t[24];
	int y = 44;

	if (!s_n) {
		s_view = V_LIST;
		draw_list();
		return;
	}
	gfx_rrect(2, 14, 124, 103, 12, C_CARD);
	gfx_rrect(2, 14, 124, 34, 12, col_of(a));
	gfx_fill(2, 36, 124, 12, col_of(a));
	WXS_Name(a, b, sizeof b);
	/* the name, on two lines when it needs them: the last word, or the last two, below */
	if (gfx_text_w(&F_TITLE, b) <= 114)
		gfx_text_c(&F_TITLE, 64, 36, b, RGB(255, 255, 255));
	else {
		const WxFont *f = &F_TITLE;
		int k = wx_strlen(b), cut = 0;
		for (int i = 0; i < k; i++)
			if (b[i] == ' ' && i <= k * 2 / 3 + 1)
				cut = i;
		b[cut] = 0;
		if (gfx_text_w(f, b) > 118)
			f = &F_ROW;
		gfx_text_c(f, 64, 29, b, RGB(255, 255, 255));
		gfx_text_c(f, 64, 43, b + cut + 1, RGB(255, 255, 255));
	}
	y = 60;
	if (!a->copies) {
		gfx_text(&F_ROW, 8, y + 1, "Heard", C_DIM);
		ago_text(t, a->ms);
		gfx_text(&F_ROW, 42, y + 1, t, C_TEXT);
		gfx_text(&F_BODY, 8, y + 18, "The tone sent before a", C_TEXT);
		gfx_text(&F_BODY, 8, y + 30, "warning. Hear the", C_TEXT);
		gfx_text(&F_BODY, 8, y + 42, "broadcast for details.", C_TEXT);
	} else {
		uint8_t max = a->n > 3u ? 2u : a->n;
		if (WXT_TimeValid()) {               /* the time is known: until when */
			wx_strcpy(b, "Until ", sizeof b);
			clock_text(b + 6, a->hh * 60 + a->mm + a->minutes + WXT_Offset() * 30);
		} else {
			wx_strcpy(b, "For ", sizeof b);
			span_text(b + 4, a->minutes);
		}
		gfx_text(&F_ROW, 8, y, b, C_TEXT);
		y += 13;
		for (uint8_t i = 0; i < max; i++, y += 11) {
			WXS_Place(a->place[i], b, sizeof b);
			gfx_text_fit(&F_BODY, 8, y, 114, b, C_TEXT);
		}
		if (a->n > max) {
			wx_strcpy(b, "and ", sizeof b);
			wx_dec(b + 4, (uint32_t)(a->n - max), 0);
			wx_cat(b, " more places");
			gfx_text(&F_BODY, 8, y, b, C_DIM);
			y += 11;
		}
		wx_strcpy(b, a->from, sizeof b);
		wx_cat(b, "  ");
		ago_text(t, a->ms);
		wx_cat(b, t);
		gfx_text(&F_SMALL, 8, 112, b, C_DIM);
	}
	UI_Hint(s_w == W_LISTEN ? "Broadcast on   EXIT ends" : "EXIT back");
}

static char hex(unsigned v) { return "0123456789ABCDEF"[v & 15u]; }

static void draw_check(void)
{
	char b[32];

	wx_strcpy(b, "Check WX1", sizeof b);
	b[8] = (char)('1' + gX.wx_ch);
	gfx_text(&F_ROW, 5, 25, b, C_TEXT);
	wx_strcpy(b, "-", sizeof b);
	wx_dec(b + 1, (uint32_t)-WR_Dbm(), 0);
	wx_cat(b, " dBm");
	gfx_text_r(&F_SMALL, 123, 25, b, WR_Dbm() > -100 ? C_GREEN : C_DIM);
	gfx_rrect(3, 29, 122, 86, 10, C_CARD);
	{
		static const char *const L[6] = { "Syncs", "Words", "Headers", "1050 Hz", "Level", "Setting" };
		uint16_t v[6] = { s_syncs, s_words, s_same.headers, s_kcodes, s_lv, (uint16_t)(gX.wx_same + 1u) };
		for (int i = 0; i < 6; i++) {
			int cx = i & 1 ? 67 : 8, cy = 40 + i / 2 * 12;
			gfx_text(&F_SMALL, cx, cy, L[i], C_DIM);
			wx_dec(b, v[i], 0);
			gfx_text_r(&F_SMALLB, cx + 53, cy, b, v[i] ? C_TEXT : C_DIM);
		}
	}
	for (int i = 0; i < 4; i++) {
		uint16_t w = s_raw[3 - i];
		char *p = b + i * 5;
		p[0] = hex(w >> 12u); p[1] = hex(w >> 8u); p[2] = hex(w >> 4u); p[3] = hex(w); p[4] = ' ';
	}
	b[19] = 0;
	gfx_text(&F_SMALL, 8, 78, "Raw", C_DIM);
	gfx_text(&F_TINY, 34, 78, b, C_TEXT);
	gfx_text(&F_SMALL, 8, 91, "Text", C_DIM);
	gfx_text_fit(&F_SMALLB, 34, 91, 88, s_same.tail[0] ? s_same.tail : "none yet", s_same.tail[0] ? C_GREEN : C_DIM);
	{                                        /* the level as a bar: a tone holds it still */
		int w = s_lv > 63 ? 63 : s_lv;
		gfx_rrect(8, 97, 112, 5, 2, C_CARD2);
		gfx_rrect(8, 97, 4 + w * 108 / 63, 5, 2, SYSTEM_Ms() - s_still > 1200u ? C_ORANGE : C_BLUE);
	}
	gfx_text(&F_SMALL, 8, 111, SYSTEM_Ms() - s_still > 1200u ? "The sound is steady" : "The weekly test shows it", C_DIM);
	UI_Hint(WX_UP WX_DOWN " setting   EXIT back");
}

static void al_draw(void)
{
	if (s_view == V_CHECK)
		draw_check();
	else if (s_view == V_CARD)
		draw_card();
	else
		draw_list();
}

static void al_open(void)
{
	s_view = V_LIST;
	s_sel = 0;
	s_new = 0;
}

static void al_close(void)
{
	bool check = s_view == V_CHECK;
	modem(false);
	s_view = V_LIST;
	if (s_w > W_ASK)
		release();
	else if (check)
		APP_Retune();
}

static void al_key(uint8_t k, bool lng, bool rpt)
{
	uint8_t n = rows();
	(void)lng;

	if (s_view == V_CHECK) {
		if (k == KEY_EXIT) {
			modem(false);
			s_view = V_LIST;
			gListen = gActive;
			DW_Reset();
			APP_Retune();
		} else if ((k == KEY_UP || k == KEY_DOWN) && !rpt) {
			gX.wx_same = (uint8_t)((gX.wx_same + (k == KEY_UP ? 1u : SETS - 1u)) % SETS);
			EXT_SaveSoon();
			modem(false);
		} else if (k == KEY_MENU)
			s_syncs = s_words = s_kcodes = s_same.headers = 0;
		return;
	}
	if (s_view == V_CARD) {
		if (k == KEY_EXIT) {
			s_view = V_LIST;
			if (s_w > W_ASK)
				release();
		}
		return;
	}
	if (k == KEY_UP)
		s_sel = (uint8_t)(s_sel ? s_sel - 1u : n - 1u);
	else if (k == KEY_DOWN)
		s_sel = (uint8_t)(s_sel + 1u < n ? s_sel + 1u : 0);
	else if (k == KEY_EXIT)
		UI_Back();
	else if (k == KEY_MENU && !rpt) {
		if (s_sel == 0) {
			gX.wx_alert = (uint8_t)((gX.wx_alert + 1u) % 3u);
			EXT_SaveSoon();
		} else if (s_sel == 1) {
			gX.wx_ch = (uint8_t)((gX.wx_ch + 1u) % 7u);
			EXT_SaveSoon();
		} else if (s_sel == n - 1u) {
			if (FM_On())
				FM_Stop();
			SCAN_Stop();
			s_view = V_CHECK;
			s_since = SYSTEM_Ms();
			tune(true);
		} else {
			s_card = (uint8_t)(s_sel - 2u);
			s_view = V_CARD;
		}
	}
}

bool ALERT_CheckOpen(void) { return UI_Now() == SCR_ALERTS && s_view == V_CHECK; }

const ExtApp X_ALERTS = { SCR_ALERTS, false, al_open, al_close, al_draw, 0, al_key, 250 };
