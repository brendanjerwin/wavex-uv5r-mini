/* WaveX Mini / wavexradio.com: WHERE ARE YOU (the Position app). My position as a text, "POS 49.05830,-72.02920", that every
 * radio with TEXT shows; and the positions in the texts kept (ours, "geo:", the WaveX UV-32's and DM-32's: air.c POS_Find):
 * how far and which way from mine, the grid square, and a code a phone's camera opens in its map. Our own code.
 *   The position is typed here (a grid square or degrees), taken from APRS's setting, or set by the CPS or the phone
 * (gX.pos_*). Sending is always the user's key: Send puts the text into TEXT's line, and MENU there sends it, under
 * TEXT's own rules.
 *   The code: a Google Maps web address (their documented "search" form), because an iPhone's and an Android phone's
 * camera both open an https address, in the maps app where it has one and in the browser where not; a "geo:" code is
 * the standard and works without the internet, but only where an app has registered for it: Android mostly, an iPhone
 * not always. So the web address comes first and MENU changes to the geo: code. */
#include "wavex/air.h"
#include "wavex/aprs.h"
#include "wavex/ext.h"
#include "wavex/qr.h"
#include "wavex/sig.h"
#include "wavex/uniq.h"
#include "driver/keyboard.h"
#include "driver/system.h"

enum { V_LIST = 0, V_ONE, V_CODE };
enum { R_SEND = 0, R_HEARD, R_CODE, R_SET, R_APRS, R_N };
static uint8_t s_view, s_row, s_msg, s_from;       /* s_msg: the text shown (TXR_At); 0xFF: mine. s_from: the view before the code */
static bool    s_show, s_geo, s_ok;
static char    s_buf[24];                          /* the position typed */

bool WHERE_Mine(int32_t *la, int32_t *lo)
{
	*la = gX.pos_lat;
	*lo = gX.pos_lon;
	return gX.pos_set != 0;
}

static void set(int32_t la, int32_t lo)
{
	gX.pos_lat = la;
	gX.pos_lon = lo;
	gX.pos_set = 1;
	EXT_SaveSoon();
}

/* the next text with a position from i on, i included, by dir; -1: none */
static int next(int i, int dir)
{
	int32_t la, lo;

	for (; i >= 0 && i < TXR_Count(); i += dir)
		if (!TXR_At((uint8_t)i)->mine && POS_Find(TXR_At((uint8_t)i)->text, &la, &lo))
			return i;
	return -1;
}

static unsigned heard(void)
{
	unsigned n = 0;

	for (int i = next(0, 1); i >= 0; i = next(i + 1, 1))
		n++;
	return n;
}

static bool where(int32_t *la, int32_t *lo)       /* what is shown: a text's position, or mine */
{
	const TxrMsg *m = s_msg == 0xFFu ? 0 : TXR_At(s_msg);

	return s_msg == 0xFFu ? WHERE_Mine(la, lo) : m && POS_Find(m->text, la, lo);
}

/* ------------------------------------------------------------------------------------------- the phone's code */
static void code_make(void)
{
	QrCode *q = UQ_Mem(SCR_WHERE, sizeof *q, 0);
	char u[80], t[POS_TEXT];
	int32_t la, lo;
	char *p = u;

	s_ok = false;
	if (!where(&la, &lo))
		return;
	POS_Put(t, la, lo);
	wx_strcpy(u, s_geo ? "geo:" : "https://www.google.com/maps/search/?api=1&query=", sizeof u);
	p += wx_strlen(u);
	for (const char *s = t + 4; *s; s++)         /* (after "POS "); the comma as their page asks for it */
		if (*s == ',' && !s_geo) {
			*p++ = '%';
			*p++ = '2';
			*p++ = 'C';
		} else
			*p++ = *s;
	*p = 0;
	s_ok = QR_Encode(q, (const uint8_t *)u, (uint16_t)(p - u), -1, QR_ECL_M);
}

static void code_draw(void)
{
	const QrCode *q = UQ_Mem(SCR_WHERE, sizeof *q, 0);
	int n, px, x0, y0;
	bool was;

	if (!s_ok) {
		gfx_text_c(&F_ROW, 64, 64, "No position", C_DIM);
		return;
	}
	n = q->size;
	px = 114 / (n + 4);
	x0 = (128 - n * px) / 2;
	y0 = 13 + (115 - n * px) / 2;
	was = gfx_raw(true);
	gfx_fill(0, 13, 128, 115, RGB(255, 255, 255));
	for (int y = 0; y < n; y++)
		for (int x = 0; x < n; x++)
			if (QR_Dark(q, x, y))
				gfx_fill(x0 + x * px, y0 + y * px, px, px, 0);
	gfx_raw(was);
}

