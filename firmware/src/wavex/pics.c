/* WaveX Mini / wavexradio.com: PICTURES (SCR_PICS): a picture sent by SSTV, Robot 36 colour, read by any SSTV app held to
 * another radio's speaker. Our own code.
 *
 * The pictures: up to four of the user's own, put into the external flash by the WaveX CPS (pics.h), and two the radio
 * draws by itself, line by line while it sends: a test card and a CQ card, both with the call sign from Text's settings.
 *
 * Sending: the radio chip's tone generator plays the tones (as it plays the Morse ID, txtradio.c), its frequency
 * register written whenever the tone changes. Everything is timed from the crystal timer against the picture's own
 * start (sstv.h), so nothing adds up: after a slow moment the next tone is the right one for that instant. One line's
 * bytes are read, and the keys, the cable, the battery and the power switch looked at, during each line's 12 ms of
 * sync. The main loop doesn't run meanwhile (37 s and the ID): EXIT or a PTT stops it within a line (0.15 s).
 *   The rules: ham bands only, simplex on the shown side, a call sign set, and everything PTT asks (APP_DataTxBegin);
 * the time-out must be long enough for the whole picture; "DE <call>" in Morse ends it, in the same transmission
 * (47 CFR 97.119). Nothing is ever sent by itself. */
#include "wavex/ext.h"
#include "wavex/pics.h"
#include "wavex/sstv.h"
#include "wavex/txp.h"
#include "app/scratch.h"
#include "board.h"
#include "driver/bk4819.h"
#include "driver/extflash.h"
#include "driver/gpio.h"
#include "driver/keyboard.h"
#include "driver/st7735s.h"
#include "driver/system.h"
#include "store/settings.h"

#define N_PICS   (PIC_SLOTS + 2u)            /* the slots, then the two the radio draws */
enum { SRC_CARD = PIC_SLOTS, SRC_CQ };
#define TH_W     24
#define TH_H     18
#define PV_W     128
#define PV_H     96
#define ST_W     128                         /* a line of text for the drawn pictures: a strip of coverage, 0-255 */
#define ST_H     24
#define ST_N     3
#define ROWS     4
#define NO_STRIP 0xFFu

typedef struct {
	uint8_t y[PIC_W], c[PIC_CW];             /* the line being made or sent */
	union {
		struct {
			uint8_t  strip[ST_N][ST_H][ST_W];
			uint16_t thumb[N_PICS][TH_H][TH_W];
		} l;
		struct {                             /* the preview: brightness for every point, colour for every 4 x 4 */
			uint8_t y[PV_H][PV_W];
			uint8_t ry[PV_H / 4][PV_W / 4], by[PV_H / 4][PV_W / 4];
		} v;
	} u;
} PicMem;
_Static_assert(sizeof(PicMem) <= SCRATCH_LEN, "PICTURES' memory");
#define M ((PicMem *)(void *)gScratch)

enum { V_LIST = 0, V_PIC };
static uint8_t s_view, s_sel, s_top, s_strip, s_have;   /* s_have: bit n: slot n has a picture */
static bool    s_ready, s_sending;                      /* what the view needs is in M */
static uint16_t s_tones;                                /* tones a line at the last sending */
static uint8_t s_stw[ST_N];                             /* the strips' widths */

/* ------------------------------------------------------------------------------------------- the slots */
static uint32_t at(uint8_t slot) { return PIC_BASE + (uint32_t)slot * PIC_SLOT; }

static bool head_ok(const PicHead *h)
{
	return h->magic == PIC_MAGIC && h->ver == 1u && h->fmt == PIC_FMT_R36 && h->w == PIC_W && h->h == PIC_H && h->len == PIC_LEN;
}

bool PICS_Head(uint8_t slot, PicHead *h)
{
	if (slot >= PIC_SLOTS || !APP_MemoryOk())
		return false;
	EXTFLASH_Read(at(slot), (uint8_t *)h, sizeof *h);
	if (!head_ok(h) || h->done != PIC_DONE)
		return false;
	h->name[sizeof h->name - 1u] = 0;
	for (unsigned i = 0; h->name[i]; i++)
		if (h->name[i] < 32 || h->name[i] > 126)
			h->name[i] = '?';
	return true;
}

