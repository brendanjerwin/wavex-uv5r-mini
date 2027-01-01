/* WaveX Mini / wavexradio.com: REPEATER CHECK. Listens to a repeater's output (the shown side's receive frequency)
 * and reports what the radio can measure honestly: how busy it is, the CTCSS / DCS on the output, the tail, how long
 * transmissions are. Receive only. Our own code.
 *
 * The received audio doesn't reach the MCU (it goes from the radio chip to the speaker), so only the carrier and the
 * sub-audio tone are seen. The tail: once the output's tone is known, the receiver watches the tone apart from the
 * carrier. Many repeaters stop their tone when the user lets go and keep the carrier up a while: the time from the
 * tone stopping to the carrier stopping is the tail. A repeater that keeps the tone to the end gives no way to tell its
 * tail from the talk: then the shortest transmission heard is its upper bound (a short key-up is mostly tail). */
#include "wavex/uniq.h"
#include "wavex/rptfind.h"
#include "driver/bk4819.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "radio/tones.h"

#define UP_TICKS    2u          /* a carrier this many 10 ms looks in a row: up */
#define DOWN_TICKS  15u         /* gone this many: down (the squelch's own 150 ms) */
#define TONE_LOST   20u         /* the tone missing 200 ms: it stopped (the detectors drop out briefly on weak ones) */
#define NDUR        32u
#define NTAIL       16u

typedef struct {
	uint32_t t0, on_ms, up_ms, gone_ms, tone_off_ms, grace_ms;
	uint16_t tone;                  /* the output's tone (radio/tones.h); 0: not known */
	bool     none;                  /* no tone on the output (three long transmissions read none) */
	bool     up, tone_on, had_tone, tail_seen, info;
	uint8_t  up_n, down_n, miss_n, notone;
	uint16_t count, steady;         /* transmissions; of them, the tone lasting to the end */
	uint16_t dur[NDUR], tail[NTAIL];    /* 0.1 s */
	uint8_t  ndur, nt;
	int8_t   peak;
	ToneVote vote;
} Rc;
static Rc *c;

static void tune(uint16_t tone)
{
	WxTune t = gSide[gActive].t;
	t.rx_tone = tone;               /* reading: none (all heard); known: set, so its detector says when it stops */
	if (!t.squelch)
		t.squelch = 1;
	WR_Tune(&t);
	if (!tone)
		WR_CssScan();
}

static void reset(void)
{
	for (unsigned i = 0; i < sizeof *c; i++)
		((uint8_t *)c)[i] = 0;
	c->t0 = SYSTEM_Ms();
	c->peak = -128;
	TV_Reset(&c->vote);
	tune(0);
}

static void push(uint16_t *a, uint8_t *n, uint8_t max, uint32_t v)
{
	if (*n < max)
		a[(*n)++] = (uint16_t)(v > 65535u ? 65535u : v);
	else {
		for (unsigned i = 1; i < max; i++)
			a[i - 1] = a[i];
		a[max - 1] = (uint16_t)(v > 65535u ? 65535u : v);
	}
}

/* the middle of n values (0.1 s) */
uint16_t RC_Median(const uint16_t *a, uint8_t n)
{
	uint16_t b[NDUR];
	if (!n)
		return 0;
	for (unsigned i = 0; i < n && i < NDUR; i++)
		b[i] = a[i];
	for (unsigned i = 1; i < n; i++)
		for (unsigned j = i; j > 0 && b[j] < b[j - 1]; j--) {
			uint16_t t = b[j];
			b[j] = b[j - 1];
			b[j - 1] = t;
		}
	return n % 2u ? b[n / 2u] : (uint16_t)((b[n / 2u - 1u] + b[n / 2u] + 1u) / 2u);
}

static BK4819_Tone_t kind(uint16_t t)
{
	switch (TONE_Kind(t)) {
	case TONE_CTCSS: return BK4819_TONE_CTCSS;
	case TONE_DCS_N: return BK4819_TONE_DCS_N;
	case TONE_DCS_I: return BK4819_TONE_DCS_I;
	default:         return BK4819_TONE_OFF;
	}
}

