/* WaveX Mini / wavexradio.com: RFI HUNTER, a noise-floor meter for finding interference (LED bulbs, chargers, power
 * supplies). Tuned where nothing transmits, the radio chip's reading (0.5 dB steps) is the noise there: it rises near
 * a source. Clicks on the MCU's DAC speed up as it rises over the level zeroed (MENU), as a Geiger counter does; a
 * graph of the last 30 s with a peak hold. Receive only; the radio's own audio is off meanwhile. Our own code.
 * The clicks come from the MCU's audio DAC (Open UV-5R Mini's beep path, fmrx.c), never from the BK4819's tone
 * generator: its tone was heard on the air on these radios. */
#include "wavex/uniq.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "platform/jl_sdk/fmrx.h"

#define HIST      116u          /* the graph: one column every 250 ms, 29 s */
#define COL_MS    250u
#define SPAN_DB2  72            /* the graph's height: 36 dB (in 0.5 dB) from 6 dB under the zero */

typedef struct {
	uint32_t f;                 /* 10 Hz */
	uint16_t avg8;              /* the reading smoothed, x 8 (0.5 dB units) */
	uint16_t zero;              /* the level zeroed (0.5 dB units); 0: the lowest seen so far */
	uint16_t low;               /* the lowest smoothed level since tuned */
	uint8_t  hist[HIST], hold[HIST];   /* each column's highest reading, (dBm + 160) x 2 up to 255 (0: none) */
	uint8_t  n, head, col_max;
	uint32_t col_ms, seed, settle_ms;
	bool     sound, dac, help;
	uint16_t clicks;            /* this second's, for the screen */
} Rfi;
static Rfi *r;

static void tune(uint32_t f)
{
	WxTune t = { 0 };
	if (f < 1800000u)
		f = 1800000u;
	if (f > 130000000u)
		f = 130000000u;
	if (f > 66000000u && f < 84000000u)
		f = f < 75000000u ? 66000000u : 84000000u;   /* the chip's gap */
	r->f = f;
	t.rx = f;
	t.am = f >= 10800000u && f < 13600000u;
	t.narrow = true;
	t.squelch = 9;
	WR_Mute(true);
	WR_Tune(&t);
	r->avg8 = 0;
	r->low = 0xFFFF;
	r->settle_ms = SYSTEM_Ms() + 300u;
	r->n = r->head = 0;
	r->col_max = 0;
	r->col_ms = SYSTEM_Ms();
}

/* clicks a second for a rise of d (0.5 dB units): none under 1 dB, then doubling every 3 dB, up to 40 */
uint16_t RFI_Rate(int d)
{
	uint32_t r10;
	if (d < 2)
		return 0;
	r10 = 15u;                                    /* 1.5 a second at 1 dB */
	for (int i = 2; i < d && r10 < 400u; i += 6)
		r10 = r10 * 2u;
	return (uint16_t)((r10 > 400u ? 400u : r10) / 10u);
}

static void rfi_tick(void)
{
	uint32_t now = SYSTEM_Ms();
	uint16_t raw, lvl;
	int rise;

	if (r->dac)
		FMRX_BeepTick(WX_TICK_MS);
	if (APP_Transmitting() || (int32_t)(now - r->settle_ms) < 0)
		return;
	raw = WR_Rssi();
	r->avg8 = r->avg8 ? (uint16_t)(r->avg8 - r->avg8 / 4u + raw * 2u) : (uint16_t)(raw * 8u);   /* ~40 ms */
	lvl = (uint16_t)(r->avg8 / 8u);
	if (lvl < r->low)
		r->low = lvl;
	if (lvl > r->col_max || !r->col_max)
		r->col_max = (uint8_t)(lvl > 255u ? 255u : lvl < 1u ? 1u : lvl);
	if (now - r->col_ms >= COL_MS) {             /* a column of the graph */
		r->col_ms = now;
		r->head = (uint8_t)((r->head + 1u) % HIST);
		r->hist[r->head] = r->col_max;
		r->hold[r->head] = r->col_max;
		for (unsigned i = 0; i < HIST; i++)      /* the hold falls 0.5 dB a column */
			if (r->hold[i] > 1u && i != r->head)
				r->hold[i]--;
		if (r->n < HIST)
			r->n++;
		r->col_max = 0;
	}
	/* the clicks: at random moments, rate by the rise over the zero (or the lowest so far) */
	rise = (int)lvl - (int)(r->zero ? r->zero : r->low);
	if (r->sound && r->dac) {
		uint16_t rate = RFI_Rate(rise);
		r->seed = r->seed * 1103515245u + 12345u;
		if (rate && (r->seed >> 16) % 100u < rate) {   /* rate a second at 100 looks a second */
			FMRX_Beep(1800, 2);
			r->clicks++;
		}
	}
}

/* ------------------------------------------------------------------------------------------- the screen */
static int gy(int v, int top, int h, int base)       /* v, base: (dBm + 160) x 2 */
{
	int d = v - base;
	if (d < 0)
		d = 0;
	if (d > SPAN_DB2)
		d = SPAN_DB2;
	return top + h - 1 - d * (h - 1) / SPAN_DB2;
}

static uint16_t rise_col(int d)
{
	return d < 6 ? C_GREEN : d < 20 ? C_YELLOW : d < 40 ? C_ORANGE : C_RED;
}