/* ------------------------------------------------------------------------------------------- a position whole */
static void arrow(int cx, int cy, uint16_t deg)   /* a small compass, north up */
{
	static const int8_t S[16] = { 0, 6, 11, 15, 16, 15, 11, 6, 0, -6, -11, -15, -16, -15, -11, -6 };   /* sin, 22.5 degrees */
	unsigned k = (deg * 2u + 22u) / 45u % 16u;
	int x = S[k], y = -S[(k + 4u) & 15u], n = 14;

	gfx_disc16(cx * 16, cy * 16, 18 * 16, C_CARD2);
	gfx_text_c(&F_TINY, cx, cy - 10, "N", C_DIM);
	gfx_line16(cx * 16 - x * n * 5 / 8, cy * 16 - y * n * 5 / 8, cx * 16 + x * n, cy * 16 + y * n, 36, C_TEAL);
	gfx_disc16(cx * 16 + x * n, cy * 16 + y * n, 52, C_TEAL);
}

static void ago(char *b, uint32_t ms)
{
	uint32_t s = (SYSTEM_Ms() - ms) / 1000u;

	wx_dec(b, s < 60u ? s : s < 3600u ? s / 60u : s / 3600u, 0);
	wx_cat(b, s < 60u ? " s ago" : s < 3600u ? " min ago" : " h ago");
}

static void one_draw(void)
{
	const TxrMsg *m = TXR_At(s_msg);
	int32_t la, lo, ma, mo;
	char b[32];

	if (!m || !where(&la, &lo)) {                 /* (the oldest text has gone meanwhile) */
		s_view = V_LIST;
		return;
	}
	wx_strcpy(b, m->mine ? "You" : "From 00", sizeof b);
	if (!m->mine) {
		b[5] = "0123456789ABCDEF"[m->id >> 4];
		b[6] = "0123456789ABCDEF"[m->id & 15u];
	}
	gfx_text(&F_SMALLB, 4, 23, b, C_TEXT);
	ago(b, m->ms);
	gfx_text_r(&F_SMALL, 124, 23, b, C_DIM);
	gfx_fill(4, 26, 120, 1, C_HAIR);
	gfx_rrect(3, 30, 122, 56, 10, C_CARD);
	if (WHERE_Mine(&ma, &mo)) {
		uint32_t d = APRS_Dist(ma, mo, la, lo);
		uint16_t deg = APRS_Bearing(ma, mo, la, lo);
		APRS_DistText(b, d, false);
		gfx_text(&F_TITLE, 10, 49, b, C_TEXT);
		APRS_DistText(b, d, true);
		gfx_text(&F_BODY, 10, 63, b, C_DIM);
		wx_strcpy(b, APRS_Compass(deg), sizeof b);
		wx_cat(b, ", ");
		wx_dec(b + wx_strlen(b), deg, 0);
		wx_cat(b, " deg");
		gfx_text(&F_BODYB, 10, 77, b, C_TEAL);
		arrow(101, 58, deg);
	} else {
		gfx_text(&F_BODY, 10, 47, "Set your own position", C_DIM);
		gfx_text(&F_BODY, 10, 60, "to see how far and", C_DIM);
		gfx_text(&F_BODY, 10, 73, "which way it is", C_DIM);
	}
	APRS_LatLonText(b, la, lo);
	gfx_text_c(&F_BODY, 64, 99, b, C_TEXT);
	wx_strcpy(b, "Grid ", sizeof b);
	APRS_Grid(b + 5, la, lo);
	gfx_text_c(&F_SMALL, 64, 110, b, C_DIM);
	UI_Hint(WX_UP WX_DOWN " more  MENU phone code");
}

/* ------------------------------------------------------------------------------------------- the list */
#define TOP  57
#define ROWS 4
#define RH   16
static void list_draw(void)
{
	static const struct { uint8_t icon; uint16_t col; const char *t; } W[R_N] = {
		{ IC_BUBBLE, C_GREEN, "Send in a text" }, { IC_PIN, C_TEAL, "Heard" }, { IC_SHARE, C_INDIGO, "Code for a phone" },
		{ IC_KEYPAD, C_ORANGE, "Set it by hand" }, { IC_PIN, C_GREEN, "Take APRS's" },
	};
	int top = s_row >= ROWS ? s_row - ROWS + 1 : 0;
	int32_t la, lo;
	char b[32];

	UI_Title("Position");
	if (WHERE_Mine(&la, &lo)) {
		APRS_LatLonText(b, la, lo);
		gfx_text_c(&F_BODY, 64, 41, b, C_TEXT);
		wx_strcpy(b, "Mine, grid ", sizeof b);
		APRS_Grid(b + wx_strlen(b), la, lo);
		gfx_text_c(&F_SMALL, 64, 52, b, C_DIM);
	} else {
		gfx_text_c(&F_BODY, 64, 41, "Mine isn't set yet", C_ORANGE);
		gfx_text_c(&F_SMALL, 64, 52, "Set it by hand, or in the CPS", C_DIM);
	}
	gfx_rrect(3, TOP, 122, ROWS * RH, 10, C_CARD);
	for (int r = 0; r < ROWS; r++) {
		int i = top + r, y = TOP + r * RH;
		if (i == s_row)
			gfx_rrect(4, y + (r == 0), 120, RH - 1, 8, C_SEL);
		else if (r && i - 1 != s_row)
			gfx_fill(24, y, 98, 1, C_HAIR);
		gfx_tile(W[i].icon, 7, y + 1, 13, 9, W[i].col);
		gfx_text(&F_ROW, 24, y + 12, W[i].t, C_TEXT);
		if (i == R_HEARD) {
			wx_dec(b, heard(), 0);
			gfx_text_r(&F_BODY, 119, y + 12, b, C_DIM);
		} else if (i == R_APRS && !gSig.aprs_pos)
			gfx_text_r(&F_SMALL, 119, y + 11, "none", C_DIM2);
	}
	gfx_rrect(126, TOP + 4 + top * 28, 2, 28, 1, C_DIM3);     /* one of the five rows is out of sight */
}

