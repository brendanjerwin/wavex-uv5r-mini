/* WaveX Mini / wavexradio.com: PHONE (0.2.0), the link to a phone or PC over Bluetooth. Our own code, on Open UV-5R
 * Mini's Bluetooth layer (src/open/bt, platform/jl_sdk/bt_le.c, with JieLi's controller library).
 *
 * The page wavexradio.com/uv5rmini/phone (web/phone) shows the texts and sends them, sets the clock and the position, changes
 * the channel: phlink.c is that part, docs/PHONE-LINK.md the table. The CPS programs the radio over the same link: the
 * programming hello between two frames starts a session (prog.c), with these bytes instead of the cable's.
 *
 * Off by default; switched on here (or by a key set to it), and from power-on only with "At power-on" on. Only paired
 * phones get in: "Pair a phone" opens the radio for two minutes, and six digits shown here are typed on the phone. The
 * phone keeps the key; the radio makes the same one again from its own flash, so nothing is stored (src/open/bt/smp.h).
 *
 * Memory: JieLi's controller needs the low RAM where the screen's frame is, so the frame moves into the FM radio's memory
 * first, and that heap is lent out (fm_glue.c FMGLUE_Lend). So the FM radio and Bluetooth are never on together: starting
 * FM stops Bluetooth, and it comes back by itself when FM is off; switching Bluetooth on while FM plays stops FM. The DAC's sounds (key beep, the voice, Fox) go on: the
 * DAC driver takes no memory (audio_dac.c calls no malloc), its ring is before the frame's new place, and bt_le.c opens
 * the DAC before the clock goes up, as it has to be. What is only needed while Bluetooth runs is in its RAM too.
 *
 * Nothing here starts or stops while the radio sends; and while it sends, it doesn't advertise (BT_Quiet: the bursts are
 * heard in the audio: Open UV-5R Mini's finding). */
#include "wavex/phone.h"
#include "wavex/qr.h"
#include "app/scratch.h"
#include "bt/bt.h"
#include "driver/crash.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "platform/jl_sdk/bt_le.h"
#include "platform/jl_sdk/fmrx.h"
#include "store/name.h"

extern void FMGLUE_Lend(bool on);        /* fm_glue.c: the FM heap's memory is the frame's now */

#define PAGE_URL   "https://wavexradio.com/uv5rmini/phone"
#define PAIR_MS    120000u               /* as bt_le.c gives a phone that is pairing */
#define BOOT_MS    2500u                 /* "At power-on": after the boot screen */

char gRadioName[16] = WX_NAME;

/* the bytes both ways, in Bluetooth's own RAM (cleared at each start; not there while it is off) */
#define RX_N 1024u                       /* powers of two */
#define TX_N 1024u
typedef struct {
	uint16_t rr, rw, tr, tw;             /* counts */
	uint8_t  rx[RX_N], tx[TX_N];
} Rings;
#ifdef __PI32V2__
static Rings R __attribute__((section(".btram.bss.phone")));
#else
static Rings R;
#endif

static bool     s_want, s_on, s_failed, s_hello, s_link, s_bt_was, s_in;
static uint32_t s_pair_ms;    /* when the pairing window opened */
enum { V_MAIN = 0, V_PAIR, V_QR, V_HOW };
static uint8_t  s_view, s_row;

bool PHONE_On(void) { return s_on; }
bool PHONE_Wanted(void) { return s_want; }

/* ------------------------------------------------------------------------------------------- on and off */
static void received(const uint8_t *d, uint16_t n)      /* from BTLE_Tick, in the main loop */
{
	while (n--) {
		if ((uint16_t)(R.rw - R.rr) >= RX_N)
			return;                      /* full: the frame's or command's CRC tells */
		R.rx[R.rw++ & (RX_N - 1u)] = *d++;
	}
}

/* what a phone calls the radio: with the call sign, or two letters of its own so two radios are told apart */
static void name_it(void)
{
	uint8_t a[6];

	if (gTxr.call[0]) {
		wx_strcpy(gRadioName, "WaveX ", sizeof gRadioName);
		wx_strcpy(gRadioName + 6, gTxr.call, (int)sizeof gRadioName - 6);
		return;
	}
	wx_strcpy(gRadioName, WX_NAME, sizeof gRadioName);
	if (BT_GetAddress(a)) {
		static const char H[] = "0123456789ABCDEF";
		char *p = gRadioName + wx_strlen(gRadioName);
		*p++ = ' ';
		*p++ = H[a[5] >> 4];
		*p++ = H[a[5] & 15u];
		*p = 0;
	}
}