static void help_draw(void)
{
	gfx_text(&F_SMALLB, 4, 23, "Finding interference", C_ORANGE);
	gfx_rrect(3, 27, 122, 88, 10, C_CARD);
	UQ_Lines(&F_SMALL, 9, 39, 110, 10, "Tune where nobody transmits. Walk round: the clicks speed up near the "
	         "source. Try LED bulbs, chargers, power supplies, routers, solar inverters; a breaker at a time.",
	         C_TEXT, 8);
	UI_Hint("* back");
}

static void rfi_draw(void)
{
	char b[24];
	uint16_t lvl = (uint16_t)(r->avg8 / 8u), ref = r->zero ? r->zero : r->low;
	int rise = r->avg8 && ref != 0xFFFF ? (int)lvl - (int)ref : 0, x, base;

	if (r->help) {
		help_draw();
		return;
	}
	/* the frequency; the sound */
	x = gfx_text(&F_SMALLB, 4, 23, UQ_Freq7(b, r->f), C_TEXT);
	gfx_text(&F_SMALL, x + 3, 23, "MHz", C_DIM);
	UQ_Pill(124 - gfx_text_w(&F_SMALLB, r->dac ? (r->sound ? "CLICKS" : "QUIET") : "NO DAC") - 8, 15,
	        r->dac ? (r->sound ? "CLICKS" : "QUIET") : "NO DAC", r->dac && r->sound ? C_GREEN : C_DIM3, C_TEXT);
	/* the level, large, and the rise over the zero */
	gfx_rrect(3, 27, 122, 32, 10, C_CARD);
	if (r->avg8) {
		int dbm2 = (int)lvl - 320;               /* 0.5 dB units */
		int a = dbm2 < 0 ? -dbm2 : dbm2;
		b[0] = '-';
		wx_dec(b + 1, (uint32_t)a / 2u, 0);
		wx_cat(b, a % 2 ? ".5" : ".0");
		gfx_text(&F_TITLE, 9, 45, b, C_TEXT);
		gfx_text(&F_SMALL, 10, 55, "dBm", C_DIM);
		b[0] = rise < 0 ? '-' : '+';
		wx_dec(b + 1, (uint32_t)(rise < 0 ? -rise : rise) / 2u, 0);
		wx_cat(b, (rise < 0 ? -rise : rise) % 2 ? ".5 dB" : ".0 dB");
		gfx_text_r(&F_BODYB, 119, 41, b, rise_col(rise));
		gfx_text_r(&F_TINY, 119, 52, r->zero ? "over zero" : "over lowest", C_DIM2);
	} else
		gfx_text(&F_ROW, 9, 47, "Settling" WX_ELL, C_DIM);
	/* the graph: the columns, the hold, the zero */
	gfx_rrect(3, 62, 122, 46, 8, C_CARD);
	base = (int)(ref == 0xFFFF ? 200u : ref) - 12;
	for (unsigned k = 0; k < r->n; k++) {
		unsigned i = (r->head + HIST - k) % HIST;
		int xx = 121 - (int)k, top = 64, h = 42;
		if (r->hist[i]) {
			int y = gy(r->hist[i], top, h, base), d = r->hist[i] - (int)ref;
			gfx_fill(xx, y, 1, top + h - y, gfx_mix(rise_col(d), C_CARD, 9, 16));
		}
		if (r->hold[i])
			gfx_fill(xx, gy(r->hold[i], top, h, base), 1, 1, C_TEXT);
	}
	if (ref != 0xFFFF)
		for (int xx = 6; xx < 122; xx += 3)
			gfx_fill(xx, gy(ref, 64, 42, base), 1, 1, C_BLUE);
	gfx_text_c(&F_SMALL, 64, 116, "* how to find it   # sound", C_DIM2);
	UI_Hint(WX_UP WX_DOWN " freq   MENU zero here");
}

static void rfi_key(uint8_t k, bool lng, bool rpt)
{
	(void)lng;
	if (r->help) {
		if (k == KEY_STAR || k == KEY_EXIT || k == KEY_MENU)
			r->help = false;
		return;
	}
	switch (k) {
	case KEY_UP:
	case KEY_DOWN:
		tune(r->f + (k == KEY_UP ? 10000u : (uint32_t)-10000));
		break;
	case KEY_0:
		if (!rpt)
			tune(gSide[gActive].t.rx);
		break;
	case KEY_MENU:
		if (!rpt && r->avg8)
			r->zero = (uint16_t)(r->avg8 / 8u);    /* this level is zero now: the clicks count what rises over it */
		break;
	case KEY_HASH:
		if (!rpt)
			r->sound = !r->sound;
		break;
	case KEY_STAR:
		if (!rpt)
			r->help = true;
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

static void rfi_open(void)
{
	r = UQ_Mem(SCR_RFI, sizeof *r, 0);
	for (unsigned i = 0; i < sizeof *r; i++)
		((uint8_t *)r)[i] = 0;
	r->seed = SYSTEM_Ms() * 2654435761u;
	FM_Stop();                                    /* the DAC: the FM radio's while it plays */
	r->dac = FMRX_BeepPrepare();
	r->sound = r->dac;
	tune(gSide[gActive].t.rx);
}

static void rfi_close(void)
{
	if (r->dac) {
		FMRX_BeepCancel();
		FMRX_BeepOff();
	}
	r = 0;
}

const UqApp UQ_RFI = { SCR_RFI, UQ_RADIO, 200, rfi_open, rfi_close, rfi_draw, rfi_key, rfi_tick, 0, 0 };
