/* WaveX Mini / wavexradio.com: simple mode: a radio to hand to somebody. A few chosen channels, their name large, the
 * battery and the signal large; UP and DOWN change the channel, PTT talks (unless that is off), the flashlight key lights,
 * * held shows the emergency card. Nothing else does anything, and it is still so after switching off and on. (1.0.5, a tester:
 * for grandchildren) Games, the FM radio and the squelch can be allowed too: MENU then lists them.
 *
 * Leaving: MENU held, then the 4-digit code if one was set. Forgotten: switch on with EXIT held and keep it held 5 s
 * (SIMPLE_Rescue; the update mode's keys are PTT A and the three-line key, so the two can't be mixed up). A cable
 * session with the CPS works too. The page that sets it up is this screen while it is off (Settings, Tools' grid).
 * ui.c go() sends every other screen here while it runs, app.c the keys and PTT. Our own code. */
#include "wavex/ext.h"
#include "wavex/uniq.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "store/channels.h"

#define X0    3
#define Y0    31
#define ROW_H 17
#define ROWS  5
#define SF_NOTX  1u
#define SF_SPEAK 2u
#define SF_GAMES 4u
#define SF_FM    8u
#define SF_SQL   16u
#define SF_BACK  32u                      /* (1.0.6) left with MENU, it is on again at the next switch-on */
#define SF_MORE  (SF_GAMES | SF_FM | SF_SQL)
#define NONE  0xFFFFu
enum { V_RUN = 0, V_CODE, V_MORE, V_SETUP, V_PICK, V_NEWCODE };       /* up to V_MORE: while it runs */
enum { ST_ON = 0, ST_CH, ST_CODE, ST_TX, ST_SPEAK, ST_GAMES, ST_FM, ST_SQL, ST_BACK, ST_SOS, ST_N };

static uint8_t  s_view, s_sel, s_top, s_n, s_more;
static uint8_t  s_digits[4];
static int16_t  s_ch, s_ch_top;
static uint16_t s_num;
static uint32_t s_ms;

bool SIMPLE_On(void) { return gX.simple_on == 1; }

bool SIMPLE_May(uint8_t s)
{
	return (s == SCR_FM && (gX.simple_flags & SF_FM))
	       || ((s == SCR_GAMES || s == SCR_SNAKE || s == SCR_TETRIS || s == SCR_2048) && (gX.simple_flags & SF_GAMES));
}

static uint8_t sql(void) { return gStock.raw[SET_SQUELCH] > 9 ? 3 : gStock.raw[SET_SQUELCH]; }

static bool usable(int i) { return gX.simple_ch[i] != NONE && CHANNEL_Filled(gX.simple_ch[i]); }

static int count(void)
{
	int n = 0;
	for (int i = 0; i < 16; i++)
		n += usable(i);
	return n;
}

static int here(void)                     /* the place in the list of the channel shown, -1: not one of them */
{
	const WxSide *d = &gSide[gActive];
	for (int i = 0; i < 16; i++)
		if (d->mode == MODE_CH && d->ch_ok && usable(i) && gX.simple_ch[i] == d->ch)
			return i;
	return -1;
}

const char *SIMPLE_Ptt(void)
{
	if (gX.simple_flags & SF_NOTX)
		return "No sending here";
	return here() < 0 ? "No channel" : 0;
}

static void to(int i)
{
	WxSide *d = &gSide[gActive];
	d->mode = MODE_CH;
	d->ch = gX.simple_ch[i];
	APP_SideChanged(gActive);
}

static void step(int dir)
{
	int i = here();
	for (int k = 0; k < 16; k++) {
		i = (i < 0 ? (dir > 0 ? 0 : 15) : i + dir + 16) % 16;
		if (usable(i)) {
			to(i);
			if (gX.simple_flags & SF_SPEAK)
				TALK_Channel();
			return;
		}
	}
}

static void sm_open(void)
{
	s_n = 0;
	s_num = 0;
	if (!SIMPLE_On()) {
		s_view = V_SETUP;
		return;
	}
	s_view = V_RUN;
	SCAN_Stop();
	if (!(gX.simple_flags & SF_FM))
		FM_Stop();
	WR_Monitor(false);
	gWxReverse = gWxTalkaround = false;
	APP_SideChanged(0);
	APP_SideChanged(1);
	DW_Reset();
	if (here() < 0)
		for (int i = 0; i < 16; i++)
			if (usable(i)) {
				to(i);
				break;
			}
}