bool PICS_Commit(uint8_t slot)
{
	uint8_t b[128];
	PicHead h;
	uint32_t c = 0xFFFFFFFFu, done = PIC_DONE;

	if (slot >= PIC_SLOTS || !APP_MemoryOk() || BATT_Empty())
		return false;
	EXTFLASH_Read(at(slot), (uint8_t *)&h, sizeof h);
	if (!head_ok(&h) || (h.done != 0xFFFFFFFFu && h.done != PIC_DONE))
		return false;
	for (uint32_t o = 0; o < PIC_LEN; o += sizeof b) {
		EXTFLASH_Read(at(slot) + PIC_DATA + o, b, sizeof b);
		for (unsigned i = 0; i < sizeof b; i++) {        /* the CRC, four bits at a time */
			static const uint32_t T[16] = { 0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u,
				0x4DB26158u, 0x5005713Cu, 0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u,
				0xA00AE278u, 0xBDBDF21Cu };
			c ^= b[i];
			c = c >> 4 ^ T[c & 15u];
			c = c >> 4 ^ T[c & 15u];
		}
		if (!(o & 0xFFFu))
			SYSTEM_WatchdogClear();
	}
	if (~c != h.crc)
		return false;
	s_ready = false;
	return h.done == PIC_DONE || EXTFLASH_Program(at(slot) + 60u, (const uint8_t *)&done, 4) == 0;
}

bool PICS_Busy(void) { return s_sending; }

/* ------------------------------------------------------------------------------------------- the drawn pictures */
typedef struct { const WxFont *f; int16_t y; uint16_t inv; uint8_t r, g, b; } Line;   /* inv: 256 / the size it grows by */
static const Line CARD[ST_N] = { { &F_BIG, 162, 107, 255, 255, 255 }, { &F_BIG, 196, 116, 255, 214, 10 }, { 0, 0, 0, 0, 0, 0 } };
static const Line CQ[ST_N] = { { &F_BIG, 26, 78, 255, 255, 255 }, { &F_BIG, 98, 92, 255, 214, 10 }, { &F_SMALLB, 186, 116, 200, 230, 255 } };

/* the texts of a drawn picture, by our own fonts, taken from the frame (which is drawn again after it) */
static void strips(uint8_t src)
{
	const Line *l = src == SRC_CQ ? CQ : CARD;
	bool was = gfx_raw(true);
	char b[24];

	gfx_clip_all();
	for (int i = 0; i < ST_N; i++) {
		s_stw[i] = 0;
		if (!l[i].f)
			continue;
		b[0] = 0;
		if (src == SRC_CQ)
			wx_strcpy(b, i == 0 ? "CQ CQ CQ" : i == 1 ? "de " : "SSTV from a WaveX Mini", sizeof b);
		else if (!i)
			wx_strcpy(b, "WaveX Mini", sizeof b);
		if (i == 1)
			wx_cat(b, gTxr.call[0] ? gTxr.call : "(no call sign)");
		gfx_fill(0, 0, ST_W, ST_H, 0);
		gfx_text(l[i].f, 1, 18, b, 0xFFFF);
		{
			int w = gfx_text_w(l[i].f, b) + 2;
			s_stw[i] = (uint8_t)(w > ST_W ? ST_W : w);
		}
		for (int y = 0; y < ST_H; y++)
			for (int x = 0; x < ST_W; x++)
				M->u.l.strip[i][y][x] = (uint8_t)((gfx_get(x, y) >> 5 & 63u) * 4u);
	}
	gfx_raw(was);
	s_strip = src;
}