static void typed(void)
{
	int32_t la, lo;

	if (!s_buf[0]) {
		gX.pos_set = 0;
		EXT_SaveSoon();
		UI_Note("Position cleared", C_DIM);
	} else if (APRS_FromGrid(s_buf, &la, &lo) || APRS_ParseLatLon(s_buf, &la, &lo)) {
		set(la, lo);
		UI_Note("Position set", C_GREEN);
	} else
		UI_Note("Not a position", C_ORANGE);
}

static void set_by_hand(void)
{
	int32_t la, lo;

	s_buf[0] = 0;
	if (WHERE_Mine(&la, &lo)) {                   /* "49.05830 -72.02920": digits, points and spaces only */
		char t[POS_TEXT];
		POS_Put(t, la, lo);
		for (char *p = t; *p; p++)
			if (*p == ',')
				*p = ' ';
		wx_strcpy(s_buf, t + 4, sizeof s_buf);
	}
	APPS2_Edit("My position", s_buf, sizeof s_buf - 1u, ED_POS, typed);
}

static void code(uint8_t msg)
{
	s_from = s_view;
	s_msg = msg;
	s_geo = false;
	s_view = V_CODE;
	code_make();
}

static void do_row(void)
{
	int32_t la, lo;
	bool mine = WHERE_Mine(&la, &lo);
	int k;

	switch (s_row) {
	case R_SEND:
		if (!mine) {
			set_by_hand();
			break;
		}
		POS_Put(s_buf, la, lo);                  /* (POS_TEXT - 1 = 25 characters at most; 24 as positions go) */
		APPS2_Line(s_buf);
		UI_Go(SCR_TEXT);                         /* (its EXIT then goes to the grid: never back and forth between the two) */
		break;
	case R_HEARD:
		k = next((int)TXR_Count() - 1, -1);
		if (k < 0) {
			UI_Note("No texts with one yet", C_DIM);
			break;
		}
		s_msg = (uint8_t)k;
		s_view = V_ONE;
		break;
	case R_CODE:
		if (mine)
			code(0xFFu);
		else
			UI_Note("Set it first", C_ORANGE);
		break;
	case R_SET:
		set_by_hand();
		break;
	default:
		if (!gSig.aprs_pos) {
			UI_Note("APRS has none set", C_ORANGE);
			break;
		}
		set(gSig.aprs_lat, gSig.aprs_lon);
		UI_Note("Taken from APRS", C_GREEN);
		break;
	}
}

static void key(uint8_t k, bool lng, bool rpt)
{
	int n;

	(void)lng;
	(void)rpt;
	switch (s_view) {
	case V_CODE:
		if (k == KEY_MENU) {
			s_geo = !s_geo;
			code_make();
			UI_Note(s_geo ? "geo: offline maps" : "Web map", C_TEAL);
		} else if (k == KEY_EXIT)
			s_view = s_from;
		return;
	case V_ONE:
		n = k == KEY_UP ? next(s_msg - 1, -1) : k == KEY_DOWN ? next(s_msg + 1, 1) : -1;
		if (n >= 0)
			s_msg = (uint8_t)n;
		else if (k == KEY_MENU)
			code(s_msg);
		else if (k == KEY_EXIT) {
			if (s_show)
				UI_Back();                       /* opened from a text: back to TEXT */
			else
				s_view = V_LIST;
		}
		return;
	default:
		if (k == KEY_UP)
			s_row = (uint8_t)(s_row ? s_row - 1u : R_N - 1u);
		else if (k == KEY_DOWN)
			s_row = (uint8_t)(s_row + 1u < R_N ? s_row + 1u : 0u);
		else if (k == KEY_MENU)
			do_row();
		else if (k == KEY_EXIT)
			UI_Back();
		return;
	}
}

static void draw(void)
{
	if (s_view == V_ONE)
		one_draw();
	if (s_view == V_CODE)
		code_draw();
	if (s_view == V_LIST)
		list_draw();
}

static bool s_ask;                                 /* WHERE_Show: open on that text */
static void open(void)
{
	s_view = s_ask ? V_ONE : V_LIST;
	s_show = s_ask;
	s_ask = false;
}

void WHERE_Show(uint8_t msg)
{
	s_msg = msg;
	s_ask = true;
	UI_Open(SCR_WHERE);
}

const ExtApp X_WHERE = { SCR_WHERE, false, open, 0, draw, 0, key, 1000 };
