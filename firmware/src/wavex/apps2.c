/* WaveX Mini / wavexradio.com: the newer apps. Our own code.
 *   TEXT: texting with WaveX radios (and the AR-5RM's TEXT app) as the WaveX DM-32 and UV-32 do it: Messages-style
 *     bubbles, quick texts, a text whole with its level, the receipts question; txtradio.c sends and hears.
 *   SCOPE: the band around a frequency as bars and a waterfall; MENU tunes the shown side to the peak.
 *   REPEATER FINDER: sweeps the repeater outputs of the US band plan, reads each one's tone and lists it with the
 *     standard offset; MENU saves it to a free channel.
 *   RECENT: what the radio heard (kept until power-off); MENU tunes the shown side there.
 *   TONE SCAN (in Tools): the CTCSS / DCS tone of what is heard on the shown side; MENU puts it on the VFO.
 *   The line editor (the call sign, the quick texts).
 *   SNAKE, the game (snake.c).
 * All of them but TEXT only receive. */
#include "wavex/ext.h"
#include "wavex/wx.h"
#include "wavex/uniq.h"
#include "wavex/air.h"
#include "wavex/tmring.h"
#include "wavex/apps3.h"
#include "wavex/mtap.h"
#include "wavex/recent.h"
#include "wavex/rptfind.h"
#include "wavex/scope.h"
#include "wavex/snake.h"
#include "wavex/txp.h"
#include "wavex/txt.h"
#include "driver/bk4819.h"
#include "driver/extflash.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "radio/tones.h"
#include "store/channels.h"
#include "store/settings.h"

#define LIST_X 3
#define LIST_Y 31
#define ROW_H  17

static int digit_of(uint8_t k)
{
	switch (k) {
	case KEY_0: return 0;
	case KEY_1: return 1;
	case KEY_2: return 2;
	case KEY_3: return 3;
	case KEY_4: return 4;
	case KEY_5: return 5;
	case KEY_6: return 6;
	case KEY_7: return 7;
	case KEY_8: return 8;
	case KEY_9: return 9;
	default:    return -1;
	}
}

static void freq7(char *b, uint32_t f)         /* 146.520 */
{
	wx_freq(b, f);
	b[wx_strlen(b) - 2] = 0;
}