/* one line of a drawn picture as R, G, B, every step'th point */
static void drawn(uint8_t src, unsigned y, uint8_t rgb[PIC_W][3])
{
	static const uint8_t BAR[8][3] = { { 255, 255, 255 }, { 255, 255, 0 }, { 0, 255, 255 }, { 0, 255, 0 },
	                                   { 255, 0, 255 }, { 255, 0, 0 }, { 0, 0, 255 }, { 0, 0, 0 } };
	const Line *l = src == SRC_CQ ? CQ : CARD;

	for (unsigned x = 0; x < PIC_W; x++) {
		uint8_t *p = rgb[x];
		if (src == SRC_CQ) {
			unsigned edge = y < 6u || y >= 234u || x < 6u || x >= 314u;
			p[0] = (uint8_t)(edge ? 100 : 16 + y / 12u);
			p[1] = (uint8_t)(edge ? 210 : 40 + y / 3u);
			p[2] = (uint8_t)(edge ? 255 : 110 + y / 4u);
		} else if (y < 116u) {
			p[0] = BAR[x / 40u][0];
			p[1] = BAR[x / 40u][1];
			p[2] = BAR[x / 40u][2];
		} else if (y < 146u)
			p[0] = p[1] = p[2] = (uint8_t)(x * 255u / 319u);
		else {
			p[0] = 10;
			p[1] = 20;
			p[2] = 44;
		}
	}
	for (int i = 0; i < ST_N; i++) {         /* the texts, grown with straight lines between the points */
		int v, w, x0;
		if (!l[i].f || (int)y < l[i].y)
			continue;
		v = ((int)y - l[i].y) * l[i].inv;
		if (v >> 8 >= ST_H - 1)
			continue;
		w = (int)s_stw[i] * 256 / l[i].inv;
		x0 = ((int)PIC_W - w) / 2;
		for (int x = x0 < 0 ? 0 : x0; x < x0 + w && x < (int)PIC_W; x++) {
			int u = (x - x0) * l[i].inv, a, b, c;
			const uint8_t *s = &M->u.l.strip[i][v >> 8][u >> 8];
			if (u >> 8 >= ST_W - 1)
				break;
			a = s[0] * (256 - (u & 255)) + s[1] * (u & 255);
			b = s[ST_W] * (256 - (u & 255)) + s[ST_W + 1] * (u & 255);
			c = (a * (256 - (v & 255)) + b * (v & 255)) >> 16;
			if (c > 4) {
				rgb[x][0] = (uint8_t)(rgb[x][0] + (l[i].r - rgb[x][0]) * c / 252);
				rgb[x][1] = (uint8_t)(rgb[x][1] + (l[i].g - rgb[x][1]) * c / 252);
				rgb[x][2] = (uint8_t)(rgb[x][2] + (l[i].b - rgb[x][2]) * c / 252);
			}
		}
	}
}

/* line n of a picture into M->y and M->c, as it is sent */
static void row(uint8_t src, unsigned n)
{
	if (src < PIC_SLOTS) {
		EXTFLASH_Read(at(src) + PIC_DATA + n * PIC_W, M->y, PIC_W);
		EXTFLASH_Read(at(src) + PIC_DATA + PIC_W * PIC_H + n * PIC_CW, M->c, PIC_CW);
		return;
	}
	if (s_strip != src)
		strips(src);
	{
		/* one line of RGB at a time: the colour is taken from the line itself, not from two (the drawn pictures change
		 * little from line to line) */
		uint8_t (*rgb)[3] = (uint8_t (*)[3])(void *)(gScratch + SCRATCH_LEN - PIC_W * 3u);
		_Static_assert(sizeof(PicMem) - sizeof(((PicMem *)0)->u) + sizeof(((PicMem *)0)->u.l) + PIC_W * 3u <= SCRATCH_LEN, "room for it");
		drawn(src, n, rgb);
		for (unsigned x = 0; x < PIC_W; x++)
			M->y[x] = SSTV_Y(rgb[x][0], rgb[x][1], rgb[x][2]);
		for (unsigned x = 0; x < PIC_CW; x++) {
			int r = (rgb[2 * x][0] + rgb[2 * x + 1][0]) / 2, g = (rgb[2 * x][1] + rgb[2 * x + 1][1]) / 2;
			int b = (rgb[2 * x][2] + rgb[2 * x + 1][2]) / 2;
			M->c[x] = n & 1u ? SSTV_BY(r, g, b) : SSTV_RY(r, g, b);
		}
	}
}

/* ------------------------------------------------------------------------------------------- previews */
static bool have(uint8_t src) { return src >= PIC_SLOTS || (s_have >> src & 1u); }

static void look(void)                       /* which slots have a picture */
{
	PicHead h;
	s_have = 0;
	for (uint8_t i = 0; i < PIC_SLOTS; i++)
		if (PICS_Head(i, &h))
			s_have |= (uint8_t)(1u << i);
}