static void ended(uint32_t end)
{
	uint32_t len = end - c->up_ms;
	push(c->dur, &c->ndur, NDUR, (len + 50u) / 100u);
	if (c->count < 0xFFFFu)
		c->count++;
	c->on_ms += len;
	if (c->tone && !c->none) {
		if (c->tail_seen && end > c->tone_off_ms + 100u)
			push(c->tail, &c->nt, NTAIL, (end - c->tone_off_ms + 50u) / 100u);
		else if (c->had_tone && len >= 1000u && c->steady < 0xFFFFu)
			c->steady++;                     /* the tone to the end: this tail can't be told from the talk */
	} else if (!c->tone && len >= 1500u && ++c->notone >= 3u)
		c->none = true;                      /* three long ones with no tone read: none on the output */
	c->up = false;
}

static void rc_tick(void)
{
	uint32_t now = SYSTEM_Ms();
	bool car;

	if (APP_Transmitting())
		return;
	car = WR_Carrier();
	if (!c->up) {
		c->up_n = car ? (uint8_t)(c->up_n + 1u) : 0;
		if (c->up_n >= UP_TICKS) {
			c->up = true;
			c->up_ms = now - (UP_TICKS - 1u) * WX_TICK_MS;
			c->down_n = c->miss_n = 0;
			c->tone_on = c->had_tone = c->tail_seen = false;
			TV_Reset(&c->vote);
		}
		return;
	}
	/* up */
	if (WR_Dbm() > c->peak)
		c->peak = (int8_t)(WR_Dbm() > 0 ? 0 : WR_Dbm());
	if (!car) {
		if (!c->down_n)
			c->gone_ms = now;
		if (++c->down_n >= DOWN_TICKS)
			ended(c->gone_ms);
		return;
	}
	c->down_n = 0;
	if (!c->tone && !c->none) {              /* reading the output's tone */
		uint16_t t = TV_Add(&c->vote, WR_CssTake(true));
		if (t) {
			c->tone = t;
			tune(t);                         /* its detector from now on (the carrier stays up across it) */
			c->tone_on = c->had_tone = true;
			c->grace_ms = now + 400u;        /* while the detector finds it */
		}
		return;
	}
	if (c->none)
		return;
	if (BK4819_CssHeard(kind(c->tone))) {
		c->tone_on = c->had_tone = true;
		c->miss_n = 0;
		c->tail_seen = false;                /* (the tone back: still talking) */
	} else if ((int32_t)(now - c->grace_ms) < 0) {
		c->miss_n = 0;
	} else if (c->tone_on && ++c->miss_n >= TONE_LOST) {
		c->tone_on = false;
		c->tail_seen = true;
		c->tone_off_ms = now - (TONE_LOST - 1u) * WX_TICK_MS;
	}
}

/* ------------------------------------------------------------------------------------------- the screen */
static void secs(char *b, uint32_t tenths)      /* "6.2 s", "48 s" */
{
	wx_dec(b, tenths / 10u, 0);
	if (tenths < 100u) {
		wx_cat(b, ".");
		wx_dec(b + wx_strlen(b), tenths % 10u, 0);
	}
	wx_cat(b, " s");
}

static void row(int i, const char *label, const char *val, uint16_t col)
{
	int y = 28 + i * 14;
	if (i)
		gfx_fill(9, y, 110, 1, C_HAIR);
	gfx_text(&F_BODY, 9, y + 11, label, C_DIM);
	gfx_text_r(&F_BODYB, 119, y + 11, val, col);
}

static void info_draw(void)
{
	gfx_text(&F_SMALLB, 4, 23, "What it can't hear", C_ORANGE);
	gfx_rrect(3, 27, 122, 90, 10, C_CARD);
	UQ_Lines(&F_SMALL, 9, 39, 110, 10, "The audio goes from the radio chip to the speaker, never to the processor. "
	         "So it can't tell the voice or Morse ID, a courtesy beep, who keyed up, or the input's frequency or "
	         "tone.", C_TEXT, 8);
	UI_Hint("MENU back");
}