static bool same(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

static void hex2(char *b, uint8_t v)
{
	b[0] = "0123456789ABCDEF"[v >> 4];
	b[1] = "0123456789ABCDEF"[v & 15u];
	b[2] = 0;
}

static void dbm_text(char *b, int dbm)        /* "-87 dBm" */
{
	int n = 0;
	if (dbm < 0) {
		b[n++] = '-';
		dbm = -dbm;
	}
	wx_dec(b + n, (uint32_t)dbm, 0);
	wx_cat(b, " dBm");
}

static uint8_t sq_level(void) { return gStock.raw[SET_SQUELCH] > 9 ? 3 : gStock.raw[SET_SQUELCH]; }

/* a coloured pill with text, right-aligned at `right`; returns its left edge */
static int pill_r(int right, int y, const char *s, uint16_t bg, uint16_t fg)
{
	int w = gfx_text_w(&F_SMALLB, s) + 8;
	gfx_rrect(right - w, y, w, 11, 5, bg);
	gfx_text(&F_SMALLB, right - w + 4, y + 8, s, fg);
	return right - w;
}

/* f on a channel raster: the side's step, 5 kHz or 6.25 kHz, whichever is nearest (SCOPE's columns are wider than a
 * channel; 146.520 is on the 5 kHz raster, not on 12.5 kHz) */
static uint32_t snap(uint32_t f)
{
	static const uint16_t RASTER[3] = { 0, 500, 625 };
	uint32_t best = f, best_d = 0xFFFFFFFFu;

	for (int i = 0; i < 3; i++) {
		uint32_t st = i ? RASTER[i] : APP_Step(gActive), g, d;
		if (!st)
			continue;
		g = (f + st / 2u) / st * st;
		d = g > f ? g - f : f - g;
		if (d < best_d) {
			best_d = d;
			best = g;
		}
	}
	return best;
}

/* the shown side to f, as a VFO frequency, simplex and without a receive tone, so what was found is heard; home shows
 * it */
static void tune_side(uint32_t f)
{
	WxSide *d = &gSide[gActive];

	d->freq = f;
	d->mode = MODE_VFO;
	d->shift = 0;
	d->rx_tone = 0;
	APP_SideChanged(gActive);
	UI_Go(SCR_MAIN);
}

/* ============================================================================================ TEXT */
/* (0.2) Redone as the WaveX DM-32 1.7 and UV-32 9.2b TEXT apps have it, on the Mini's 128 x 128 and its keys:
 *   the conversation: Messages-style bubbles, ours blue on the right, theirs grey on the left with the sending radio's
 *     ID above a run; under ours how it is doing: "Sending", "Sending, try 3 of 8", then Delivered, Not confirmed or
 *     No reply heard (UV-32 9.2b), Sent (GMRS: one try); (0.2.0) "Delivered, S7" when the receipt says how strongly it was
 *     heard, and "Sent, no receipt", not a failure, when none came: the other radio may well have it; a bubble is drawn whole or not at all (never cut at the top);
 *   the compose line at the bottom: multi-tap typing, the send button (blue when it can go), why it can't go here;
 *     on GMRS the line stops at 25 characters and counts them;
 *   quick texts (MENU on an empty line, as the DM-32's P1 / P2): eight, edited in Settings > Text;
 *   a message whole (UP to pick one, MENU): who sent it, when, the level it was heard at and how it came, or how ours
 *     did and on which try; a text of ours that didn't get through: MENU puts it back in the line;
 *   the first time TEXT opens it asks whether to send receipts, with No chosen (a receipt is a transmission the radio
 *     makes by itself: Off unless the user turns it on; the DM-32 and UV-32 always send them).
 *   (0.2.0) a text with a position in it: MENU on it shows how far and which way (where.c); My position is the last quick
 *     text.
 * Keys: 2-9 letters, 1 . , ? ! - / @ ' :, 0 space; * and # delete (held: * clears the line, # letters / digits);
 * MENU send; UP / DOWN the texts; EXIT stops a text being tried, then leaves. */
#define TH_TOP  28             /* the thread, from under the header to above the compose bar */
#define TH_BOT  103
#define CB_Y    105
#define CB_H    20
#define BUB_W   100            /* a bubble's text at most */
#define LINE_H  11
#define LINES   6              /* a bubble's lines at most (50 characters take 5 at most in practice) */

enum { TV_THREAD = 0, TV_BROWSE, TV_MSG, TV_PICK, TV_ASK };
static Mtap    s_line;         /* what is being typed (kept while the app is closed) */
static bool    s_line_ok;
static uint8_t s_view;         /* TV_* */
static uint8_t s_sel;          /* the text chosen (TV_BROWSE, TV_MSG) */
static uint8_t s_pick_i, s_pick_top;
static bool    s_ask_yes;      /* the receipts question: Yes chosen (No by default) */

uint8_t APPS2_TextView(void) { return s_view; }

static int cw(const WxFont *f, char c)
{
	char b[2] = { c, 0 };
	return gfx_text_w(f, b);
}

/* where s breaks into lines of at most w pixels (at spaces where it can): up to LINES lines; returns how many, and the
 * widest */
static uint8_t wrap(const WxFont *f, const char *s, int w, uint8_t *st, uint8_t *ln, int *widest)
{
	uint8_t n = 0, i = 0, len = (uint8_t)wx_strlen(s);

	*widest = 0;
	while (i < len && n < LINES) {
		int x = 0, brk = -1, brk_x = 0;
		uint8_t k;
		for (k = i; k < len; k++) {
			int a = cw(f, s[k]);
			if (x + a > w && k > i)
				break;
			if (s[k] == ' ') {
				brk = k;
				brk_x = x;
			}
			x += a;
		}
		st[n] = i;
		if (k >= len) {
			ln[n] = (uint8_t)(len - i);
		} else if (brk > i) {
			ln[n] = (uint8_t)(brk - i);
			x = brk_x;
		} else
			ln[n] = (uint8_t)(k - i);
		if (x > *widest)
			*widest = x;
		i = (uint8_t)(st[n] + ln[n]);
		while (i < len && s[i] == ' ')
			i++;
		n++;
	}
	return n;
}

static void line_of(char *b, const char *s, uint8_t st, uint8_t ln)
{
	for (uint8_t k = 0; k < ln; k++)
		b[k] = s[st + k];
	b[ln] = 0;
}

/* how one of ours is doing, under its bubble (UV-32 9.2b's words); 0: nothing to say */
static const char *status_of(const TxrMsg *m, uint16_t *col)
{
	static char b[24];

	*col = C_DIM;
	switch (m->st) {
	case TXM_DELIVERED:
		if (!m->rdbm)
			return "Delivered";
		wx_strcpy(b, "Delivered, ", sizeof b);   /* and how strongly we were heard there */
		UI_SUnits(b + 11, m->rdbm);
		return b;
	case TXM_SENT:      return "Sent";
	case TXM_NOREPLY:                     /* (0.2.0) neither is a failure: it went out, and may well be there */
	case TXM_NOTCONF:   *col = C_ORANGE; return "Sent, no receipt";
	case TXM_BUSY:      *col = C_RED; return "Busy lock is on";   /* (0.2.9) only it holds a text, so it says so */
	case TXM_FAILED:    *col = C_RED; return "Not sent";
	case TXM_STOPPED:   *col = C_ORANGE; return "Stopped";
	case TXM_SENDING:
		if (m->tries <= 1u || m->max <= 1u)
			return "Sending" WX_ELL;
		wx_strcpy(b, "Sending, try ", sizeof b);
		wx_dec(b + wx_strlen(b), m->tries, 0);
		wx_cat(b, " of ");
		wx_dec(b + wx_strlen(b), m->max, 0);
		return b;
	default:
		return 0;
	}
}

static bool no_receipt(const TxrMsg *m) { return m->st == TXM_NOREPLY || m->st == TXM_NOTCONF; }
static bool settled_ok(const TxrMsg *m) { return m->st == TXM_DELIVERED || m->st == TXM_SENT || no_receipt(m); }

/* the shown side's name (a channel's) or frequency, and its letter: "A 146.520", "B GMRS 1"; the font it fits in */
static const WxFont *where_text(char *b, int room)
{
	const WxSide *d = &gSide[gActive];

	b[0] = gActive ? 'B' : 'A';
	b[1] = ' ';
	b[2] = 0;
	if (d->mode == MODE_CH && d->name[0]) {
		wx_cat(b, d->name);
		if (gfx_text_w(&F_SMALLB, b) <= room)
			return &F_SMALLB;             /* the name whole, smaller if need be, or the frequency: never cut short */
		if (gfx_text_w(&F_SMALL, b) <= room)
			return &F_SMALL;
		b[2] = 0;
	}
	freq7(b + 2, TXR_Freq());
	return &F_SMALLB;
}

/* the header: where TEXT listens and sends, and what it is doing; or why it can't send here */
static void text_header(void)
{
	char b[28], wait[12];
	const char *why = TXR_CanSend();
	const char *st;
	uint16_t c;
	int w;

	switch (TXR_State()) {
	case TXR_SENDING:   st = "Sending";    c = C_BLUE;   break;
	case TXR_ID:        st = "Sending ID"; c = C_ORANGE; break;
	case TXR_RECEIVING: st = "Receiving";  c = C_GREEN;  break;
	default:
		if (why && why[0] == 'G' && why[5] == ' ' && why[6] == 'w') {     /* "GMRS: wait 23 s" (txp.c): "Wait 23 s" */
			wx_strcpy(wait, why + 6, sizeof wait);
			wait[0] = 'W';
		}
		st = !why ? "Listening" : same(why, "Set your call sign") ? "No call sign"
		   : why[0] == 'G' && why[5] == ' ' && why[6] == 'w' ? wait
		   : same(why, "GMRS send is off") ? "Send off"
		   : same(why, "GMRS 467: no data") ? "No data" : "RX only";   /* (the compose line says why in full) */
		c = why ? C_ORANGE : C_GREEN;
		break;
	}
	w = gfx_text_w(&F_SMALL, st);
	gfx_text(&F_SMALL, 124 - w, 23, st, c);
	gfx_disc16((124 - w - 5) * 16 + 8, 19 * 16 + 8, 40, c);
	gfx_text(where_text(b, 124 - w - 10 - 4 - 4), 4, 23, b, C_TEXT);
	gfx_fill(4, 26, 120, 1, C_HAIR);
}

static void thread_empty(void)
{
	char b[32];
	uint16_t good, bad, syncs = TXR_Heard(&good, &bad);

	gfx_tile(IC_BUBBLE, 54, TH_TOP + 4, 20, 12, C_GREEN);
	gfx_text_c(&F_ROW, 64, TH_TOP + 39, "No texts yet", C_TEXT);
	gfx_text_c(&F_SMALL, 64, TH_TOP + 51, "Texts with WaveX radios", C_DIM);
	gfx_text_c(&F_SMALL, 64, TH_TOP + 61, "on this frequency", C_DIM);
	if (syncs) {                          /* what the receiver made of what it heard (the DM-32's line) */
		wx_strcpy(b, "Heard ", sizeof b);
		wx_dec(b + wx_strlen(b), syncs, 0);
		wx_cat(b, ", ");
		wx_dec(b + wx_strlen(b), good, 0);
		wx_cat(b, " good");
		gfx_text_c(&F_SMALL, 64, TH_TOP + 73, b, C_DIM2);
	} else
		gfx_text_c(&F_SMALL, 64, TH_TOP + 73, gTxr.receipts ? "Receipts on" : "Receipts off", C_DIM2);
}

/* one text's block, bottom up: its height (caption, bubble, the sender above), and drawn when `draw` */
typedef struct {
	uint8_t st[LINES], ln[LINES], lines;
	int w, h;
	bool cap, cap_beside, from, beside;
} Bub;

static void bub_measure(int i, int last_mine, Bub *b)
{
	const TxrMsg *m = TXR_At((uint8_t)i);
	int widest;

	b->lines = wrap(&F_BODY, m->text, BUB_W, b->st, b->ln, &widest);
	b->w = widest + 11;
	if (b->w < 22)
		b->w = 22;
	b->h = b->lines * LINE_H + 5;
	/* how ours is doing (the newest of ours, and any that didn't get through): beside it when it fits, else under it */
	b->cap = m->mine && (i == last_mine || !settled_ok(m));
	b->cap_beside = false;
	if (b->cap) {
		uint16_t c;
		const char *t = status_of(m, &c);
		b->cap_beside = t && 124 - b->w - 5 - gfx_text_w(&F_SMALL, t) >= 4;
	}
	/* who sent it, on the first of a run from one radio: beside the bubble when it fits there, else above it */
	b->from = !m->mine && (i == 0 || TXR_At((uint8_t)(i - 1))->mine || TXR_At((uint8_t)(i - 1))->id != m->id);
	b->beside = b->from && 4 + b->w + 5 + gfx_text_w(&F_SMALL, "From 00") <= 124;
}

/* a block from its lowest row up: the caption's 11 rows, the bubble, the sender's 10 rows; 3 rows to the next */
static int bub_height(const Bub *b)
{
	return (b->cap && !b->cap_beside ? 11 : 0) + b->h + (b->from && !b->beside ? 10 : 0) + 3;
}

static int last_mine_index(void)
{
	for (int i = (int)TXR_Count() - 1; i >= 0; i--)
		if (TXR_At((uint8_t)i)->mine)
			return i;
	return -1;
}

/* the texts that fit whole from `anchor` up (its lowest row on TH_BOT): the oldest of them */
static int fits_from(int anchor, int last_mine)
{
	int bottom = TH_BOT, i;
	Bub b;

	for (i = anchor; i >= 0; i--) {
		bub_measure(i, last_mine, &b);
		if (bottom - bub_height(&b) + 4 < TH_TOP && i != anchor)
			break;
		bottom -= bub_height(&b);
	}
	return i + 1;
}

static void bub_draw(int i, int bottom, const Bub *b, bool sel)
{
	const TxrMsg *m = TXR_At((uint8_t)i);
	char t[52];
	int x, top;
	uint16_t bg;

	if (b->cap && !b->cap_beside) {
		uint16_t c;
		const char *s = status_of(m, &c);
		if (s)
			gfx_text_r(&F_SMALL, 123, bottom - 2, s, c);
		bottom -= 11;
	}
	top = bottom - b->h + 1;
	if (b->cap_beside) {                  /* beside ours, on its last line */
		uint16_t c;
		const char *s = status_of(m, &c);
		gfx_text_r(&F_SMALL, 124 - b->w - 5, top + 11 + (b->lines - 1) * LINE_H, s, c);
	}
	x = m->mine ? 124 - b->w : 4;
	bg = m->mine ? (settled_ok(m) || m->st == TXM_SENDING ? C_BLUE : gfx_mix(C_RED, C_BLUE, 6, 16)) : C_CARD2;
	if (sel)
		gfx_rrect(x - 1, top - 1, b->w + 2, b->h + 2, 8, C_TEXT);     /* the chosen one: a white ring */
	gfx_rrect(x, top, b->w, b->h, 7, bg);
	for (uint8_t l = 0; l < b->lines; l++) {
		line_of(t, m->text, b->st[l], b->ln[l]);
		gfx_text(&F_BODY, x + 5, top + 11 + l * LINE_H, t, C_TEXT);
	}
	if (b->from) {
		wx_strcpy(t, "From ", sizeof t);
		hex2(t + 5, m->id);
		if (b->beside)
			gfx_text(&F_SMALL, x + b->w + 5, top + 11, t, C_DIM);
		else
			gfx_text(&F_SMALL, x + 3, top - 3, t, C_DIM);
	}
}

static void thread_draw(void)
{
	int n = TXR_Count(), last_mine = last_mine_index(), anchor = n - 1, oldest, bottom = TH_BOT;
	Bub b;

	if (!n) {
		thread_empty();
		return;
	}
	if (s_view == TV_BROWSE && s_sel < n && fits_from(anchor, last_mine) > s_sel)
		anchor = s_sel;                   /* the chosen one at the bottom when it doesn't fit with the newest */
	oldest = fits_from(anchor, last_mine);
	gfx_clip(0, TH_TOP, 128, TH_BOT - TH_TOP + 1);   /* (only a text taller than the thread would reach past it) */
	for (int i = anchor; i >= oldest; i--) {
		bub_measure(i, last_mine, &b);
		bub_draw(i, bottom, &b, s_view == TV_BROWSE && i == s_sel);
		bottom -= bub_height(&b);
	}
	gfx_clip_all();
}

#define PICKS (TXR_QUICK + 1)       /* (0.2.0) and, last, my position (where.c) */
static void picker_draw(void)
{
	int rows = 5;

	gfx_rrect(4, TH_TOP, 120, rows * 15 + 4, 9, C_CARD);
	for (int r = 0; r < rows; r++) {
		uint8_t i = (uint8_t)(s_pick_top + r);
		int y = TH_TOP + 2 + r * 15;
		const char *q = i < TXR_QUICK ? gTxr.quick[i] : "My position";
		const WxFont *f = gfx_text_w(&F_BODY, q) <= 104 ? &F_BODY : &F_SMALL;
		if (i == s_pick_i)
			gfx_rrect(6, y, 112, 14, 6, C_SEL);
		gfx_text_fit(f, 11, y + 11, 104, q[0] ? q : "(empty)", i >= TXR_QUICK ? C_TEAL : q[0] ? C_TEXT : C_DIM2);
	}
	{                                     /* where the five shown are among them */
		int h = rows * 15 * rows / PICKS, top = TH_TOP + 2 + (rows * 15 - h) * s_pick_top / (PICKS - rows);
		gfx_rrect(120, top, 2, h, 1, C_DIM3);
	}
}

static void send_disc(int cx, int cy, bool live)
{
	uint16_t c = live ? C_BLUE : C_DIM3;
	gfx_disc16(cx * 16, cy * 16 + 8, 7 * 16, c);
	gfx_line16(cx * 16, (cy + 5) * 16, cx * 16, (cy - 4) * 16, 24, C_TEXT);
	gfx_line16((cx - 3) * 16, (cy - 1) * 16, cx * 16, (cy - 4) * 16, 24, C_TEXT);
	gfx_line16((cx + 3) * 16, (cy - 1) * 16, cx * 16, (cy - 4) * 16, 24, C_TEXT);
}

static void compose_draw(void)
{
	int x = 3, y = CB_Y, w = 122;
	const char *why = TXR_CanSend();
	char b[24];

	gfx_rrect(x, y, w, CB_H, 9, C_CARD);
	if (s_view == TV_PICK) {
		gfx_text_c(&F_SMALL, 64, y + 13, "MENU use   EXIT back", C_DIM);
		return;
	}
	if (s_view == TV_BROWSE) {
		wx_dec(b, (uint32_t)s_sel + 1u, 0);
		wx_cat(b, " of ");
		wx_dec(b + wx_strlen(b), TXR_Count(), 0);
		wx_cat(b, "   MENU open");
		gfx_text_c(&F_SMALL, 64, y + 13, b, C_DIM);
		return;
	}
	send_disc(x + w - 10, y + 9, s_line.n && !why);
	if (!s_line.n) {
		if (why)
			gfx_text_fit(&F_SMALL, x + 7, y + 13, w - 28, why, C_ORANGE);
		else
			gfx_text(&F_SMALL, x + 7, y + 13, "Type, or MENU: quick", C_DIM2);
		return;
	}
	{
		/* on the right the mode, or the count when the end is near (GMRS: 25); the line ends 4 px before it */
		int tag, room, start = 0, end;
		if (s_line.n + 5u >= TXR_MaxChars()) {
			wx_dec(b, s_line.n, 0);
			wx_cat(b, "/");
			wx_dec(b + wx_strlen(b), TXR_MaxChars(), 0);
			tag = gfx_text_r(&F_TINY, x + w - 20, y + 12, b, s_line.n >= TXR_MaxChars() ? C_ORANGE : C_DIM2);
		} else
			tag = gfx_text_r(&F_TINY, x + w - 20, y + 12, s_line.mode == MTAP_123 ? "123" : "ABC", C_DIM2);
		room = tag - 4 - (x + 7) - 2;
		while (s_line.s[start] && gfx_text_w(&F_BODY, s_line.s + start) > room)
			start++;
		end = gfx_text(&F_BODY, x + 7, y + 13, s_line.s + start, C_TEXT);
		if (MTAP_Choosing(&s_line)) {             /* the letter still being chosen, underlined */
			int a = cw(&F_BODY, s_line.s[s_line.n - 1]);
			gfx_fill(end - a, y + 15, a, 2, C_BLUE);
		} else
			gfx_fill(end + 1, y + 4, 1, 11, C_BLUE);
	}
}

/* a text whole: who, when, the level and how it came; or how ours did */
static void age_text(char *b, uint32_t ms)
{
	uint32_t s = (SYSTEM_Ms() - ms) / 1000u;

	if (s < 5u) {
		wx_strcpy(b, "now", 8);
		return;
	}
	if (s < 60u) {
		wx_dec(b, s, 0);
		wx_cat(b, " s ago");
	} else if (s < 3600u) {
		wx_dec(b, s / 60u, 0);
		wx_cat(b, " min ago");
	} else {
		wx_dec(b, s / 3600u, 0);
		wx_cat(b, " h ago");
	}
}

static bool again(const TxrMsg *m)            /* one of ours that didn't get through, or got no receipt: MENU sends it again */
{
	return m->mine && m->st != TXM_SENDING && (!settled_ok(m) || no_receipt(m));
}

static bool has_pos(const TxrMsg *m)
{
	int32_t la, lo;
	return POS_Find(m->text, &la, &lo);
}

static void msg_draw(void)
{
	const TxrMsg *m = TXR_At(s_sel);
	char b[40];
	uint8_t st[LINES], ln[LINES], lines;
	int widest, h, y;

	if (!m) {
		s_view = TV_THREAD;
		return;
	}
	if (m->mine)
		wx_strcpy(b, "You", sizeof b);
	else {
		wx_strcpy(b, "From ", sizeof b);
		hex2(b + 5, m->id);
	}
	gfx_text(&F_SMALLB, 4, 23, b, C_TEXT);
	age_text(b, m->ms);
	gfx_text_r(&F_SMALL, 124, 23, b, C_DIM);
	gfx_fill(4, 26, 120, 1, C_HAIR);
	lines = wrap(&F_BODY, m->text, 108, st, ln, &widest);
	h = lines * LINE_H + 7;
	gfx_rrect(4, 29, 120, h, 8, m->mine ? C_BLUE : C_CARD2);
	for (uint8_t l = 0; l < lines; l++) {
		char t[52];
		line_of(t, m->text, st[l], ln[l]);
		gfx_text(&F_BODY, 10, 29 + 12 + l * LINE_H, t, C_TEXT);
	}
	y = 29 + h + 11;
	if (m->mine) {
		uint16_t c;
		const char *s = status_of(m, &c);
		wx_strcpy(b, s ? s : "", sizeof b);
		if (m->st == TXM_DELIVERED) {
			wx_strcpy(b, "Delivered", sizeof b);
			if (m->tries) {                                /* "Delivered on try 2" */
				wx_cat(b, " on try ");
				wx_dec(b + wx_strlen(b), m->tries, 0);
			}
		} else if (m->st != TXM_SENDING && m->st != TXM_SENT && m->tries) {   /* "Busy lock is on, 2 tries" */
			wx_cat(b, ", ");
			wx_dec(b + wx_strlen(b), m->tries, 0);
			wx_cat(b, m->tries == 1u ? " try" : " tries");
		}
		gfx_text_fit(&F_SMALL, 6, y, 116, b, c);
		y += 11;
		if (m->st == TXM_DELIVERED) {                      /* (0.2.0) what its receipt says */
			const char *by = TXR_By(s_sel);
			char u[8];
			if (m->rdbm) {
				wx_strcpy(b, "Heard you ", sizeof b);
				UI_SUnits(u, m->rdbm);
				wx_cat(b, u);
				wx_cat(b, ", ");
				dbm_text(b + wx_strlen(b), m->rdbm);
				gfx_text(&F_SMALLB, 6, y, b, C_GREEN);
				y += 11;
			} else if (m->hops) {
				gfx_text(&F_SMALL, 6, y, "It came through a relay", C_DIM);
				y += 11;
			}
			if (by[0] && y <= 116) {
				wx_strcpy(b, "Receipt from ", sizeof b);
				wx_cat(b, by);
				gfx_text(&F_SMALL, 6, y, b, C_DIM);
			}
		} else if (no_receipt(m) && y <= 116) {            /* plain words: most likely it is there */
			const char *t = y > 90 ? "It may well be there." : m->hops ? "A relay passed it on. The other radio may have it: its receipts may be off."
			              : "The other radio may have it. A receipt comes only with Receipts on THERE and TEXT open.";
			uint8_t s2[LINES], l2[LINES], n2 = wrap(&F_SMALL, t, 116, s2, l2, &widest);
			for (uint8_t l = 0; l < n2 && y <= 116; l++, y += 9) {
				char w[52];
				line_of(w, t, s2[l], l2[l]);
				gfx_text(&F_SMALL, 6, y, w, C_DIM);
			}
		} else if (m->max == 1u && y <= 116)
			gfx_text(&F_SMALL, 6, y, "GMRS: one try, no retries", C_DIM2);
	} else {
		char u[8];
		wx_strcpy(b, "Heard at ", sizeof b);
		dbm_text(b + wx_strlen(b), m->dbm);
		UI_SUnits(u, m->dbm);
		wx_cat(b, "  ");
		wx_cat(b, u);
		gfx_text(&F_SMALL, 6, y, b, C_DIM);
		if (m->how && y + 10 <= 116)        /* for checking another make's FSK on the bench */
			gfx_text(&F_SMALL, 6, y + 10, m->how == TXT_HOW_INV ? "Came inverted" : m->how == TXT_HOW_SWAP
			         ? "Came byte-swapped" : "Came inverted, swapped", C_DIM2);
		else if (m->hops && y + 10 <= 116)  /* (0.2.0) the level is then the relay's */
			gfx_text(&F_SMALL, 6, y + 10, "Through a relay", C_DIM2);
	}
	UI_Hint(again(m) ? WX_UP WX_DOWN " more   MENU send again" : has_pos(m) ? WX_UP WX_DOWN " more   MENU where"
	        : WX_UP WX_DOWN " more   EXIT back");
}

/* the first opening: receipts? (No chosen; a receipt is a transmission the radio makes by itself) */
static void ask_draw(void)
{
	gfx_tile(IC_CHECK, 56, 15, 16, 9, C_GREEN);
	gfx_text_c(&F_ROW, 64, 45, "Send receipts?", C_TEXT);
	gfx_text_c(&F_SMALL, 64, 57, "They see Delivered, and how", C_DIM);
	gfx_text_c(&F_SMALL, 64, 67, "strongly you heard them.", C_DIM);
	gfx_text_c(&F_SMALL, 64, 77, "Your radio sends it by itself.", C_DIM);
	for (int k = 0; k < 2; k++) {
		bool on = k ? s_ask_yes : !s_ask_yes;
		int x = k ? 66 : 10;
		gfx_rrect(x, 86, 52, 17, 8, on ? C_BLUE : C_CARD2);
		gfx_text_c(&F_BODYB, x + 26, 98, k ? "Yes" : "No", on ? C_TEXT : C_DIM);
	}
	gfx_text_c(&F_SMALL, 64, 115, "Settings > Text changes it", C_DIM2);
	UI_Hint(WX_UP WX_DOWN " choose   MENU ok");
}

static void text_draw(void)
{
	switch (s_view) {
	case TV_ASK:
		ask_draw();
		return;
	case TV_MSG:
		msg_draw();
		if (s_view == TV_MSG)
			return;
		break;
	default:
		break;
	}
	text_header();
	if (s_view == TV_PICK)
		picker_draw();                    /* (over the whole thread) */
	else
		thread_draw();
	compose_draw();
}

void APPS2_Line(const char *s)                /* (0.2.0) a position from where.c: the user sends it with MENU, or adds a word */
{
	if (!s_line_ok)
		MTAP_Init(&s_line);
	s_line_ok = true;
	MTAP_Set(&s_line, s);
}

static void call_done(void) { TXR_SaveSoon(); }

static void text_send(void)
{
	const char *why;

	MTAP_Commit(&s_line);
	why = TXR_Send(s_line.s);
	if (!why) {
		MTAP_Clear(&s_line);
		return;
	}
	UI_Note(why, C_ORANGE);               /* GMRS within 30 s of the last: the seconds left (never queued) */
	if (same(why, "Set your call sign"))       /* straight to it */
		APPS2_Edit("Call sign", gTxr.call, TXR_CALL_MAX, ED_CALL, call_done);
}

static void ask_key(uint8_t k)
{
	if (k == KEY_UP || k == KEY_DOWN) {
		s_ask_yes = !s_ask_yes;
		return;
	}
	if (k != KEY_MENU && k != KEY_EXIT)
		return;
	gTxr.receipts = k == KEY_MENU && s_ask_yes;   /* EXIT: No, as chosen at first */
	gTxr.asked = true;
	TXR_SaveSoon();
	s_view = TV_THREAD;
	UI_Note(gTxr.receipts ? "Receipts on" : "Receipts off", gTxr.receipts ? C_GREEN : C_DIM);
}

static void pick_key(uint8_t k)
{
	if (k == KEY_UP)
		s_pick_i = (uint8_t)(s_pick_i ? s_pick_i - 1u : PICKS - 1u);
	else if (k == KEY_DOWN)
		s_pick_i = (uint8_t)(s_pick_i + 1u < PICKS ? s_pick_i + 1u : 0u);
	else if (k == KEY_MENU) {
		if (s_pick_i >= TXR_QUICK) {
			int32_t la, lo;
			char t[POS_TEXT];
			if (WHERE_Mine(&la, &lo))
				MTAP_Set(&s_line, POS_Put(t, la, lo));
			else {
				UI_Note("Set your position first", C_ORANGE);
				UI_Open(SCR_WHERE);
				return;
			}
		} else if (gTxr.quick[s_pick_i][0]) {
			MTAP_Set(&s_line, gTxr.quick[s_pick_i]);
			while (s_line.n > TXR_MaxChars())
				MTAP_Del(&s_line);
		}
		s_view = TV_THREAD;
	} else if (k == KEY_EXIT)
		s_view = TV_THREAD;
	if (s_pick_i < s_pick_top)
		s_pick_top = s_pick_i;
	if (s_pick_i >= s_pick_top + 5u)
		s_pick_top = (uint8_t)(s_pick_i - 4u);
}

static void msg_key(uint8_t k)
{
	const TxrMsg *m = TXR_At(s_sel);

	if (k == KEY_UP && s_sel)
		s_sel--;
	else if (k == KEY_DOWN && s_sel + 1u < TXR_Count())
		s_sel++;
	else if (k == KEY_MENU && m && again(m)) {
		MTAP_Set(&s_line, m->text);       /* one that didn't get through: back in the line, MENU sends it */
		while (s_line.n > TXR_MaxChars())
			MTAP_Del(&s_line);
		s_view = TV_THREAD;
	} else if (k == KEY_MENU && m && has_pos(m))
		WHERE_Show(s_sel);                 /* (0.2.0) where that is */
	else if (k == KEY_EXIT || k == KEY_MENU)
		s_view = TV_BROWSE;
}

static void text_key(uint8_t k, bool lng)
{
	int d = digit_of(k);

	switch (s_view) {
	case TV_ASK:  ask_key(k); return;
	case TV_PICK: pick_key(k); return;
	case TV_MSG:  msg_key(k); return;
	case TV_BROWSE:
		if (k == KEY_UP) {
			if (s_sel)
				s_sel--;
			return;
		}
		if (k == KEY_DOWN) {
			if (s_sel + 1u < TXR_Count())
				s_sel++;
			else
				s_view = TV_THREAD;       /* past the newest: back to typing */
			return;
		}
		if (k == KEY_MENU) {
			s_view = TV_MSG;
			return;
		}
		s_view = TV_THREAD;               /* EXIT, or a key that types: back to the line */
		if (k == KEY_EXIT || d < 0)
			return;
		break;
	default:
		break;
	}
	if (d >= 0) {
		MTAP_Key(&s_line, (uint8_t)d, SYSTEM_Ms());
		if (s_line.n > TXR_MaxChars())    /* GMRS: 25 */
			MTAP_Del(&s_line);
		return;
	}
	switch (k) {
	case KEY_STAR:
		if (lng)
			MTAP_Clear(&s_line);
		else
			MTAP_Del(&s_line);
		break;
	case KEY_HASH:                        /* as the DM-32 and UV-32: # deletes; held: letters / digits */
		if (lng)
			MTAP_Mode(&s_line, s_line.mode == MTAP_ABC ? MTAP_123 : MTAP_ABC);
		else
			MTAP_Del(&s_line);
		break;
	case KEY_MENU:
		if (s_line.n)
			text_send();
		else {
			s_view = TV_PICK;
			s_pick_i = s_pick_top = 0;
		}
		break;
	case KEY_UP:
		if (TXR_Count()) {
			MTAP_Commit(&s_line);
			s_view = TV_BROWSE;
			s_sel = (uint8_t)(TXR_Count() - 1u);
		}
		break;
	case KEY_EXIT:
		if (TXR_Stop())
			UI_Note("Stopped", C_ORANGE);   /* the first EXIT stops a text being tried, the next one leaves */
		else
			UI_Back();
		break;
	case KEY_AB:
	case KEY_VM:                          /* (1.0.6) the other side, or channel / frequency, without leaving */
		if (TXR_State() > TXR_LISTEN)     /* something is coming in or going out */
			UI_Note("Wait: busy", C_ORANGE);
		else if (!lng)
			UI_SideKey(k);
		break;
	default:
		break;
	}
}

/* ============================================================================================ the line editor */
static Mtap        s_ed;
static char       *s_ed_buf;
static uint8_t     s_ed_max, s_ed_kind;
static const char *s_ed_title;
static void      (*s_ed_done)(void);

void APPS2_Edit(const char *title, char *buf, uint8_t max, uint8_t kind, void (*done)(void))
{
	s_ed_title = title;
	s_ed_buf = buf;
	s_ed_max = max;
	s_ed_kind = kind;
	s_ed_done = done;
	MTAP_Init(&s_ed);
	MTAP_Set(&s_ed, buf);
	if (kind == ED_CALL)
		MTAP_Mode(&s_ed, MTAP_ABC);
	else if (kind == ED_POS)
		MTAP_Mode(&s_ed, MTAP_123);
	UI_Open(SCR_EDIT);
}

static void ed_draw(void)
{
	char b[12];
	int end, at = 0;

	UI_Title(s_ed_title ? s_ed_title : "Edit");
	gfx_rrect(LIST_X, 38, 122, 24, 10, C_CARD);
	while (s_ed.s[at] && gfx_text_w(&F_ROW, s_ed.s + at) > 108)      /* (0.2.0) a long one: its end shows */
		at++;
	end = gfx_text(&F_ROW, LIST_X + 7, at || s_ed.n > 16u ? 52 : 54, s_ed.n ? s_ed.s + at : "", C_TEXT);
	if (MTAP_Choosing(&s_ed)) {
		int a = cw(&F_ROW, s_ed.s[s_ed.n - 1]);
		gfx_fill(end - a, 57, a, 2, C_BLUE);
	} else
		gfx_fill(end + 1, 44, 1, 13, C_BLUE);
	wx_dec(b, s_ed.n, 0);
	wx_cat(b, "/");
	wx_dec(b + wx_strlen(b), s_ed_max, 0);
	gfx_text_r(&F_TINY, LIST_X + 118, 59, b, C_DIM2);
	if (s_ed_kind == ED_CALL) {
		gfx_text(&F_SMALL, LIST_X + 4, 75, "Sent in Morse with TEXT", C_DIM);
		gfx_text(&F_SMALL, LIST_X + 4, 86, "on the ham bands", C_DIM);
	} else if (s_ed_kind == ED_NAME) {
		gfx_text(&F_SMALL, LIST_X + 4, 75, "Sent with your call sign", C_DIM);
		gfx_text(&F_SMALL, LIST_X + 4, 86, "after you talk", C_DIM);
	} else if (s_ed_kind == ED_POS) {
		gfx_text(&F_SMALL, LIST_X + 4, 75, "FN31PR or 49.058 -72.029", C_DIM);
		gfx_text(&F_SMALL, LIST_X + 4, 86, "(- is south, and west)", C_DIM);
	} else if (s_ed_kind == ED_TEXT)
		gfx_text(&F_SMALL, LIST_X + 4, 75, "A quick text for TEXT", C_DIM);
	gfx_text(&F_SMALL, LIST_X + 4, 100, s_ed_kind == ED_POS && s_ed.mode == MTAP_123 ? WX_UP " point   " WX_DOWN " space, then -"
	         : "2-9 letters  1 . / ?  0 space", C_DIM2);
	gfx_text(&F_SMALL, LIST_X + 4, 111, s_ed.mode == MTAP_123 ? "* delete  # letters" : "* delete  # digits", C_DIM2);
	UI_Hint("MENU save   EXIT cancel");
}

static void ed_key(uint8_t k, bool lng)
{
	int d = digit_of(k);

	if (d >= 0) {
		MTAP_Key(&s_ed, (uint8_t)d, SYSTEM_Ms());
		if (s_ed.n > s_ed_max)
			MTAP_Del(&s_ed);
		return;
	}
	switch (k) {
	case KEY_STAR:
		if (lng)
			MTAP_Clear(&s_ed);
		else
			MTAP_Del(&s_ed);
		break;
	case KEY_HASH:
		if (!lng)
			MTAP_Mode(&s_ed, s_ed.mode == MTAP_ABC ? MTAP_123 : MTAP_ABC);
		break;
	case KEY_UP:                          /* (0.2.0) a position in digits: the point; a space, a second press makes it " -" */
	case KEY_DOWN:
		if (s_ed_kind == ED_POS && s_ed.n + 1u < s_ed_max) {
			char t[MTAP_MAX + 1];
			MTAP_Commit(&s_ed);
			wx_strcpy(t, s_ed.s, sizeof t);
			if (k == KEY_UP)
				wx_cat(t, ".");
			else if (t[0] && t[wx_strlen(t) - 1] != ' ')
				wx_cat(t, " ");
			else
				wx_cat(t, "-");
			MTAP_Set(&s_ed, t);
		}
		break;
	case KEY_MENU:
		MTAP_Commit(&s_ed);
		if (s_ed_kind == ED_CALL && s_ed.n && !TXP_CallOk(s_ed.s)) {
			UI_Note("A-Z, 0-9, / and a digit", C_ORANGE);
			break;
		}
		wx_strcpy(s_ed_buf, s_ed.s, s_ed_max + 1);
		if (s_ed_done)
			s_ed_done();
		UI_Back();
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

/* ============================================================================================ SCOPE */
#define SC_TOP   29
#define SC_H     40
#define WF_TOP   71
#define WF_ROWS  34

static Scope   s_sc;
static uint8_t s_sc_span = 4;           /* SCOPE_SpanAt: 2 MHz */
static uint8_t s_wf[WF_ROWS][SCOPE_COLS];
static uint8_t s_wf_n, s_wf_head;
static bool    s_sc_tuned;

static void sc_plan(uint32_t center)
{
	if (!SCOPE_Tunable(center))
		center = 14600000u;
	SCOPE_Plan(&s_sc, center, SCOPE_SpanAt(s_sc_span));
	s_wf_n = 0;
	s_sc_tuned = false;
}

static void sc_tune(uint32_t f)
{
	WxTune t = { 0 };

	t.rx = f;
	t.narrow = s_sc.step < 1250u;
	t.squelch = 9;
	WR_Tune(&t);
}

static void sc_tick(void)
{
	uint16_t sw = s_sc.sweeps, c;
	uint32_t f;

	if (APP_Transmitting()) {
		s_sc_tuned = false;
		return;
	}
	if (s_sc_tuned)
		SCOPE_Put(&s_sc, BK4819_GetRSSI());
	c = SCOPE_Next(&s_sc);
	if (s_sc.sweeps != sw) {                      /* a sweep ended: a row of the waterfall */
		s_wf_head = (uint8_t)((s_wf_head + 1u) % WF_ROWS);
		for (unsigned i = 0; i < SCOPE_COLS; i++)
			s_wf[s_wf_head][i] = s_sc.lvl[i];
		if (s_wf_n < WF_ROWS)
			s_wf_n++;
		TMACH_ScopeRow(s_sc.lvl, SCOPE_COLS, s_sc.floor, s_sc.center, s_sc.span);   /* TIME MACHINE (tmach.c) */
	}
	f = SCOPE_FreqAt(&s_sc, c);
	s_sc_tuned = SCOPE_Tunable(f);
	if (s_sc_tuned)
		sc_tune(f);
}

static int sc_y(uint8_t lvl)                     /* -130 .. -50 dBm over the graph */
{
	int v = (int)lvl - 30;
	if (v < 0)
		v = 0;
	if (v > 80)
		v = 80;
	return SC_TOP + SC_H - 1 - v * (SC_H - 1) / 80;
}

static void span_text(char *b, uint32_t span)    /* 10 Hz: "2 MHz", "500 kHz" */
{
	if (span >= 100000u) {
		wx_dec(b, span / 100000u, 0);
		wx_cat(b, " MHz");
	} else {
		wx_dec(b, span / 100u, 0);
		wx_cat(b, " kHz");
	}
}

static void sc_draw(void)
{
	char b[24], f[12];
	uint8_t fl = s_sc.floor == 255u ? 40u : s_sc.floor;
	uint16_t heat[34];

	for (unsigned i = 0; i < 34u; i++)
		heat[i] = SCOPE_Heat((uint8_t)(fl + i), fl);
	freq7(f, s_sc.center);
	gfx_text(&F_SMALLB, 4, 23, f, C_TEXT);
	gfx_text(&F_SMALL, gfx_text_w(&F_SMALLB, f) + 7, 23, "MHz", C_DIM);
	span_text(b, s_sc.span);
	pill_r(124, 15, b, C_CARD2, C_TEXT);
	/* the spectrum */
	gfx_rrect(2, SC_TOP - 2, 124, SC_H + 4, 6, C_CARD);
	for (int g = -120; g <= -60; g += 20) {
		int y = sc_y((uint8_t)(g + 160));
		for (int x = 4; x < 124; x += 3)
			gfx_fill(x, y, 1, 1, C_HAIR);
	}
	for (int y = SC_TOP; y < SC_TOP + SC_H; y += 3)
		gfx_fill(64, y, 1, 1, C_DIM3);
	for (unsigned i = 0; i < SCOPE_COLS; i++) {
		uint8_t v = s_sc.lvl[i];
		if (v) {
			int y = sc_y(v), d = v > fl ? v - fl : 0;
			gfx_fill(4 + (int)i, y, 1, SC_TOP + SC_H - y, gfx_mix(heat[d > 33 ? 33 : d], C_CARD, 12, 16));
			gfx_fill(4 + (int)i, y, 1, 1, heat[d > 33 ? 33 : d]);
		}
		if (s_sc.hold[i] > v)
			gfx_fill(4 + (int)i, sc_y(s_sc.hold[i]), 1, 1, C_DIM);
	}
	if (s_sc.sweeps && s_sc.peak_lvl >= fl + 8u) {   /* the peak: a small marker over it */
		int x = 4 + s_sc.peak_col, y = sc_y(s_sc.peak_lvl) - 3;
		if (y < SC_TOP + 2)
			y = SC_TOP + 2;
		gfx_fill(x - 2, y - 2, 5, 1, C_YELLOW);
		gfx_fill(x - 1, y - 1, 3, 1, C_YELLOW);
		gfx_fill(x, y, 1, 1, C_YELLOW);
	}
	/* the waterfall: the newest sweep at the top */
	for (int r = 0; r < s_wf_n; r++) {
		const uint8_t *row = s_wf[(s_wf_head + WF_ROWS - r) % WF_ROWS];
		for (unsigned i = 0; i < SCOPE_COLS; i++) {
			int d = row[i] > fl ? row[i] - fl : 0;
			gfx_fill(4 + (int)i, WF_TOP + r, 1, 1, row[i] ? heat[d > 33 ? 33 : d] : C_BG);
		}
	}
	if (!s_wf_n)
		gfx_text_c(&F_SMALL, 64, WF_TOP + 18, "Sweeping" WX_ELL, C_DIM2);
	/* the peak's frequency and level */
	if (s_sc.sweeps && s_sc.peak_lvl >= fl + 8u) {
		freq7(f, SCOPE_FreqAt(&s_sc, s_sc.peak_col));
		wx_strcpy(b, "Peak ", sizeof b);
		wx_cat(b, f);
		gfx_text(&F_SMALLB, 4, 115, b, C_YELLOW);
		UI_SUnits(b, (int)s_sc.peak_lvl - 160);
		gfx_text_r(&F_SMALLB, 124, 115, b, C_TEXT);
	} else
		gfx_text(&F_SMALL, 4, 115, "No peak over the noise", C_DIM2);
	UI_Hint(WX_UP WX_DOWN " move  * # span  MENU");
	TMACH_ScopeBadge();                          /* recording (TIME MACHINE, tmach.c): REC and its time there */
}

static void sc_key(uint8_t k)
{
	uint32_t c = s_sc.center, q = s_sc.span / 4u;

	switch (k) {
	case KEY_UP:
		if (SCOPE_Tunable(c + q))
			sc_plan(c + q);
		break;
	case KEY_DOWN:
		if (c > q && SCOPE_Tunable(c - q))
			sc_plan(c - q);
		break;
	case KEY_STAR:
		if (s_sc_span) {
			s_sc_span--;
			sc_plan(c);
		}
		break;
	case KEY_HASH:
		if (s_sc_span + 1u < SCOPE_SpanCount()) {
			s_sc_span++;
			sc_plan(c);
		}
		break;
	case KEY_0:
		sc_plan(gSide[gActive].t.rx);
		break;
	case KEY_5:
		TMACH_ScopeKey();                        /* TIME MACHINE: recording on or off (tmach.c) */
		break;
	case KEY_MENU:
		{
			char b[24];
			uint32_t f = snap(s_sc.sweeps && s_sc.peak_lvl >= (s_sc.floor == 255u ? 48u : s_sc.floor + 8u)
			                  ? SCOPE_FreqAt(&s_sc, s_sc.peak_col) : c);
			tune_side(f);                    /* home, on the peak: said so (0.2.2, a tester: "returned to home") */
			wx_strcpy(b, "Tuned ", sizeof b);
			wx_freq(b + 6, f);
			UI_Note(b, C_GREEN);
		}
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

/* ============================================================================================ REPEATER FINDER */
static RfScan  s_rf;
static uint8_t s_rf_band = RFB_2M, s_rf_sel;
static bool    s_rf_tuned, s_rf_css;

static void rf_tune(uint32_t f)
{
	WxTune t = { 0 };

	t.rx = f;
	t.squelch = sq_level() ? sq_level() : 1;
	WR_Mute(!RF_Looking(&s_rf));                 /* quiet while sweeping; what it stops on is heard */
	WR_Tune(&t);
	s_rf_css = false;
	s_rf_tuned = true;
}

static void rf_tick(void)
{
	uint32_t now = SYSTEM_Ms();

	if (APP_Transmitting()) {                    /* PTT from home, then here: the chip is the transmitter's */
		s_rf_tuned = false;
		return;
	}
	if (!s_rf_tuned) {
		rf_tune(RF_Freq(&s_rf));
		return;
	}
	if (s_rf.sweeps < 3u || RF_Looking(&s_rf))   /* (0.2.9) the light stays on for three rounds, and when it hears one */
		APP_Beep();
	if (RF_Looking(&s_rf)) {                     /* the tone scan while it listens */
		uint16_t tone = 0;
		if (!s_rf_css) {
			WR_CssScan();
			s_rf_css = true;
		} else {
			tone = WR_CssTake((int)BK4819_GetRSSI() / 2 - 160 >= RF_HIT_DBM - 6);
		}
		if (tone && RF_Tone(&s_rf, tone, now) == RFR_MOVE) {
			rf_tune(RF_Freq(&s_rf));
			return;
		}
	}
	if (RF_Step(&s_rf, (int)BK4819_GetRSSI() / 2 - 160, now) == RFR_MOVE)
		rf_tune(RF_Freq(&s_rf));
}

static void offset_text(char *b, int32_t off)    /* 10 Hz: "-600k", "+5M", "-1.6M" */
{
	uint32_t a = (uint32_t)(off < 0 ? -off : off);
	int n;

	b[0] = off < 0 ? '-' : '+';
	if (a >= 100000u) {
		wx_dec(b + 1, a / 100000u, 0);
		n = wx_strlen(b);
		if (a % 100000u) {
			b[n++] = '.';
			b[n++] = (char)('0' + a / 10000u % 10u);
		}
		b[n++] = 'M';
		b[n] = 0;
	} else {
		wx_dec(b + 1, a / 100u, 0);
		wx_cat(b, "k");
	}
}

static void rf_progress(int x, int y, int w)
{
	const RfSeg *segs[8];                   /* (a table of pointers, one a segment: RF_Segments writes up to 7) */
	uint8_t n = RF_Segments(s_rf.band, segs);
	uint32_t all = 0, done = 0;

	for (uint8_t i = 0; i < n; i++) {
		uint32_t steps = (segs[i]->hi - segs[i]->lo) / segs[i]->step + 1u;
		if (i < s_rf.seg)
			done += steps;
		else if (i == s_rf.seg && s_rf.f >= segs[i]->lo)
			done += (s_rf.f - segs[i]->lo) / segs[i]->step;
		all += steps;
	}
	gfx_rrect(x, y, w, 3, 1, C_DIM3);
	if (all)
		gfx_rrect(x, y, 3 + (int)((uint32_t)(w - 3) * done / all), 3, 1, RF_Looking(&s_rf) ? C_GREEN : C_BLUE);
}

static void rf_draw(void)
{
	char b[24], f[12];
	uint8_t n = s_rf.n;

	pill_r(4 + gfx_text_w(&F_SMALLB, RF_BandName(s_rf.band)) + 8, 15, RF_BandName(s_rf.band), C_BLUE, C_TEXT);
	freq7(f, RF_Freq(&s_rf));
	wx_strcpy(b, RF_Looking(&s_rf) ? "Listening " : "Sweeping ", sizeof b);
	wx_cat(b, f);
	gfx_text_r(&F_SMALL, 124, 23, b, RF_Looking(&s_rf) ? C_GREEN : C_DIM);
	rf_progress(4, 27, 120);
	if (!n) {
		gfx_rrect(LIST_X, 33, 122, 62, 10, C_CARD);
		gfx_tile(IC_FINDER, 55, 39, 18, 12, C_BLUE);
		gfx_text_c(&F_ROW, 64, 72, "Nothing yet", C_TEXT);
		gfx_text_c(&F_SMALL, 64, 85, "Repeater outputs, US plan", C_DIM);
	} else {
		int rows = n < 4u ? n : 4;
		if (s_rf_sel >= n)
			s_rf_sel = (uint8_t)(n - 1u);
		gfx_rrect(LIST_X, 33, 122, rows * 20, 10, C_CARD);
		{
			int top = s_rf_sel >= 4u ? s_rf_sel - 3 : 0;
			for (int r = 0; r < rows; r++) {
				const RfFind *e = RF_At(&s_rf, (uint8_t)(top + r));
				int y = 33 + r * 20;
				bool sel = top + r == s_rf_sel;
				if (!e)
					break;
				if (sel)
					gfx_rrect(LIST_X + 1, y + 1, 120, 18, 8, C_SEL);
				else if (r)
					gfx_fill(LIST_X + 6, y, 110, 1, C_HAIR);
				freq7(f, e->f);
				gfx_text(&F_BODYB, LIST_X + 6, y + 11, f, C_TEXT);
				offset_text(b, e->offset);
				wx_cat(b, "  ");
				if (e->tone)
					TONE_Format(b + wx_strlen(b), e->tone);
				else
					wx_cat(b, "no tone");
				gfx_text(&F_TINY, LIST_X + 6, y + 18, b, e->tone ? C_TEAL : C_DIM2);
				UI_SUnits(b, e->dbm);
				gfx_text_r(&F_SMALLB, LIST_X + 117, y + 12, b, C_GREEN);
			}
		}
	}
	UI_Hint(n ? "* # band  MENU save  0 clear" : "* # band   EXIT back");
}

/* MENU: the find into the first channel slot that is wholly blank (programmed only: no erase, so no other channel is
 * touched; apps3.c A3_SaveChannel, COUNTER's # too), at Low, wide, with the tone it read as its transmit tone */
static void rf_save(void)
{
	const RfFind *e = RF_At(&s_rf, s_rf_sel);
	Channel_t c;
	char f[12];

	if (!e)
		return;
	for (unsigned i = 0; i < sizeof c; i++)
		((uint8_t *)&c)[i] = 0;
	c.rx = e->f;
	c.tx = (uint32_t)((int32_t)e->f + e->offset);
	c.tx_tone = e->tone;
	c.low_power = true;
	c.scan = true;
	freq7(f, e->f);
	wx_strcpy(c.name, "RPT ", sizeof c.name);
	wx_cat(c.name, f);
	c.name[12] = 0;
	A3_SaveNote(&c);
}

static void rf_key(uint8_t k)
{
	switch (k) {
	case KEY_STAR:
	case KEY_HASH:
		s_rf_band = (uint8_t)((s_rf_band + (k == KEY_HASH ? 1u : RFB_COUNT - 1u)) % RFB_COUNT);
		RF_Start(&s_rf, s_rf_band);
		s_rf_tuned = false;
		break;
	case KEY_UP:
		if (s_rf_sel)
			s_rf_sel--;
		break;
	case KEY_DOWN:
		if (s_rf_sel + 1u < s_rf.n)
			s_rf_sel++;
		break;
	case KEY_0:
		RF_Clear(&s_rf);
		s_rf_sel = 0;
		break;
	case KEY_MENU:
		rf_save();
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

/* ============================================================================================ RECENT */
static Recent  s_rc;
static bool    s_rc_init, s_rc_open;
static uint8_t s_rc_sel;

/* every 10 ms (app.c), whatever is shown: the squelch opening and closing on what the radio listens to (scanning and
 * dual watch included; not the receiver an app moves, a monitor or a squelch left open) */
void APPS2_Background(void)
{
	uint32_t now = SYSTEM_Ms();
	const WxSide *d = &gSide[gListen];
	bool open;

	if (!s_rc_init) {
		RECENT_Init(&s_rc);
		s_rc_init = true;
	}
	open = WR_Open() && !APP_Transmitting() && !APPS2_HoldsRadio() && !WR_MonitorOn() && d->t.squelch
	       && UI_Now() != SCR_WEATHER;
	if (open) {
		uint32_t f = WR_TunedRx();
		if (!s_rc_open)
			RECENT_Open(&s_rc, gListen, f, now);
		RECENT_Level(&s_rc, WR_Dbm(), f == d->t.rx ? d->t.rx_tone : 0, now);
	} else if (s_rc_open)
		RECENT_Close(&s_rc, now);
	s_rc_open = open;
}

static void rc_draw(void)
{
	uint8_t n = RECENT_Count(&s_rc);
	uint32_t now = SYSTEM_Ms();
	char b[48], f[12];

	UI_Title("Recent");
	if (!n) {
		gfx_rrect(LIST_X, LIST_Y, 122, 66, 10, C_CARD);
		gfx_tile(IC_RECENT, 55, LIST_Y + 8, 18, 12, C_PURPLE);
		gfx_text_c(&F_ROW, 64, LIST_Y + 42, "Nothing heard yet", C_TEXT);
		gfx_text_c(&F_SMALL, 64, LIST_Y + 55, "What it hears shows here", C_DIM);
		UI_Hint("EXIT back");
		return;
	}
	if (s_rc_sel >= n)
		s_rc_sel = (uint8_t)(n - 1u);
	{
		int rows = n < 4u ? n : 4, top = s_rc_sel >= 4u ? s_rc_sel - 3 : 0;
		gfx_rrect(LIST_X, LIST_Y, 122, rows * ROW_H, 10, C_CARD);
		for (int r = 0; r < rows; r++) {
			const RecentItem *e = RECENT_At(&s_rc, (uint8_t)(top + r));
			int y = LIST_Y + r * ROW_H;
			bool sel = top + r == s_rc_sel;
			if (!e)
				break;
			if (sel)
				gfx_rrect(LIST_X + 1, y + (r ? 0 : 1), 120, ROW_H - 1, 8, C_SEL);
			else if (r)
				gfx_fill(LIST_X + 6, y, 110, 1, C_HAIR);
			b[0] = e->side ? 'B' : 'A';
			b[1] = 0;
			gfx_disc16((LIST_X + 10) * 16, (y + 8) * 16 + 8, 88, e->side ? C_ORANGE : C_BLUE);
			gfx_text_c(&F_TINY, LIST_X + 10, y + 11, b, C_TEXT);
			freq7(f, e->f);
			gfx_text(&F_BODYB, LIST_X + 19, y + 12, f, C_TEXT);
			RECENT_Ago(b, now, e->t1);
			gfx_text_r(&F_SMALL, LIST_X + 117, y + 12, b, sel ? C_TEXT : C_DIM);
		}
	}
	{
		const RecentItem *e = RECENT_At(&s_rc, s_rc_sel);
		const char *who = e ? WHO_Said(e->f, e->t0, e->t1) : 0;
		if (who) {                           /* (0.2.0) the name tag heard there (who.c), and the level if it fits */
			wx_strcpy(b, who, sizeof b);
			UI_SUnits(f, e->peak);
			wx_cat(b, "  ");
			wx_cat(b, f);
			gfx_text_c(&F_SMALL, 64, LIST_Y + (n < 4u ? n : 4) * ROW_H + 12, gfx_text_w(&F_SMALL, b) <= 122 ? b : who, C_TEAL);
		} else if (e) {
			UI_SUnits(b, e->peak);
			if (e->tone) {
				wx_cat(b, "  ");
				TONE_Format(b + wx_strlen(b), e->tone);
			}
			if (e->count > 1u) {
				wx_cat(b, "  x");
				wx_dec(b + wx_strlen(b), e->count, 0);
			}
			{
				uint32_t s = (e->t1 - e->t0) / 1000u;
				wx_cat(b, "  ");
				wx_dec(b + wx_strlen(b), s ? s : 1u, 0);
				wx_cat(b, " s");
			}
			gfx_text_c(&F_SMALL, 64, LIST_Y + (n < 4u ? n : 4) * ROW_H + 12, b, C_DIM);
		}
	}
	UI_Hint("MENU tune   EXIT back");
}

static void rc_key(uint8_t k)
{
	uint8_t n = RECENT_Count(&s_rc);

	switch (k) {
	case KEY_UP:
		if (s_rc_sel)
			s_rc_sel--;
		break;
	case KEY_DOWN:
		if (s_rc_sel + 1u < n)
			s_rc_sel++;
		break;
	case KEY_MENU:
		if (n && RECENT_At(&s_rc, s_rc_sel))
			tune_side(RECENT_At(&s_rc, s_rc_sel)->f);
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

/* ============================================================================================ TONE SCAN */
static ToneVote s_tv;
static uint16_t s_tsc, s_tsc_tunes;

static void tsc_start(void)
{
	WxTune t = gSide[gActive].t;

	if (APP_Transmitting())
		return;

	t.rx_tone = 0;                               /* the squelch on the carrier: any tone is heard */
	gListen = gActive;
	WR_Tune(&t);
	WR_CssScan();
	s_tsc_tunes = WR_Tunes();
	TV_Reset(&s_tv);
}

static void tsc_tick(void)
{
	uint16_t t;

	if (APP_Transmitting())
		return;
	if (WR_Tunes() != s_tsc_tunes)
		tsc_start();
	t = TV_Add(&s_tv, WR_CssTake(WR_Open() || WR_Carrier()));
	if (t) {
		s_tsc = t;
		TV_Reset(&s_tv);
	}
}

static void tsc_draw(void)
{
	char b[24];
	int dbm = WR_Dbm();
	bool heard = WR_Open();

	UI_Title("Tone scan");
	gfx_rrect(LIST_X, LIST_Y, 122, 80, 12, C_CARD);
	b[0] = gActive ? 'B' : 'A';
	b[1] = ' ';
	freq7(b + 2, gSide[gActive].t.rx);
	gfx_text(&F_SMALL, LIST_X + 7, LIST_Y + 12, b, C_DIM);
	gfx_text_r(&F_SMALLB, LIST_X + 115, LIST_Y + 12, heard ? "Hearing" : "Waiting", heard ? C_GREEN : C_DIM2);
	if (s_tsc) {
		TONE_Format(b, s_tsc);
		if (TONE_Kind(s_tsc) == TONE_CTCSS) {
			int x = gfx_text(&F_NUM, LIST_X + 10, LIST_Y + 44, b, C_TEXT);
			gfx_text(&F_BODY, x + 4, LIST_Y + 44, "Hz", C_DIM);
		} else
			gfx_text(&F_TITLE, LIST_X + 10, LIST_Y + 42, b, C_TEXT);
		gfx_text(&F_SMALL, LIST_X + 10, LIST_Y + 56, TONE_Kind(s_tsc) == TONE_CTCSS ? "CTCSS" : "DCS", C_TEAL);
	} else {
		gfx_text(&F_ROW, LIST_X + 10, LIST_Y + 40, heard ? "Reading" WX_ELL : "No signal", heard ? C_TEXT : C_DIM);
		gfx_text(&F_SMALL, LIST_X + 10, LIST_Y + 54, "Key up the other radio", C_DIM2);
	}
	UI_Meter(LIST_X + 8, LIST_Y + 64, 106, dbm, heard, false);
	UI_Hint(s_tsc ? "MENU use on VFO   0 again" : "EXIT back");
}

static void tsc_key(uint8_t k)
{
	WxSide *d = &gSide[gActive];
	char b[24];

	switch (k) {
	case KEY_MENU:
		if (!s_tsc)
			break;
		if (d->mode != MODE_VFO) {
			UI_Note("VFO only: CPS for channels", C_ORANGE);
			break;
		}
		d->rx_tone = d->tx_tone = s_tsc;
		APP_SideChanged(gActive);
		tsc_start();
		wx_strcpy(b, "Tone ", sizeof b);
		TONE_Format(b + 5, s_tsc);
		UI_Note(b, C_GREEN);
		break;
	case KEY_0:
		s_tsc = 0;
		TV_Reset(&s_tv);
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

/* ============================================================================================ dispatch */
bool APPS2_HoldsRadio(void)
{
	Screen_t s = UI_Now();
	return s == SCR_SCOPE || s == SCR_FINDER || s == SCR_TONESCAN || UQ_HoldsRadio(s) || APPS3_HoldsRadio(s) || SIG_HoldsRadio() || EXT_HoldsRadio(s) || ALERT_Holds() || ALERT_CheckOpen();
}

static void hold_radio(void)
{
	SCAN_Stop();
	WR_Monitor(false);
	gListen = gActive;
}

static void give_back(void)
{
	WR_Mute(false);
	gListen = gActive;
	DW_Reset();
	APP_Retune();
}

void APPS2_Open(Screen_t s)
{
	switch (s) {
	case SCR_TEXT:
		SCAN_Stop();
		if (!s_line_ok) {
			MTAP_Init(&s_line);
			s_line_ok = true;
		}
		s_view = gTxr.asked ? TV_THREAD : TV_ASK;   /* (0.2) the first opening asks about receipts, No chosen */
		s_ask_yes = false;
		TXR_App(true);
		break;
	case SCR_SCOPE:
		hold_radio();
		WR_Mute(true);
		sc_plan(gSide[gActive].t.rx);
		break;
	case SCR_FINDER:
		hold_radio();
		RF_Start(&s_rf, s_rf_band);
		s_rf_tuned = false;
		break;
	case SCR_RECENT:
		s_rc_sel = 0;
		break;
	case SCR_TONESCAN:
		hold_radio();
		s_tsc = 0;
		tsc_start();
		break;
	default:
		if (!EXT_Open(s))
			SIG_Open(s);                 /* the signalling apps (sig.c) */
		break;
	}
}

void APPS2_Close(Screen_t s)
{
	switch (s) {
	case SCR_TEXT:
		MTAP_Commit(&s_line);
		TXR_App(false);
		break;
	case SCR_SCOPE:
		TM_Stop();                               /* (TIME MACHINE records only while the Scope is open) */
		give_back();
		break;
	case SCR_FINDER:
	case SCR_TONESCAN:
		give_back();
		break;
	default:
		if (!EXT_Close(s))
			SIG_Close(s);
		break;
	}
}

void APPS2_Draw(Screen_t s)
{
	switch (s) {
	case SCR_TEXT:     text_draw(); break;
	case SCR_EDIT:     ed_draw(); break;
	case SCR_SCOPE:    sc_draw(); break;
	case SCR_FINDER:   rf_draw(); break;
	case SCR_RECENT:   rc_draw(); break;
	case SCR_TONESCAN: tsc_draw(); break;
	default:           if (!EXT_Draw(s)) SIG_Draw(s); break;
	}
}

uint16_t APPS2_Every(Screen_t s)
{
	switch (s) {
	case SCR_RECENT: return 1000;
	case SCR_FINDER: return 150;
	default:         return EXT_Every(s) ? EXT_Every(s) : SIG_Every(s);
	}
}

void APPS2_Tick(Screen_t s)
{
	switch (s) {
	case SCR_TEXT:     MTAP_Tick(&s_line, SYSTEM_Ms()); break;   /* (the line's letter ends after a pause) */
	case SCR_EDIT:     MTAP_Tick(&s_ed, SYSTEM_Ms()); break;
	case SCR_SCOPE:    sc_tick(); break;
	case SCR_FINDER:   rf_tick(); break;
	case SCR_TONESCAN: tsc_tick(); break;
	default:           if (!EXT_TickScr(s)) SIG_Tick(s); break;
	}
}

void APPS2_Key(Screen_t s, uint8_t k, bool lng, bool rpt)
{
	(void)rpt;
	switch (s) {
	case SCR_TEXT:     text_key(k, lng); break;
	case SCR_EDIT:     ed_key(k, lng); break;
	case SCR_SCOPE:    sc_key(k); break;
	case SCR_FINDER:   rf_key(k); break;
	case SCR_RECENT:   rc_key(k); break;
	case SCR_TONESCAN: tsc_key(k); break;
	default:           if (!EXT_Key(s, k, lng, rpt)) SIG_Key(s, k, lng, rpt); break;   /* (EXIT goes back for any other) */
	}
}