static void pairing(bool on)
{
	BT_SetPairable(on);
	s_pair_ms = SYSTEM_Ms();
}

static void start(void)                  /* FM is off, nothing is being sent */
{
	UI_Draw(true);                       /* (the start takes a moment: the screen says so) */
	gfx_frame(true);
	FMGLUE_Lend(true);
	BT_Private(true);
	BT_SetPairable(false);
	BT_Init(received);
	s_on = BTLE_IsOn();
	s_link = s_hello = false;
	if (!s_on) {
		BT_Init(0);
		FMGLUE_Lend(false);
		gfx_frame(false);
		s_want = false;
		s_failed = true;
		UI_Note("Bluetooth didn't start", C_RED);
		return;
	}
	s_failed = false;
	{
		/* the millisecond clock times APRS's tones and all else: if the fast clock moved its timer, it is told the real
		 * rate (within 5 % it is the crystal's, as it should be) */
		uint32_t r = FMRX_TimerRate();
		if (r >= 20000u && (r < 356250u || r > 393750u))
			SYSTEM_SetTicksPerSec(r);
	}
	name_it();
	if (!(gX.bt_flags & 1u))
		pairing(true);                   /* the first time: ready for the phone at once */
	UI_Draw(true);
}

static void stop(void)
{
	if (!s_on)
		return;
	TXR_Phone(false);
	BT_SetPairable(false);
	BT_Init(0);                          /* says goodbye to the phone, stops the controller, the clock back */
	s_on = s_link = s_hello = false;
	SYSTEM_SetTicksPerSec(0);            /* the crystal's again */
	FMRX_BeepOff();                      /* the DAC bt_le.c opened: snd.c opens it again when it needs it */
	FMGLUE_Lend(false);
	gfx_frame(false);
}

void PHONE_Set(bool on)
{
	if (on && FM_On()) {                 /* the last wish counts: switched on while FM plays, FM goes off (and started */
		FM_Stop();                       /* later, FM has the radio block and this waits: PHONE_ForFm) */
		UI_Note("FM off: Bluetooth on", C_ORANGE);
	}
	if (on == s_want)
		return;
	s_want = on;
	s_failed = false;
	if (UI_Now() != SCR_PHONE)
		UI_Note(on ? "Bluetooth on" : "Bluetooth off", C_BLUE);
}

void PHONE_Off(void)
{
	s_want = false;
	stop();
	CRASH_CleanOff();
}

void PHONE_ForFm(void)
{
	if (!s_on)
		return;
	stop();
	UI_Note("Phone waits: FM is on", C_ORANGE);
}

void PHONE_Init(void)
{
	/* two restarts in a row soon after power-on: nothing starts by itself, whatever the reason was */
	s_want = gX.bt_on && !CRASH_Safe();
	s_bt_was = gX.bt_on;
}

/* ------------------------------------------------------------------------------------------- the bytes */
uint32_t PHONE_Room(void) { return s_on ? TX_N - (uint16_t)(R.tw - R.tr) : 0; }

bool PHONE_Out(const uint8_t *p, uint32_t n)
{
	if (!s_link || PHONE_Room() < n)
		return false;
	while (n--)
		R.tx[R.tw++ & (TX_N - 1u)] = *p++;
	return true;
}

/* as many packets as the controller has room for; never waits */
static void flush(void)
{
	for (int i = 0; i < 6 && R.tw != R.tr; i++) {
		uint8_t b[20];
		uint16_t n = (uint16_t)(R.tw - R.tr);
		int k;
		if (n > sizeof b)
			n = sizeof b;
		for (uint16_t j = 0; j < n; j++)
			b[j] = R.tx[(uint16_t)(R.tr + j) & (TX_N - 1u)];
		k = BT_SendStart(b, n);
		if (k <= 0)
			return;
		R.tr = (uint16_t)(R.tr + k);
	}
}

void PHONE_Breathe(void)
{
	if (!s_on || s_in)
		return;
	s_in = true;                         /* (never inside itself) */
	BTLE_Tick();
	s_in = false;
}

