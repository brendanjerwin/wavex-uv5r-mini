/* WaveX Mini / wavexradio.com: DTMF, a dialer: digits typed here go out as DTMF tones inside one transmission that
 * MENU starts, on the shown side's own transmit frequency. Our own code. What is heard is in SIGNALS (sig_signals.c).
 *
 * Sent only when MENU is pressed, never by itself: through app.c's data path (SIG_TxBegin: the TX range, the transmit
 * gate, the start-up arming, the cable, an empty battery, nothing else sending) and sigtx.c's rules on top (ham bands
 * only, never GMRS, the busy lock as PTT has it, never longer than the TX time-out), with the microphone muted. The
 * transmission: 300 ms of carrier, each digit 120 ms of its tone pair (the radio chip's DTMF generator: tone 1 the low
 * group, tone 2 the high) with 80 ms between, 200 ms of carrier after; then unkeyed. Each step starts when the one
 * before has had its full time, so a late tick can't shorten or skip a digit, and the screen waits while a pair is on
 * (SIG_Hold). Any key, cable bytes, the TX time-out or leaving end it sooner. */
#include "wavex/sig.h"
#include "driver/bk4819.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "variant.h"

#define DM_MAX 16u
static char     s_dig[DM_MAX + 1u];
static uint8_t  s_n;
static bool     s_send;                 /* a transmission of ours */
static uint8_t  s_at;                   /* the digit being sent */
static uint8_t  s_ph;                   /* 0 the carrier before, 1 a pair on, 2 the gap after it, 3 the carrier after */
static uint32_t s_pt;                   /* when the step began */
static uint16_t s_r24;
static const char *s_why;               /* the last refusal or end, shown under the digits */
static uint16_t s_why_col;
static uint8_t  s_sent;                 /* transmissions made (the emulator's tests) */
static bool     s_path;                 /* the tone path on in this transmission */

/* the tones: the low group 697-941 Hz, the high 1209-1633 Hz */
static const uint16_t LOW[4] = { 697, 770, 852, 941 }, HIGH[4] = { 1209, 1336, 1477, 1633 };
static const char KEYS[16] = { '1', '2', '3', 'A', '4', '5', '6', 'B', '7', '8', '9', 'C', '*', '0', '#', 'D' };

static int pair_of(char c)
{
	for (int i = 0; i < 16; i++)
		if (KEYS[i] == c)
			return i;
	return -1;
}

static void dm_open(void)
{
	s_send = false;
	s_why = 0;
}

static void stop(const char *why, uint16_t col)
{
	if (s_send) {
		BK4819_WriteRegister(BK4819_REG_70, 0);
		BK4819_WriteRegister(BK4819_REG_24, s_r24);
		SIG_TxEnd();
		s_send = false;
		APP_KeysLetGo();
	}
	if (why) {
		s_why = why;
		s_why_col = col;
	}
}

static void dm_close(void)
{
	stop(0, 0);
}

#define len_ms SIGTX_DtmfMs

static void send(void)
{
	SigTxIn in;
	const WxTune *t = &gSide[gActive].t;
	const char *why;

	if (!s_n) {
		stop("Type the digits first", C_ORANGE);
		return;
	}
	SIG_TxIn(&in, t, len_ms(s_n));
	why = SIGTX_Common(&in);
	if (!why)
		why = SIG_TxBegin(t);
	if (why) {
		stop(why, C_RED);
		return;
	}
	s_r24 = BK4819_ReadRegister(BK4819_REG_24);
	s_send = true;
	s_path = false;
	s_at = 0;
	s_ph = 0;
	s_pt = SYSTEM_Ms();
	s_sent++;
	s_why = 0;
}

/* a digit's pair on: tone 1 the low group, tone 2 the high, both generators on */
static void pair_on(char c)
{
	int p = pair_of(c);

	if (p < 0)
		return;
	if (!s_path) {
		SIG_TxTone(LOW[p >> 2]);                           /* the tone path on (REG_30 C3FA: the microphone out) */
		s_path = true;
	}
	BK4819_WriteRegister(BK4819_REG_24, gVariantRf.dtmf_tx);
	BK4819_WriteRegister(BK4819_REG_71, BK4819_ToneWord(LOW[p >> 2]));
	BK4819_WriteRegister(BK4819_REG_72, BK4819_ToneWord(HIGH[p & 3]));
	BK4819_WriteRegister(BK4819_REG_70, 0xE0E0);               /* both generators, the DTMF generator's gain */
}