static void thumbs(void)
{
	s_strip = NO_STRIP;
	for (uint8_t i = 0; i < N_PICS; i++) {
		uint8_t ry[TH_W];
		if (!have(i))
			continue;
		for (unsigned y = 0; y < TH_H; y++) {
			unsigned n = (y * PIC_H / TH_H + 6u) & ~1u;
			row(i, n);
			for (unsigned x = 0; x < TH_W; x++)
				ry[x] = M->c[x * PIC_CW / TH_W + 3u];
			row(i, n + 1u);
			for (unsigned x = 0; x < TH_W; x++) {
				unsigned at = x * PIC_W / TH_W + 6u;
				M->u.l.thumb[i][y][x] = SSTV_Rgb((M->y[at] + M->y[at + 2u] + M->y[at - 3u] + M->y[at - 5u]) / 4, ry[x], M->c[at / 2u]);
			}
		}
		SYSTEM_WatchdogClear();
	}
}

/* the picture for the screen, kept so that it can be drawn again quickly. The drawn pictures' texts are in the same
 * memory, so it is made in the frame first and moved when it is whole */
static void preview(uint8_t src)
{
	uint16_t line[PV_W];                     /* (256 bytes) */
	bool was = gfx_raw(true);

	s_strip = NO_STRIP;
	if (src >= PIC_SLOTS)
		strips(src);
	for (unsigned y = 0; y < PV_H; y++) {
		unsigned n = y * 5u / 2u;
		row(src, n);
		for (unsigned x = 0; x < PV_W; x++) {
			unsigned a = x * 5u / 2u;
			line[x] = (uint16_t)((M->y[a] + M->y[a + 1u]) / 2u);
		}
		if (y % 4u == 0) {                   /* the colour of these four: R-Y, then B-Y from the next line, packed above it */
			row(src, n & ~1u);
			for (unsigned x = 0; x < PV_W / 4u; x++)
				line[x * 4u] |= (uint16_t)(M->c[x * 5u + 2u] << 8);
			row(src, n | 1u);
			for (unsigned x = 0; x < PV_W / 4u; x++)
				line[x * 4u + 1u] |= (uint16_t)(M->c[x * 5u + 2u] << 8);
		}
		gfx_row((int)(y + 16u), line);
	}
	{
		const uint16_t *f = gfx_pixels() + 16u * 128u;
		for (unsigned y = 0; y < PV_H; y++)
			for (unsigned x = 0; x < PV_W; x++) {
				uint16_t v = f[y * PV_W + x];
				M->u.v.y[y][x] = (uint8_t)v;
				if (y % 4u == 0 && x % 4u == 0)
					M->u.v.ry[y / 4u][x / 4u] = (uint8_t)(v >> 8);
				else if (y % 4u == 0 && x % 4u == 1u)
					M->u.v.by[y / 4u][x / 4u] = (uint8_t)(v >> 8);
			}
	}
	s_strip = NO_STRIP;
	gfx_raw(was);
}

/* ------------------------------------------------------------------------------------------- may it send? */
static bool usual(uint32_t f)                /* where SSTV is sent: the US 145.500, 144.550; Europe 144.500, 433.400 */
{
	return f == 14550000u || f == 14455000u || f == 14450000u || f == 43340000u;
}

static uint32_t need_ms(void)                /* the whole transmission */
{
	char b[TXR_CALL_MAX + 4] = "DE ";
	wx_cat(b, gTxr.call);
	return 100u + SSTV_TOTAL / (SSTV_TPS / 1000u) + 200u + MORSE_Ms(b, MORSE_WPM) + 100u;
}

static void tune_of(WxTune *t)
{
	*t = gSide[gActive].t;
	t->rx_tone = t->tx_tone = 0;
}

static const char *why_not(WxTune *t)
{
	static char tot[] = "Set time-out: 00 s";
	const WxSide *d = &gSide[gActive];

	tune_of(t);
	if (!t->tx || d->rx_only)
		return "Receive only here";
	if (t->tx != t->rx)
		return "Simplex only";
	if (TXP_Service(t->tx) != SVC_HAM)
		return "Ham bands only";
	if (!TXP_CallOk(gTxr.call))
		return "Set call sign in Text";
	if (APP_TotMs() < need_ms()) {
		uint32_t s = (need_ms() + 14999u) / 15000u * 15u;
		tot[14] = (char)('0' + s / 10u % 10u);
		tot[15] = (char)('0' + s % 10u);
		return tot;
	}
	return WR_TxRefusal(t);
}