bool PHONE_Hello(void)
{
	bool h = s_hello;
	s_hello = false;
	if (h)
		R.tr = R.tw = 0;                 /* the session's answers only */
	return h;
}

int PHONE_ProgReceive(uint8_t *b, int max, uint32_t ms)
{
	uint32_t t0 = SYSTEM_Ms();

	for (;;) {
		int n = 0;
		PHONE_Breathe();
		if (!s_on || !BT_IsConnected())
			return -1;
		while (n < max && R.rr != R.rw)
			b[n++] = R.rx[R.rr++ & (RX_N - 1u)];
		if (n)
			return n;
		if (SYSTEM_Ms() - t0 >= ms)
			return 0;
		SYSTEM_WatchdogClear();
		SYSTEM_WaitUs(500);
	}
}

void PHONE_ProgSend(const uint8_t *p, uint32_t n)
{
	SYSTEM_WatchdogClear();
	if (s_on)
		(void)BT_Send(p, (uint16_t)n);
}

/* ------------------------------------------------------------------------------------------- every 10 ms */
static void link_tick(uint32_t now)
{
	bool link = BT_IsConnected(), tx = APP_Transmitting();
	int32_t key = BT_Passkey();

	if (link != s_link) {
		s_link = link;
		R.rr = R.rw = R.tr = R.tw = 0;
		PHL_Reset();
		TXR_Phone(link);
		if (link) {
			UI_Note("Phone connected", C_GREEN);
			if (!(gX.bt_flags & 1u)) {
				gX.bt_flags |= 1u;
				EXT_SaveSoon();
			}
		}
	}
	if (BT_Pairable()) {
		if (BT_PairState() == BT_PAIR_PAIRED) {
			BT_SetPairable(false);       /* done: no second one by accident */
			UI_Note("Phone paired", C_GREEN);
			if (UI_Now() == SCR_PHONE)
				s_view = V_MAIN;
		} else if (now - s_pair_ms >= PAIR_MS && key < 0)
			BT_SetPairable(false);
		if (key >= 0 && !tx && (UI_Now() != SCR_PHONE || s_view != V_PAIR)) {   /* the digits to type: shown at once */
			if (UI_Now() != SCR_PHONE)
				UI_Open(SCR_PHONE);
			s_view = V_PAIR;
			APP_Beep();                  /* (the light) */
		}
	}
	if (!link || s_hello)
		return;
	while (R.rr != R.rw && PHONE_Room() >= 300u) {       /* room for the longest answer first */
		if (PHL_Byte(R.rx[R.rr++ & (RX_N - 1u)], now)) {
			s_hello = true;              /* the rest is the session's: prog.c takes it at its next look */
			return;
		}
	}
	PHL_Tick(now);
	flush();
}

void PHONE_Tick(void)
{
	uint32_t now = SYSTEM_Ms();
	bool tx = APP_Transmitting(), run;

	CRASH_Tick(now);
	if (gX.bt_on != s_bt_was) {          /* set in the CPS or by a key: it counts from now, not only from power-on */
		s_bt_was = gX.bt_on;
		s_want = gX.bt_on;
	}
	run = s_want && !FM_On();
	if (!tx && run != s_on && now >= BOOT_MS) {
		if (run)
			start();
		else
			stop();
	}
	if (!s_on)
		return;
	BT_Quiet(tx);
	PHONE_Breathe();
	link_tick(now);
}

/* ------------------------------------------------------------------------------------------- the screen */
enum { RW_ON = 0, RW_PAIR, RW_BOOT, RW_HOW, RW_N };
#define CARD_Y 31
#define ROW_Y  65
#define RW_H   17

static void ph_open(void) { s_view = V_MAIN; s_row = 0; }

static const char *state(const char **line, uint16_t *col)
{
	*col = C_GRAY;
	if (!s_want) {
		*line = s_failed ? "Try again, or restart" : "Texts and the CPS";
		return s_failed ? "Didn't start" : "Off";
	}
	if (!s_on) {
		*col = C_ORANGE;
		*line = FM_On() ? "The FM radio is on" : APP_Transmitting() ? "After this transmission" : "A moment";
		return FM_On() || APP_Transmitting() ? "Waiting" : "Starting";
	}
	if (s_link) {
		*col = C_GREEN;
		*line = PHL_Last()[0] ? PHL_Last() : gRadioName;
		return "Connected";
	}
	*col = C_BLUE;
	*line = gRadioName;
	return BT_Pairable() ? "Pairing is open" : "Waiting for a phone";
}