static void dm_tick(void)
{
	static const uint16_t STEP[4] = { SIGTX_DTMF_LEAD, SIGTX_DTMF_ON, SIGTX_DTMF_OFF, SIGTX_DTMF_TAIL };
	uint32_t now;
	const char *w;

	if (!s_send)
		return;
	w = SIG_TxWatch();
	if (w) {
		stop(w, C_RED);
		return;
	}
	now = SYSTEM_Ms();
	if (now - s_pt < STEP[s_ph])
		return;
	s_pt = now;
	switch (s_ph) {
	case 0:                                  /* the carrier before: the first pair */
	case 2:                                  /* a gap: the next pair, or the carrier after */
		if (s_ph == 2)
			s_at++;
		if (s_at < s_n) {
			pair_on(s_dig[s_at]);
			s_ph = 1;
		} else
			s_ph = 3;
		break;
	case 1:                                  /* a pair: off, the gap */
		BK4819_WriteRegister(BK4819_REG_70, 0);
		s_ph = 2;
		break;
	default:                                 /* the carrier after: done */
		stop("Sent", C_GREEN);
		break;
	}
}

static bool dm_hold(void)
{
	return s_send && s_ph == 1;              /* a pair on: the screen and the keys wait (at most 120 ms) */
}

static void dm_draw(void)
{
	char b[24];
	const WxTune *t = &gSide[gActive].t;

	b[0] = gActive ? 'B' : 'A';
	b[1] = ' ';
	SIG_Freq(b + 2, t->tx ? t->tx : t->rx);
	if (s_send)
		SIG_Head(b, "Sending", C_RED);
	else
		SIG_Head(b, "Dialer", C_CYAN);
	gfx_rrect(SIG_LIST_X, 29, 122, 36, 10, C_CARD);
	if (s_n) {
		const char *s = s_dig;
		int i;
		while (s[0] && gfx_text_w(&F_TITLE, s) > 110)
			s++;                                 /* a long one: its end */
		gfx_text(&F_TITLE, SIG_LIST_X + 6, 55, s, C_TEXT);
		i = s_send && s_ph && s_at < s_n ? (int)s_at - (int)(s - s_dig) : -1;
		if (i >= 0) {                            /* the digit going out, underlined */
			char one[2] = { s_dig[s_at], 0 }, pre[DM_MAX + 1u];
			int px;
			wx_strcpy(pre, s, (unsigned)i + 1u);
			px = SIG_LIST_X + 6 + gfx_text_w(&F_TITLE, pre);
			gfx_fill(px, 58, gfx_text_w(&F_TITLE, one), 2, C_RED);
		}
	} else
		gfx_text(&F_BODY, SIG_LIST_X + 6, 52, "Type the digits", C_DIM2);
	wx_dec(b, s_n, 0);
	wx_cat(b, " of 16");
	gfx_text_r(&F_SMALL, SIG_LIST_X + 118, 76, b, C_DIM2);
	if (s_why)
		gfx_text_fit(&F_SMALL, SIG_LIST_X + 4, 76, 80, s_why, s_why_col);
	gfx_text_c(&F_SMALL, 64, 92, "0-9  *  #   up: A-D", C_DIM2);
	gfx_text_c(&F_SMALL, 64, 104, "Sent on this side, ham only", C_DIM2);
	UI_Hint(s_send ? "Any key stops" : s_n ? "MENU send   EXIT delete" : "Digits, then MENU");
}

static void add(char c)
{
	if (s_n < DM_MAX) {
		s_dig[s_n++] = c;
		s_dig[s_n] = 0;
	}
	s_why = 0;
}

static void dm_key(uint8_t k, bool lng, bool rpt)
{
	int d;

	(void)lng;
	if (s_send) {                            /* any key ends it */
		if (!rpt)
			stop("Stopped", C_ORANGE);
		return;
	}
	if (rpt && k != KEY_EXIT)
		return;
	d = SIG_Digit(k);
	if (d >= 0) {
		add((char)('0' + d));
		return;
	}
	switch (k) {
	case KEY_STAR:
		add('*');
		break;
	case KEY_HASH:
		add('#');
		break;
	case KEY_UP:                             /* A, B, C, D: the last one turned over, or an A added */
		if (s_n && s_dig[s_n - 1u] >= 'A' && s_dig[s_n - 1u] < 'D')
			s_dig[s_n - 1u]++;
		else if (s_n && s_dig[s_n - 1u] == 'D')
			s_dig[s_n - 1u] = 'A';
		else
			add('A');
		break;
	case KEY_MENU:
		send();
		break;
	case KEY_EXIT:
		if (s_n) {
			s_dig[--s_n] = 0;
			s_why = 0;
		} else if (!rpt)
			UI_Back();
		break;
	default:
		break;
	}
}

/* for the emulator's tests: the digits typed, sending, transmissions made, the digit going out (15: none) */
static uint32_t dm_where(void)
{
	return (uint32_t)s_n | (uint32_t)s_send << 5 | (uint32_t)(s_sent & 15u) << 6
	       | (uint32_t)(s_send && s_ph && s_at < s_n ? s_at : 15u) << 10;
}

const SigApp SIG_APP_DTMF = { dm_open, dm_close, dm_tick, dm_draw, dm_key, dm_hold, dm_where, 500 };