/* ------------------------------------------------------------------------------------------- sending */
static uint8_t  s_low, s_ptt_n;
static uint16_t s_word;
static uint32_t s_writes;

static void tone(uint16_t w)
{
	if (w == s_word)
		return;
	s_word = w;
	s_writes++;
	BK4819_WriteRegister(BK4819_REG_71, w);
}

/* once a line, and ten times a second in the header and the ID: may it go on? 0, or what to say */
static const char *stop_why(bool batt)
{
	SYSTEM_WatchdogClear();
	s_ptt_n = KEYBOARD_Poll() == KEY_EXIT || APP_PttRaw(0) || APP_PttRaw(1) ? (uint8_t)(s_ptt_n + 1u) : 0;
	if (s_ptt_n >= 2u)                       /* two looks in a row (0.3 s): not a glitch of our own signal's */
		return "Stopped: say your call";
	if (GPIO_CheckBit(PIN_POWER_SENSE))      /* the power switch: the main loop turns it off */
		return "Stopped: say your call";
	if (APP_CableByte())
		return "Cable busy: no TX";
	if (batt) {                              /* sending pulls the voltage down: only well under empty counts */
		uint16_t cv = BATT_ReadNow();
		s_low = cv >= FLAT_MIN_CV && cv < FLAT_CV - 30u ? (uint8_t)(s_low + 1u) : 0;
		if (s_low >= 3u)
			return "Battery low: no TX";
	}
	return 0;
}

/* the clock, and a way out if it stands still */
static uint32_t s_still, s_seen;
static uint32_t ticks(uint32_t from)
{
	uint32_t t = SYSTEM_Raw();
	if (t != s_seen) {
		s_seen = t;
		s_still = 0;
	} else
		s_still++;
	return t - from;
}
#define STUCK (s_still > 200000u)

static const char *send(uint8_t src)
{
	char id[TXR_CALL_MAX + 4] = "DE ";
	const char *why;
	uint32_t t0, t, look;
	uint16_t mic, r70, r71;
	uint8_t mn;
	WxTune tn;
	uint16_t *m = &M->u.l.thumb[0][0][0];    /* the ID's Morse: the thumbnails' memory isn't needed now */

	why = why_not(&tn);
	if (why)
		return why;
	if (gStock.raw[SET_BCL] && (WR_Open() || WR_Carrier()))
		return "Channel busy";
	wx_cat(id, gTxr.call);
	mn = MORSE_Plan(id, MORSE_WPM, m, 160);
	if (!mn)
		return "ID too long";
	SCAN_Stop();
	row(src, 0);                             /* (the drawn pictures' texts are made now) */
	why = APP_DataTxBegin(&tn);
	if (why)
		return why;
	s_sending = true;
	s_low = s_ptt_n = 0;
	s_word = 0;
	s_writes = 0;
	s_still = 0;
	mic = BK4819_ReadRegister(BK4819_REG_7D);
	r70 = BK4819_ReadRegister(BK4819_REG_70);
	r71 = BK4819_ReadRegister(BK4819_REG_71);
	BK4819_SetMicGain(0);
	tone(SSTV_WORD(1900));
	BK4819_WriteRegister(BK4819_REG_70, 0xBC00);
	BK4819_TxToneMode(true);

	t0 = SYSTEM_Raw() + SSTV_MS(1000);       /* 100 ms of carrier first: the receivers' squelch opens */
	while ((int32_t)ticks(t0) < 0 && !STUCK)
		;
	for (look = 0; !why && (t = ticks(t0)) < SSTV_VIS && !STUCK;) {
		tone(SSTV_VisTone(t));
		if (t - look > SSTV_MS(1000) && t < SSTV_MS(5900)) {   /* not among the bits */
			look = t;
			why = stop_why(false);
		}
	}
	s_writes = 0;
	for (unsigned n = 0; !why && n < SSTV_LINES; n++) {
		uint32_t l0 = t0 + SSTV_VIS + n * SSTV_LINE;
		tone(SSTV_WORD(1200));
		why = stop_why(n % 8u == 7u);
		if (why)
			break;
		row(src, n);
		PHONE_Breathe();                     /* Bluetooth's link stays up */
		ST7735S_FillRect((uint8_t)(10u + n * 107u / 239u), 105, 1, 4, RGB(48, 209, 88));    /* the bar on the panel */
				while ((t = ticks(l0)) < SSTV_LINE && !STUCK)
			tone(SSTV_LineTone(n, t, M->y, M->c));
		if (STUCK)
			why = "Clock stopped";
	}
	s_tones = (uint16_t)(s_writes / SSTV_LINES);
	/* the call sign in Morse. Stopped by the user: unkeyed at once, and the screen asks for the call by voice */
	if (!why) {
			BK4819_WriteRegister(BK4819_REG_70, 0);
		tone(SSTV_WORD(800));
		t0 = SYSTEM_Raw() + SSTV_MS(2000);
		while ((int32_t)ticks(t0) < 0 && !STUCK)
			;
		s_ptt_n = 0;
		for (uint8_t i = 0; i < mn && !why && !STUCK; i++) {
			uint32_t e = (uint32_t)m[i] * (SSTV_TPS / 1000u);
			BK4819_WriteRegister(BK4819_REG_70, i & 1u ? 0 : 0xBC00);
			why = stop_why(false);
			while (ticks(t0) < e && !STUCK)
				;
			t0 += e;
			SYSTEM_WatchdogClear();
		}
	}
	BK4819_WriteRegister(BK4819_REG_70, r70);
	BK4819_WriteRegister(BK4819_REG_71, r71);
	BK4819_TxToneMode(false);
	BK4819_WriteRegister(BK4819_REG_7D, mic);
	s_sending = false;
	APP_DataTxEnd();
	APP_KeysLetGo();
	gfx_invalidate();
	return why;
}