static void main_draw(void)
{
	static const char *const L[RW_N] = { "Bluetooth", "Pair a phone", "At power-on", "How to" };
	static const uint8_t ICON[RW_N] = { IC_PHONE, IC_LOCK, IC_POWER, IC_INFO };
	static const uint16_t COL[RW_N] = { C_BLUE, C_GREEN, C_ORANGE, C_GRAY };
	const char *line;
	uint16_t c;
	const char *st = state(&line, &c);
	int top = s_row > 2 ? s_row - 2 : 0;

	UI_Title("Phone");
	gfx_rrect(3, CARD_Y, 122, 31, 10, C_CARD);
	gfx_tile(IC_PHONE, 9, CARD_Y + 5, 20, 12, c);
	gfx_text_fit(&F_BODYB, 36, CARD_Y + 13, 86, st, C_TEXT);
	gfx_text_fit(&F_SMALL, 36, CARD_Y + 24, 86, line, C_DIM);
	gfx_rrect(3, ROW_Y, 122, 3 * RW_H, 10, C_CARD);
	for (int r = 0; r < 3; r++) {
		int i = top + r, y = ROW_Y + r * RW_H;
		if (i == s_row)
			gfx_rrect(4, y + (r == 0), 120, RW_H - (r == 0 || r == 2 ? 1 : 0), 8, C_SEL);
		else if (r && i - 1 != s_row)
			gfx_fill(24, y, 98, 1, C_HAIR);
		gfx_tile(ICON[i], 7, y + 2, 13, 9, COL[i]);
		gfx_text_fit(&F_ROW, 24, y + 12, 72, L[i], C_TEXT);
		if (i == RW_ON || i == RW_BOOT)
			UI_Switch(100, y + 2, i == RW_ON ? s_want : gX.bt_on);
		else
			gfx_icon(IC_CHEV, 8, 114, y + 5, C_DIM);
	}
	UI_Hint(s_row == RW_ON || s_row == RW_BOOT ? "MENU on / off   EXIT back" : "MENU open   EXIT back");
}

static void pair_draw(void)
{
	int32_t key = s_on ? BT_Passkey() : -1;
	char b[12];

	UI_Title("Pair a phone");
	gfx_rrect(3, CARD_Y, 122, 82, 10, C_CARD);
	if (key >= 0) {
		uint32_t k = (uint32_t)key;
		wx_dec(b, k / 1000u, 3);
		b[3] = ' ';
		wx_dec(b + 4, k % 1000u, 3);
		gfx_text_c(&F_BODY, 64, CARD_Y + 18, "Type this on the phone", C_DIM);
		gfx_text_c(&F_TALL, 64, CARD_Y + 50, b, C_GREEN);
		gfx_text_c(&F_SMALL, 64, CARD_Y + 70, "It asks only this once", C_DIM);
		UI_Hint("EXIT back");
		return;
	}
	if (!s_on) {
		gfx_text_c(&F_BODYB, 64, CARD_Y + 34, FM_On() ? "FM radio is on" : "Starting Bluetooth", C_TEXT);
		gfx_text_c(&F_BODY, 64, CARD_Y + 50, FM_On() ? "Switch it off first" : "A moment", C_DIM);
		UI_Hint("EXIT back");
		return;
	}
	if (!BT_Pairable()) {
		bool bad = BT_PairState() == BT_PAIR_FAILED;
		gfx_text_c(&F_BODYB, 64, CARD_Y + 34, bad ? "That didn't work" : "Time is up", C_TEXT);
		gfx_text_c(&F_BODY, 64, CARD_Y + 50, "MENU opens it again", C_DIM);
		UI_Hint("MENU again   EXIT back");
		return;
	}
	gfx_text(&F_BODY, 10, CARD_Y + 14, "On the page, tap", C_DIM);
	gfx_text(&F_BODY, 10, CARD_Y + 26, "Connect, and choose", C_DIM);
	gfx_text_c(&F_BODYB, 64, CARD_Y + 43, gRadioName, C_TEXT);
	gfx_text(&F_BODY, 10, CARD_Y + 58, "Then type the digits", C_DIM);
	gfx_text(&F_BODY, 10, CARD_Y + 70, "shown here.", C_DIM);
	{
		uint32_t left = PAIR_MS - (SYSTEM_Ms() - s_pair_ms);
		left = left > PAIR_MS ? 0 : left / 1000u;
		wx_dec(b, left / 60u, 0);
		wx_cat(b, ":");
		wx_dec(b + wx_strlen(b), left % 60u, 2);
		gfx_text_r(&F_BODYB, 118, CARD_Y + 70, b, C_BLUE);
	}
	UI_Hint("MENU page's code   EXIT");
}