static void rc_draw(void)
{
	char b[32], v[24];
	uint32_t now = SYSTEM_Ms(), el = now - c->t0, on = c->on_ms + (c->up ? now - c->up_ms : 0);

	if (c->info) {
		info_draw();
		return;
	}
	b[0] = gActive ? 'B' : 'A';
	b[1] = ' ';
	UQ_Freq7(b + 2, gSide[gActive].t.rx);
	gfx_text(&F_SMALLB, 4, 23, b, C_TEXT);
	wx_strcpy(b, c->up ? "On air " : "Listening ", sizeof b);
	wx_dec(b + wx_strlen(b), el / 60000u, 0);
	wx_cat(b, ":");
	wx_dec(b + wx_strlen(b), el / 1000u % 60u, 2);
	gfx_text_r(&F_SMALL, 124, 23, b, c->up ? C_GREEN : C_DIM);
	gfx_rrect(3, 27, 122, 73, 10, C_CARD);
	/* busy */
	wx_dec(v, el >= 1000u ? (on > el ? el : on) / (el / 100u) : 0u, 0);
	wx_cat(v, "%");
	row(0, "Busy", v, C_TEXT);
	UQ_Bar(40, 34, 44, 4, on, el ? el : 1u, C_ORANGE);
	/* the tone on the output */
	if (c->tone) {
		TONE_Format(v, c->tone);
		if (TONE_Kind(c->tone) == TONE_CTCSS)
			wx_cat(v, " Hz");
	} else
		wx_strcpy(v, c->none ? "None" : c->count || c->up ? "Reading" WX_ELL : "-", sizeof v);
	row(1, "Tone out", v, c->tone ? C_TEAL : C_DIM);
	/* the tail */
	if (c->nt) {
		secs(v, RC_Median(c->tail, c->nt));
		wx_cat(v, " (");
		wx_dec(v + wx_strlen(v), c->nt, 0);
		wx_cat(v, ")");
		row(2, "Tail", v, C_TEXT);
	} else if (c->ndur && (c->none || c->steady)) {
		uint16_t lo = 0xFFFF;                /* at most the shortest transmission */
		for (unsigned i = 0; i < c->ndur; i++)
			if (c->dur[i] < lo)
				lo = c->dur[i];
		wx_strcpy(v, "< ", sizeof v);
		secs(v + 2, lo);
		row(2, "Tail", v, C_DIM);
	} else
		row(2, "Tail", "-", C_DIM);
	/* transmissions: how many, the typical length, the longest */
	if (c->ndur) {
		uint16_t hi = 0;
		for (unsigned i = 0; i < c->ndur; i++)
			if (c->dur[i] > hi)
				hi = c->dur[i];
		wx_dec(v, c->count, 0);
		wx_cat(v, ", ~");
		secs(v + wx_strlen(v), RC_Median(c->dur, c->ndur));
		row(3, "Calls", v, C_TEXT);
		secs(v, hi);
		if (c->peak > -128) {
			wx_cat(v, "  ");
			UI_SUnits(v + wx_strlen(v), c->peak);
		}
		row(4, "Longest", v, C_TEXT);
	} else {
		row(3, "Calls", "0", C_DIM);
		row(4, "Longest", "-", C_DIM);
	}
	gfx_text_c(&F_SMALL, 64, 112, c->steady && !c->nt ? "The tone stays to the end" : "It hears no audio: MENU",
	           C_ORANGE);
	UI_Hint("MENU can't hear  0 again");
}

static void rc_key(uint8_t k, bool lng, bool rpt)
{
	(void)lng;
	if (rpt)
		return;
	if (c->info) {
		if (k == KEY_MENU || k == KEY_EXIT)
			c->info = false;
		return;
	}
	switch (k) {
	case KEY_MENU: c->info = true; break;
	case KEY_0:    reset(); break;
	case KEY_EXIT: UI_Back(); break;
	default: break;
	}
}

static void rc_open(void)
{
	c = UQ_Mem(SCR_RPTCHK, sizeof *c, 0);
	FM_Stop();                                /* (the FM watch would take the speaker and the squelch's moments) */
	reset();
}

static void rc_close(void) { c = 0; }

const UqApp UQ_RPTCHK = { SCR_RPTCHK, UQ_RADIO, 250, rc_open, rc_close, rc_draw, rc_key, rc_tick, 0, 0 };