static bool has_code(void) { return gX.simple_pin[0] <= 9u; }

static void leave(void)
{
	gX.simple_on = 0;
	EXT_SaveSoon();
	UI_Go(SCR_MAIN);
	UI_Note("Simple mode off", C_GREEN);
}

void SIMPLE_Rescue(void)
{
	uint32_t t0 = SYSTEM_Ms();
	bool said = false;

	if ((gX.simple_flags & SF_BACK) && count())
		gX.simple_on = 1;
	if (!SIMPLE_On())
		return;
	while (KEYBOARD_Poll() == KEY_EXIT) {
		if (!said) {
			said = true;
			UI_Busy("Simple mode", "Hold EXIT to leave it");
		}
		if (SYSTEM_Ms() - t0 >= 5000u) {
			gX.simple_on = 0;
			gX.simple_flags &= (uint8_t)~SF_BACK;
			EXT_SaveSoon();
			EXT_SaveNow();
			UI_Busy("Simple mode", "Off. Let EXIT go");
			for (t0 = SYSTEM_Ms(); SYSTEM_Ms() - t0 < 1200u;) {
				SYSTEM_WatchdogClear();
				SYSTEM_DelayMs(20);
			}
			return;
		}
		SYSTEM_WatchdogClear();
		SYSTEM_DelayMs(20);
	}
}

/* ------------------------------------------------------------------------------------------- drawing */
static void row(int r, int rows, bool sel, uint8_t icon, uint16_t col, const char *label, const char *val, int sw)
{
	int y = Y0 + r * ROW_H, right = X0 + 117;

	if (sel)
		gfx_rrect(X0 + 1, y + (r == 0), 120, ROW_H - (r == 0 || r == rows - 1), 8, C_SEL);
	else if (r)
		gfx_fill(X0 + 21, y, 98, 1, C_HAIR);
	gfx_tile(icon, X0 + 4, y + 2, 13, 9, col);
	if (sw >= 0) {
		UI_Switch(X0 + 97, y + 2, sw != 0);
		right = X0 + 93;
	} else if (val)
		right = gfx_text_r(&F_BODY, right - 1, y + 12, val, sel ? C_TEXT : C_DIM) - 4;
	{
		int room = right - (X0 + 21);
		gfx_text_fit(gfx_text_w(&F_ROW, label) <= room ? &F_ROW : &F_BODYB, X0 + 21, y + 12, room, label, C_TEXT);
	}
}

static void code_boxes(int y, uint8_t n, bool hide)
{
	for (int i = 0; i < 4; i++) {
		int x = 14 + i * 26;
		char c[2] = { (char)('0' + s_digits[i]), 0 };
		gfx_rrect(x, y, 22, 26, 6, C_CARD2);
		if (i == n)
			gfx_rframe(x, y, 22, 26, 6, 2, C_BLUE);
		if (i < n) {
			if (hide)
				gfx_disc16((x + 11) * 16, (y + 13) * 16, 4 * 16, C_TEXT);
			else
				gfx_text_c(&F_TITLE, x + 11, y + 18, c, C_TEXT);
		}
	}
}