static void how_draw(void)
{
	static const char *const T[7] = { "1  Bluetooth on, here.", "2  Pair a phone, once.", "3  On the phone open", "wavexradio.com", "/uv5rmini/phone",
	                                  "Chrome (iPhone: Bluefy)", "Texts, clock, position, CPS" };
	UI_Title("How to");
	gfx_rrect(3, CARD_Y, 122, 82, 10, C_CARD);
	for (int i = 0; i < 7; i++) {
		bool url = i == 3 || i == 4;
		gfx_text_fit(url ? &F_SMALLB : &F_SMALL, url ? 19 : 8, CARD_Y + 12 + i * 11, url ? 102 : 113, T[i], url ? C_BLUE : i > 4 ? C_DIM : C_TEXT);
	}
	UI_Hint("MENU page's code   EXIT");
}

static void qr_draw(void)
{
	QrCode *q = (QrCode *)gScratch;      /* made anew at each draw: the block isn't kept for this screen */
	bool was;
	int n, x0, y0;

	if (!QR_Encode(q, (const uint8_t *)PAGE_URL, (uint16_t)(sizeof PAGE_URL - 1u), -1, QR_ECL_L))
		return;
	n = q->size * 3;
	x0 = (128 - n) / 2;
	y0 = 12 + (116 - n) / 2;
	was = gfx_raw(true);                 /* black on white in every theme */
	gfx_fill(0, 12, 128, 116, C_TEXT);
	for (int y = 0; y < q->size; y++)
		for (int x = 0; x < q->size; x++)
			if (QR_Dark(q, x, y))
				gfx_fill(x0 + x * 3, y0 + y * 3, 3, 3, C_BG);
	gfx_raw(was);
}

static void ph_draw(void)
{
	switch (s_view) {
	case V_PAIR: pair_draw(); break;
	case V_HOW:  how_draw(); break;
	case V_QR:   qr_draw(); break;
	default:     main_draw(); break;
	}
}

static void ph_key(uint8_t k, bool lng, bool rpt)
{
	(void)lng;
	(void)rpt;
	if (s_view != V_MAIN) {
		if (k == KEY_EXIT)
			s_view = s_view == V_QR ? V_HOW : V_MAIN;
		else if (k == KEY_MENU && s_view == V_PAIR && s_on && !BT_Pairable())
			pairing(true);
		else if (k == KEY_MENU && s_view != V_QR && !(s_view == V_PAIR && s_on && BT_Passkey() >= 0))
			s_view = V_QR;
		return;
	}
	switch (k) {
	case KEY_UP:   s_row = (uint8_t)(s_row ? s_row - 1 : RW_N - 1); break;
	case KEY_DOWN: s_row = (uint8_t)(s_row + 1 < RW_N ? s_row + 1 : 0); break;
	case KEY_EXIT: UI_Back(); break;
	case KEY_MENU:
		if (s_row == RW_ON) {            /* on, but waiting for FM: MENU means now */
			PHONE_Set(!s_want || (!s_on && FM_On()));
		} else if (s_row == RW_BOOT) {
			gX.bt_on ^= 1u;
			s_bt_was = gX.bt_on;         /* only for the next power-on: the switch above is for now */
			EXT_SaveSoon();
		} else if (s_row == RW_HOW)
			s_view = V_HOW;
		else {
			s_view = V_PAIR;
			if (s_on)
				pairing(true);
			else {
				gX.bt_flags &= (uint8_t)~1u;     /* opened as soon as it has started */
				PHONE_Set(true);
			}
		}
		break;
	default: break;
	}
}

const ExtApp X_PHONE = { SCR_PHONE, false, ph_open, 0, ph_draw, 0, ph_key, 500 };