/* ------------------------------------------------------------------------------------------- the screen */
static uint8_t list_n(void)
{
	uint8_t n = 0;
	for (uint8_t i = 0; i < N_PICS; i++)
		n = (uint8_t)(n + have(i));
	return n;
}

static uint8_t nth(uint8_t k)                /* the k-th in the list: which picture */
{
	for (uint8_t i = 0; i < N_PICS; i++)
		if (have(i) && !k--)
			return i;
	return SRC_CARD;
}

static void name_of(uint8_t src, char *b, int max)
{
	PicHead h;
	if (src == SRC_CARD)
		wx_strcpy(b, "Test card", max);
	else if (src == SRC_CQ)
		wx_strcpy(b, "CQ card", max);
	else if (PICS_Head(src, &h) && h.name[0])
		wx_strcpy(b, h.name, max);
	else {
		wx_strcpy(b, "Picture 1", max);
		b[8] = (char)('1' + src);
	}
}

static void need(void)                       /* make what this view shows, once */
{
	if (s_ready)
		return;
	look();
	if (s_sel >= list_n())
		s_sel = 0;
	if (s_view == V_LIST)
		thumbs();
	else
		preview(nth(s_sel));
	s_ready = true;
	gfx_clip_all();
	gfx_fill(0, 0, 128, 128, C_BG);          /* (the frame was used to make them) */
}

static void draw_list(void)
{
	uint8_t n = list_n();
	bool was;

	UI_Title("Pictures");
	gfx_rrect(3, 28, 122, ROWS * 22, 10, C_CARD);
	for (uint8_t r = 0; r < ROWS && s_top + r < n; r++) {
		uint8_t i = (uint8_t)(s_top + r), src = nth(i);
		int y = 28 + r * 22;
		char b[24];
		if (i == s_sel)
			gfx_rrect(4, y + 1, 120, 20, 8, C_SEL);
		was = gfx_raw(true);
		for (int ty = 0; ty < TH_H; ty++)
			for (int x = 0; x < TH_W; x++)
				gfx_fill(9 + x, y + 2 + ty, 1, 1, M->u.l.thumb[src][ty][x]);
		gfx_raw(was);
		name_of(src, b, sizeof b);
		gfx_text_fit(&F_ROW, 39, y + 11, 82, b, C_TEXT);
		gfx_text(&F_SMALL, 39, y + 19, src < PIC_SLOTS ? "Yours" : "With your call sign", C_DIM);
	}
	UI_Hint(s_have ? "MENU look   EXIT back" : "Add yours in WaveX CPS");
}