static void run_draw(void)
{
	const WxSide *d = &gSide[gActive];
	bool tx = APP_Transmitting(), rx = WR_Open();
	int i = here(), n = count(), at = 0, dbm = WR_Dbm(), bars = tx ? 5 : !rx ? 0 : dbm < -112 ? 1 : dbm < -100 ? 2 : dbm < -88 ? 3 : dbm < -75 ? 4 : 5;
	uint16_t col = tx ? C_RED : rx ? C_GREEN : C_CARD2;
	uint8_t p = BATT_Percent();
	char b[24];

	gfx_rrect(2, 14, 124, 65, 12, C_CARD);
	if (tx || rx)
		gfx_rframe(2, 14, 124, 65, 12, 2, col);
	if (i < 0) {
		gfx_text_c(&F_TITLE, 64, 36, "No channels", C_TEXT);
		gfx_text_c(&F_SMALL, 64, 50, "None chosen, or deleted.", C_DIM);
		gfx_text_c(&F_SMALL, 64, 60, "Hold MENU to leave, then", C_DIM);
		gfx_text_c(&F_SMALL, 64, 70, "Settings > Simple mode", C_DIM);
	} else {
		const char *nm = d->name;
		const WxFont *f = &F_BIG;
		for (int k = 0; k <= i; k++)
			at += usable(k);
		wx_dec(b, (uint32_t)at, 0);
		wx_cat(b, " of ");
		wx_dec(b + wx_strlen(b), (uint32_t)n, 0);
		gfx_text_c(&F_BODY, 64, 27, b, C_DIM);
		if (!nm[0]) {
			wx_strcpy(b, "Channel ", sizeof b);
			wx_dec(b + 8, d->ch + 1u, 0);
			nm = b;
		}
		if (gfx_text_w(f, nm) > 114)
			f = &F_TITLE;
		if (gfx_text_w(f, nm) > 114)
			f = &F_ROW;
		gfx_text_c(f, 64, 49, nm, C_TEXT);
		{
			const char *t = tx ? "Talking" : rx ? "Someone is talking" : FM_State() == FM_PLAY ? "FM radio is on" : !SIMPLE_Ptt() && !d->rx_only ? "Press PTT to talk" : "Listening only";
			if (tx || rx) {
				int w = gfx_text_w(&F_BODYB, t) + 14;
				gfx_rrect(64 - w / 2, 58, w, 15, 7, col);
				gfx_text_c(&F_BODYB, 64, 69, t, C_WHITE);
			} else
				gfx_text_c(&F_BODY, 64, 69, t, C_DIM);
		}
	}
	/* the battery and the signal, large */
	gfx_rrect(2, 82, 61, 34, 10, C_CARD);
	gfx_rrect(65, 82, 61, 34, 10, C_CARD);
	{
		uint16_t c = p == 0xFF ? C_DIM3 : p <= 15 ? C_RED : p <= 30 ? C_ORANGE : C_GREEN;
		int fill = p == 0xFF ? 0 : (p * 22 + 50) / 100;
		gfx_rframe(8, 91, 26, 15, 4, 1, C_DIM);
		gfx_rrect(34, 96, 2, 5, 1, C_DIM);
		if (fill)
			gfx_rrect(10, 93, fill < 3 ? 3 : fill, 11, 2, c);
		if (p == 0xFF)
			wx_strcpy(b, "--", sizeof b);
		else
			wx_dec(b, p, 0);
		gfx_text_c(p == 100 ? &F_ROW : &F_TITLE, 48, 104, b, C_TEXT);
	}
	for (int k = 0; k < 5; k++)
		gfx_rrect(74 + k * 9, 109 - (k + 1) * 4, 6, (k + 1) * 4, 2, k < bars ? (tx ? C_RED : C_GREEN) : C_DIM3);
	UI_Hint((gX.simple_flags & SF_MORE) ? WX_UP WX_DOWN " channel   MENU more" : WX_UP WX_DOWN " channel   hold * card");
}

/* what is allowed besides the channels, in this order; row i's flag, 0: no such row */
static uint8_t more_at(int i)
{
	for (uint8_t f = SF_GAMES; f <= SF_SQL; f = (uint8_t)(f << 1))
		if ((gX.simple_flags & f) && !i--)
			return f;
	return 0;
}

static void more_draw(void)
{
	char b[4];

	UI_Title("More");
	gfx_rrect(X0, Y0, 122, 3 * ROW_H, 10, C_CARD);
	for (int r = 0; r < 3; r++) {
		uint8_t f = more_at(r);
		wx_dec(b, sql(), 0);
		if (f)
			row(r, 3, r == s_more, f == SF_GAMES ? IC_PLAY : f == SF_FM ? IC_NOTE : IC_SQUELCH, f == SF_GAMES ? C_GREEN : f == SF_FM ? C_PINK : C_BLUE,
			    f == SF_GAMES ? "Games" : f == SF_FM ? "FM radio" : "Squelch", f == SF_SQL ? b : f == SF_FM && FM_On() ? "On" : 0, -1);
	}
	UI_Hint(more_at(s_more) == SF_SQL ? "MENU 1-9   EXIT back" : "MENU open   EXIT back");
}

static void more_key(uint8_t k)
{
	uint8_t f = more_at(s_more);

	if (k == KEY_EXIT)
		s_view = V_RUN;
	else if (k == KEY_UP && s_more)
		s_more--;
	else if (k == KEY_DOWN && more_at(s_more + 1))
		s_more++;
	else if (k == KEY_MENU && f == SF_SQL) {              /* 0 is left out: the noise all the time */
		gStock.raw[SET_SQUELCH] = (uint8_t)(sql() % 9u + 1u);
		APP_SideChanged(gActive);
		APP_SaveSoon();
	} else if (k == KEY_MENU && f)
		UI_Open(f == SF_FM ? SCR_FM : SCR_GAMES);
}

static void setup_draw(void)
{
	char b[8];

	UI_Title("Simple mode");
	gfx_rrect(X0, Y0, 122, ROWS * ROW_H, 10, C_CARD);
	for (int r = 0; r < ROWS; r++) {
		int i = s_top + r;
		bool sel = i == s_sel;
		switch (i) {
		case ST_ON:    row(r, ROWS, sel, IC_SIMPLE, C_GREEN, "Simple mode", 0, 0); break;
		case ST_CH:
			wx_dec(b, (uint32_t)count(), 0);
			row(r, ROWS, sel, IC_LIST, C_BLUE, "Channels", b, -1);
			break;
		case ST_CODE:  row(r, ROWS, sel, IC_LOCK, C_ORANGE, "Code to leave", has_code() ? "Set" : "None", -1); break;
		case ST_TX:    row(r, ROWS, sel, IC_ANTENNA, C_RED, "May transmit", 0, !(gX.simple_flags & SF_NOTX)); break;
		case ST_SPEAK: row(r, ROWS, sel, IC_SPEAKER, C_TEAL, "Say channel", 0, (gX.simple_flags & SF_SPEAK) != 0); break;
		case ST_GAMES: row(r, ROWS, sel, IC_PLAY, C_GREEN, "Games", 0, (gX.simple_flags & SF_GAMES) != 0); break;
		case ST_FM:    row(r, ROWS, sel, IC_NOTE, C_PINK, "FM radio", 0, (gX.simple_flags & SF_FM) != 0); break;
		case ST_SQL:   row(r, ROWS, sel, IC_SQUELCH, C_BLUE, "Squelch", 0, (gX.simple_flags & SF_SQL) != 0); break;
		case ST_BACK:  row(r, ROWS, sel, IC_POWER, C_ORANGE, "At power-on", 0, (gX.simple_flags & SF_BACK) != 0); break;
		default:       row(r, ROWS, sel, IC_SOS, C_PINK, "SOS card", "Open", -1); break;
		}
	}
	UI_Hint(s_sel == ST_ON ? "MENU switches it on" : s_sel == ST_CH ? "Up to 16   MENU choose"
	        : s_sel >= ST_GAMES && s_sel <= ST_SQL ? "Allowed in it: MENU" : s_sel == ST_BACK ? "Always starts in it" : s_sel == ST_CODE ? "Lost it? EXIT at switch-on" : "MENU change   EXIT back");
}

static int place(int ch)
{
	for (int i = 0; i < 16; i++)
		if (gX.simple_ch[i] == ch)
			return i;
	return -1;
}

static void pick_draw(void)
{
	Channel_t c;
	char b[28];
	int n = s_ch_top, r = 0;

	UI_Title("Channels");
	if (s_ch < 0) {
		gfx_rrect(X0, Y0, 122, 60, 10, C_CARD);
		gfx_text_c(&F_ROW, 64, 56, "No channels", C_TEXT);
		gfx_text_c(&F_SMALL, 64, 69, "Program the radio first:", C_DIM);
		gfx_text_c(&F_SMALL, 64, 80, "WaveX CPS or CHIRP", C_DIM);
		UI_Hint("EXIT back");
		return;
	}
	gfx_rrect(X0, Y0, 122, ROWS * ROW_H, 10, C_CARD);
	while (r < ROWS && n >= 0) {
		int y = Y0 + r * ROW_H, q;
		bool sel = n == s_ch;
		if (!CHANNEL_Load((uint16_t)n, &c))
			break;
		if (sel)
			gfx_rrect(X0 + 1, y + (r == 0), 120, ROW_H - 1, 8, C_SEL);
		else if (r)
			gfx_fill(X0 + 7, y, 112, 1, C_HAIR);
		wx_dec(b, (uint32_t)n + 1u, 3);
		gfx_text(&F_BODY, X0 + 7, y + 12, b, C_DIM);
		if (c.name[0])
			wx_strcpy(b, c.name, sizeof b);
		else {
			wx_freq(b, c.rx);
			b[wx_strlen(b) - 1] = 0;
		}
		gfx_text_fit(gfx_text_w(&F_ROW, b) <= 74 ? &F_ROW : &F_BODYB, X0 + 29, y + 12, 74, b, C_TEXT);
		if (place(n) >= 0) {
			gfx_disc16((X0 + 111) * 16, (y + 8) * 16 + 8, 6 * 16, C_GREEN);
			gfx_icon(IC_CHECK, 9, X0 + 107, y + 4, C_WHITE);
		} else
			gfx_rframe(X0 + 105, y + 2, 13, 13, 6, 1, C_DIM3);
		r++;
		q = CHANNEL_Next(n, 1);
		if (q <= n)
			break;
		n = q;
	}
	wx_strcpy(b, "MENU ", sizeof b);
	wx_cat(b, place(s_ch) >= 0 ? "take off   " : "choose   ");
	wx_dec(b + wx_strlen(b), (uint32_t)count(), 0);
	wx_cat(b, "/16");
	UI_Hint(b);
}