static void draw_pic(void)
{
	WxTune t;
	const char *why = why_not(&t);
	uint32_t f = gSide[gActive].t.tx ? gSide[gActive].t.tx : gSide[gActive].t.rx;
	bool was = gfx_raw(true);
	char b[16];
	int x;

	for (unsigned y = 0; y < PV_H; y++) {
		uint16_t l[PV_W];
		const uint8_t *ry = M->u.v.ry[y / 4u], *by = M->u.v.by[y / 4u];
		for (unsigned i = 0; i < PV_W; i++) {
			uint16_t v = SSTV_Rgb(M->u.v.y[y][i], ry[i / 4u], by[i / 4u]);
			l[i] = (uint16_t)(v << 8 | v >> 8);
		}
		gfx_row((int)y + 12, l);
	}
	gfx_raw(was);
	if (s_sending) {
		gfx_rrect(4, 88, 120, 26, 8, C_CARD);
		gfx_text(&F_SMALLB, 10, 99, "Sending", C_RED);
		gfx_text_r(&F_SMALL, 118, 99, "Robot 36", C_DIM);
		gfx_fill(10, 105, 108, 4, C_DIM3);
		UI_Hint("EXIT or PTT stops");
		return;
	}
	if (why || !usual(f)) {
		const char *s = why ? why : "Unusual SSTV frequency";
		int w = gfx_text_w(&F_SMALLB, s) + 10;
		gfx_rrect(64 - w / 2, 93, w, 12, 6, why ? C_RED : C_ORANGE);
		gfx_text_c(&F_SMALLB, 64, 102, s, why ? C_TEXT : RGB(0, 0, 0));
	}
	wx_freq(b, f);
	x = gfx_text(&F_BODYB, 4, 116, b, C_TEXT);
	gfx_text(&F_SMALL, x + 3, 116, "MHz", C_DIM);
	gfx_text_r(&F_SMALL, 124, 116, gSide[gActive].t.power ? "36 s  Low" : "36 s  High", C_DIM);
	UI_Hint(why ? "EXIT back" : "MENU send   EXIT back");
}

static void pi_draw(void)
{
	need();
	if (s_view == V_LIST)
		draw_list();
	else
		draw_pic();
}

static void pi_open(void)
{
	s_view = V_LIST;
	s_ready = false;
	s_strip = NO_STRIP;
}

static void pi_key(uint8_t k, bool lng, bool rpt)
{
	uint8_t n = list_n();
	(void)lng;

	if (k == KEY_UP || k == KEY_DOWN) {
		s_sel = (uint8_t)(k == KEY_UP ? (s_sel ? s_sel - 1 : n - 1) : (s_sel + 1 < n ? s_sel + 1 : 0));
		if (s_sel < s_top)
			s_top = s_sel;
		if (s_sel >= s_top + ROWS)
			s_top = (uint8_t)(s_sel - ROWS + 1);
		if (s_view == V_PIC)
			s_ready = false;
		return;
	}
	if (rpt)
		return;
	if (k == KEY_EXIT) {
		if (s_view == V_LIST) {
			UI_Back();
			return;
		}
		s_view = V_LIST;
		s_ready = false;
	} else if (k == KEY_MENU && s_view == V_LIST) {
		s_view = V_PIC;
		s_ready = false;
	} else if (k == KEY_MENU) {
		uint8_t src = nth(s_sel);
		const char *why;
		WxTune t;
		why = why_not(&t);
		if (!why && gStock.raw[SET_BCL] && (WR_Open() || WR_Carrier()))
			why = "Channel busy";
		if (!why) {
			s_sending = true;                /* "Sending" up before it starts: the screen waits then */
			UI_Draw(true);
			s_sending = false;
			s_strip = NO_STRIP;
			s_ready = false;                 /* (the picture's lines use the preview's memory) */
			why = send(src);
		}
		if (why)
			UI_Note(why, why[0] == 'S' && why[1] == 't' ? C_ORANGE : C_RED);
		else {
			char b[24];
			wx_strcpy(b, "Sent, ", sizeof b);
			wx_dec(b + 6, s_tones, 0);
			wx_cat(b, " tones a line");
			UI_Note(b, C_GREEN);
		}
	}
}

const ExtApp X_PICS = { SCR_PICS, false, pi_open, 0, pi_draw, 0, pi_key, 0 };