static void sm_draw(void)
{
	switch (s_view) {
	case V_RUN:   run_draw(); break;
	case V_MORE:  more_draw(); break;
	case V_SETUP: setup_draw(); break;
	case V_PICK:  pick_draw(); break;
	default:
		UI_Title(s_view == V_CODE ? "Code" : "New code");
		gfx_rrect(X0, Y0, 122, 86, 12, C_CARD);
		gfx_text_c(&F_BODY, 64, 47, s_view == V_CODE ? "To leave simple mode" : "Four digits", C_DIM);
		code_boxes(55, s_n, s_view == V_CODE);
		gfx_text_c(&F_SMALL, 64, 97, s_view == V_CODE ? "Forgotten: switch on with" : "Asked for when somebody", C_DIM2);
		gfx_text_c(&F_SMALL, 64, 108, s_view == V_CODE ? "EXIT held for 5 seconds" : "holds MENU to leave", C_DIM2);
		UI_Hint(s_view == V_CODE ? "EXIT back" : has_code() ? "* no code   EXIT back" : "EXIT back");
		break;
	}
}

/* ------------------------------------------------------------------------------------------- keys */
static void run_key(uint8_t k, bool lng)
{
	if (k == KEY_UP || k == KEY_DOWN) {
		if (count())
			step(k == KEY_UP ? 1 : -1);
	} else if (k == KEY_STAR && lng)
		UI_Open(SCR_SOS);
	else if (k == KEY_MENU && lng) {
		if (!has_code())
			leave();
		else {
			s_view = V_CODE;
			s_n = 0;
			s_ms = SYSTEM_Ms();
		}
	} else if (k == KEY_MENU && (gX.simple_flags & SF_MORE)) {
		s_view = V_MORE;
		s_more = 0;
	} else if (k == KEY_MENU)
		UI_Note("Hold MENU to leave", C_ORANGE);
}

static void code_key(uint8_t k)
{
	int d = UQ_Digit(k);

	s_ms = SYSTEM_Ms();
	if (k == KEY_EXIT) {
		s_view = s_view == V_CODE ? V_RUN : V_SETUP;
		return;
	}
	if (s_view == V_NEWCODE && k == KEY_STAR) {
		for (int i = 0; i < 4; i++)
			gX.simple_pin[i] = 0xFF;
		EXT_SaveSoon();
		s_view = V_SETUP;
		UI_Note("No code", C_GREEN);
		return;
	}
	if (d < 0 || s_n >= 4u)
		return;
	s_digits[s_n++] = (uint8_t)d;
	if (s_n < 4u)
		return;
	if (s_view == V_NEWCODE) {
		for (int i = 0; i < 4; i++)
			gX.simple_pin[i] = s_digits[i];
		EXT_SaveSoon();
		s_view = V_SETUP;
		UI_Note("Code kept", C_GREEN);
	} else {
		uint8_t off = 0;
		for (int i = 0; i < 4; i++)
			off |= (uint8_t)(s_digits[i] ^ gX.simple_pin[i]);
		s_n = 0;
		if (!off)
			leave();
		else
			UI_Note("Wrong code", C_RED);
	}
}

static void pick_open(void)
{
	s_view = V_PICK;
	s_num = 0;
	s_ch = -1;
	for (int i = 0; i < 16 && s_ch < 0; i++)
		if (usable(i))
			s_ch = (int16_t)gX.simple_ch[i];
	if (s_ch < 0)
		s_ch = (int16_t)CHANNEL_Next(-1, 1);
	s_ch_top = s_ch;
}

static void setup_key(uint8_t k)
{
	switch (k) {
	case KEY_EXIT:
		UI_Back();
		if (count())                          /* (1.0.5, a tester chose the channels and left: it wasn't on) */
			UI_Note("Simple mode is off", C_ORANGE);
		return;
	case KEY_UP:   s_sel = (uint8_t)((s_sel + ST_N - 1u) % ST_N); break;
	case KEY_DOWN: s_sel = (uint8_t)((s_sel + 1u) % ST_N); break;
	case KEY_MENU:
		switch (s_sel) {
		case ST_ON:
			if (!count()) {
				pick_open();
				UI_Note("Choose channels first", C_ORANGE);
				return;
			}
			gX.simple_on = 1;
			EXT_SaveSoon();
			UI_Go(SCR_SIMPLE);
			UI_Note("Hold MENU to leave", C_GREEN);
			return;
		case ST_CH:    pick_open(); return;
		case ST_CODE:  s_view = V_NEWCODE; s_n = 0; return;
		case ST_TX:    gX.simple_flags ^= SF_NOTX; EXT_SaveSoon(); break;
		case ST_SPEAK: gX.simple_flags ^= SF_SPEAK; EXT_SaveSoon(); break;
		case ST_GAMES: case ST_FM: case ST_SQL: case ST_BACK:
			gX.simple_flags ^= (uint8_t)(SF_GAMES << (s_sel - ST_GAMES));
			EXT_SaveSoon();
			break;
		default:       UI_Open(SCR_SOS); return;
		}
		break;
	default: break;
	}
	if (s_sel < s_top)
		s_top = s_sel;
	if (s_sel >= s_top + ROWS)
		s_top = (uint8_t)(s_sel - ROWS + 1);
}

static void pick_key(uint8_t k)
{
	int d = UQ_Digit(k), n;

	if (k == KEY_EXIT) {
		s_view = V_SETUP;
		return;
	}
	if (s_ch < 0)
		return;
	if (d >= 0) {                                 /* a channel number typed: the first one from there on */
		if (SYSTEM_Ms() - s_ms > 1500u)
			s_num = 0;
		s_ms = SYSTEM_Ms();
		s_num = (uint16_t)((s_num * 10u + (unsigned)d) % 1000u);
		n = s_num ? CHANNEL_Next((int)s_num - 2, 1) : s_ch;
		if (n >= 0)
			s_ch = (int16_t)n;
	} else if (k == KEY_UP || k == KEY_DOWN) {
		n = CHANNEL_Next(s_ch, k == KEY_UP ? -1 : 1);
		if (n >= 0)
			s_ch = (int16_t)n;
	} else if (k == KEY_MENU) {
		int i = place(s_ch);
		if (i >= 0) {
			for (; i < 15; i++)
				gX.simple_ch[i] = gX.simple_ch[i + 1];
			gX.simple_ch[15] = NONE;
		} else {
			for (i = 0; i < 16 && usable(i); i++)
				;
			if (i == 16) {
				UI_Note("16 is the most", C_ORANGE);
				return;
			}
			gX.simple_ch[i] = (uint16_t)s_ch;
		}
		EXT_SaveSoon();
	}
	/* the window: the chosen one stays in it */
	n = s_ch_top;
	for (int r = 0; r < ROWS; r++) {
		int q;
		if (n == s_ch)
			return;
		q = CHANNEL_Next(n, 1);
		if (q <= n)
			break;
		n = q;
	}
	s_ch_top = s_ch;
	if (k == KEY_DOWN || k == KEY_MENU)
		for (int r = 0; r < ROWS - 1; r++) {
			int q = CHANNEL_Next(s_ch_top, -1);
			if (q < 0 || q >= s_ch_top)
				break;
			s_ch_top = (int16_t)q;
		}
}

static void sm_key(uint8_t k, bool lng, bool rpt)
{
	(void)rpt;
	switch (s_view) {
	case V_RUN:   run_key(k, lng); break;
	case V_MORE:  if (!lng) more_key(k); break;
	case V_SETUP: setup_key(k); break;
	case V_PICK:  pick_key(k); break;
	default:      code_key(k); break;
	}
}

static void sm_tick(void)
{
	if (SIMPLE_On() != (s_view <= V_MORE)) {     /* the CPS switched it on or off */
		sm_open();
		UI_Draw(true);
	} else if (s_view == V_CODE && SYSTEM_Ms() - s_ms > 15000u) {
		s_view = V_RUN;
		UI_Draw(true);
	}
}

const ExtApp X_SIMPLE = { SCR_SIMPLE, false, sm_open, 0, sm_draw, sm_tick, sm_key, 200 };
