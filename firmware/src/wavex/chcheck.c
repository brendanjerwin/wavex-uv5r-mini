/* WaveX Mini / wavexradio.com: CHANNEL CHECK. Listens round a set of channels (GMRS / FRS, MURS, ham simplex or the
 * radio's own) for the time chosen, measures how busy each one is and which CTCSS / DCS each transmission uses (the
 * chip's tone scan, as the Finder and Tone scan read it), then recommends the quietest channel the radio may transmit
 * on with a standard tone nobody used. MENU tunes the shown side's VFO there with that tone, # saves it as a channel
 * (the Finder's way: the first wholly blank slot), 0 checks again. Receive only. Our own code.
 *
 * How busy: each visit tunes the channel, lets it settle 50 ms and looks twice (10 ms apart); busy when both looks find
 * a carrier (the chip's squelch at the radio's squelch level). Busy % = busy looks / looks, an unbiased sample of the
 * channel at random times. A look that finds it busy after a quiet one is a new transmission: the receiver stays up to
 * 2.5 s to read its tone (heard meanwhile), then goes on round. */
#include "wavex/uniq.h"
#include "wavex/rptfind.h"
#include "driver/bk4819.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "radio/tones.h"
#include "store/channels.h"
#include "store/settings.h"

#define CK_MAX     40u
#define SETTLE_MS  50u
#define DWELL_MS   2500u
#define GONE_MS    300u

enum { CK_GMRS = 0, CK_MURS, CK_HAM, CK_MINE, CK_SETS };
enum { ST_SETUP = 0, ST_RUN, ST_DONE };
enum { PH_TUNE = 0, PH_SETTLE, PH_LOOK2, PH_DWELL };
enum { F_LAST = 1, F_TONED = 2, F_TX = 4, F_NARROW = 8 };

typedef struct {
	uint32_t f, tx;            /* 10 Hz (tx: the channel's own, for the radio's channels; else f) */
	uint16_t num;              /* GMRS 1-22, MURS 1-5, the radio's channel number (1-999), ham: 0 */
	uint16_t looks, busy;
	uint16_t tone[2];          /* tones heard here (radio/tones.h) */
	uint8_t  calls, notone;    /* transmissions; of them, no tone read */
	int8_t   peak;             /* dBm */
	uint8_t  flags;
	char     name[13];         /* the radio's channels */
} CkCh;

typedef struct {
	uint8_t  set, mins, state, phase, n, cur, sel, best;
	bool     first;            /* the first of the two looks found a carrier */
	uint16_t tone;             /* the recommended tone */
	uint32_t t0, t_end, t_ph, t_gone;
	ToneVote vote;
	CkCh     ch[CK_MAX];
} Ck;
static Ck *k;

static const uint8_t MINS[] = { 1, 2, 5, 10, 30 };
static const char *const SET_NAME[CK_SETS] = { "GMRS / FRS", "MURS", "Ham simplex", "My channels" };
/* the 38 standard CTCSS tones (EIA), FRS / GMRS "privacy codes" 1-38 in this order */
static const uint16_t EIA[38] = {
	670, 719, 744, 770, 797, 825, 854, 885, 915, 948, 974, 1000, 1035, 1072, 1109, 1148, 1188, 1230, 1273,
	1318, 1365, 1413, 1462, 1514, 1567, 1622, 1679, 1738, 1799, 1862, 1928, 2035, 2107, 2181, 2257, 2336, 2418, 2503,
};

/* ------------------------------------------------------------------------------------------- the sets */
static bool may_send(uint32_t f, uint32_t tx, bool narrow)
{
	WxTune t = { 0 };
	t.rx = f;
	t.tx = tx;
	t.narrow = narrow;
	t.power = 1;
	return tx && !WR_TxRefusal(&t);
}

static void add(uint32_t f, uint32_t tx, uint16_t num, bool narrow, const char *name)
{
	CkCh *c;
	if (k->n >= CK_MAX)
		return;
	c = &k->ch[k->n++];
	for (unsigned i = 0; i < sizeof *c; i++)
		((uint8_t *)c)[i] = 0;
	c->f = f;
	c->tx = tx;
	c->num = num;
	c->peak = -128;
	c->flags = (uint8_t)((narrow ? F_NARROW : 0) | (may_send(f, tx, narrow) ? F_TX : 0));
	if (name)
		wx_strcpy(c->name, name, sizeof c->name);
}

static void load_set(void)
{
	static const uint32_t MURS[5] = { 15182000u, 15188000u, 15194000u, 15457000u, 15460000u };
	static const uint32_t HAM[18] = {
		14641500u, 14643000u, 14644500u, 14646000u, 14647500u, 14649000u, 14650500u, 14653500u, 14655000u,
		14656500u, 14658000u, 14659500u, 44602500u, 44605000u, 44607500u, 44610000u, 44612500u, 44615000u,
	};
	k->n = 0;
	switch (k->set) {
	case CK_GMRS:
		for (uint16_t i = 1; i <= 22; i++) {
			uint32_t f = i <= 7 ? 46256250u + (i - 1u) * 2500u : i <= 14 ? 46756250u + (i - 8u) * 2500u
			           : 46255000u + (i - 15u) * 2500u;
			add(f, f, i, i >= 8 && i <= 14, 0);    /* 8-14: FRS only, narrow */
		}
		break;
	case CK_MURS:
		for (uint16_t i = 0; i < 5; i++)
			add(MURS[i], MURS[i], (uint16_t)(i + 1u), i < 3, 0);
		break;
	case CK_HAM:
		for (unsigned i = 0; i < 18; i++)
			add(HAM[i], HAM[i], 0, false, 0);
		break;
	default: {                                 /* the radio's channels: the first 40 */
		int n = CHANNEL_Next(CHANNEL_COUNT - 1, 1), first = n;
		Channel_t c;
		while (n >= 0 && k->n < CK_MAX) {
			if (CHANNEL_Load((uint16_t)n, &c))
				add(c.rx, c.tx, (uint16_t)(n + 1), c.narrow, c.name);
			n = CHANNEL_Next(n, 1);
			if (n == first)
				break;
		}
		break;
	}
	}
}

/* ------------------------------------------------------------------------------------------- the result (pure) */
static uint16_t permille(const CkCh *c) { return c->looks ? (uint16_t)((uint32_t)c->busy * 1000u / c->looks) : 1000u; }

static bool heard(const Ck *x, uint16_t tone)
{
	for (unsigned i = 0; i < x->n; i++)
		if (x->ch[i].tone[0] == tone || x->ch[i].tone[1] == tone)
			return true;
	return false;
}

/* the quietest channel that may transmit (if any may; else the quietest), then the fewest calls, the weakest, the
 * first; and a standard tone from 97.4 Hz up that nothing used, from a place in the list that depends on what was
 * heard (so radios checking the same place don't all pick the same tone) */
uint8_t CK_Best(const void *ck, uint16_t *tone)
{
	const Ck *x = ck;
	unsigned best = 0xFF;
	bool any_tx = false;
	uint32_t seed = 0;

	for (unsigned i = 0; i < x->n; i++)
		if ((x->ch[i].flags & F_TX) && x->ch[i].looks)
			any_tx = true;
	for (unsigned i = 0; i < x->n; i++) {
		const CkCh *c = &x->ch[i], *b;
		seed = seed * 31u + c->looks + c->busy * 7u;
		if (!c->looks || (any_tx && !(c->flags & F_TX)))
			continue;
		if (best == 0xFF) {
			best = i;
			continue;
		}
		b = &x->ch[best];
		if (permille(c) < permille(b) || (permille(c) == permille(b)
		    && (c->calls < b->calls || (c->calls == b->calls && c->peak < b->peak))))
			best = i;
	}
	*tone = 0;
	for (unsigned i = 0; i < 28u; i++) {
		uint16_t t = EIA[10u + (seed + i) % 28u];
		if (!heard(x, t)) {
			*tone = t;
			break;
		}
	}
	return (uint8_t)best;
}

static uint8_t code_of(uint16_t tone)
{
	for (uint8_t i = 0; i < 38u; i++)
		if (EIA[i] == tone)
			return (uint8_t)(i + 1u);
	return 0;
}

/* ------------------------------------------------------------------------------------------- the engine */
static void tune_cur(void)
{
	const CkCh *c = &k->ch[k->cur];
	WxTune t = { 0 };
	uint8_t sq = gStock.raw[SET_SQUELCH] > 9 ? 3 : gStock.raw[SET_SQUELCH];

	t.rx = c->f;
	t.narrow = (c->flags & F_NARROW) != 0;
	t.am = c->f >= 10800000u && c->f < 13600000u;
	t.squelch = sq ? sq : 1;
	WR_Mute(true);                            /* quiet while it goes round; a transmission it stays on is heard */
	WR_Tune(&t);
	k->phase = PH_SETTLE;
	k->t_ph = SYSTEM_Ms();
}

static void next(void)
{
	k->cur = (uint8_t)((k->cur + 1u) % k->n);
	k->phase = PH_TUNE;
}

static void finish(void)
{
	k->state = ST_DONE;
	k->best = CK_Best(k, &k->tone);
	k->sel = k->best != 0xFF ? k->best : 0;
	WR_Mute(false);
	APP_Retune();                             /* the side's own channel again, while the result is read */
}

static void tone_seen(CkCh *c, uint16_t t)
{
	if (c->tone[0] == t || c->tone[1] == t)
		return;
	if (!c->tone[0])
		c->tone[0] = t;
	else
		c->tone[1] = t;                       /* (a third replaces the second) */
}

static void ck_tick(void)
{
	uint32_t now = SYSTEM_Ms();
	CkCh *c;

	if (k->state != ST_RUN || !k->n)
		return;
	if (APP_Transmitting()) {                 /* (PTT doesn't send from here; TEXT could: leave the chip alone) */
		k->phase = PH_TUNE;
		return;
	}
	if ((int32_t)(now - k->t_end) >= 0 && k->phase != PH_DWELL) {
		finish();
		return;
	}
	c = &k->ch[k->cur];
	switch (k->phase) {
	case PH_TUNE:
		tune_cur();
		break;
	case PH_SETTLE:
		if (now - k->t_ph >= SETTLE_MS) {
			k->phase = PH_LOOK2;
			k->first = WR_Carrier();
		}
		break;
	case PH_LOOK2: {
		bool busy = k->first && WR_Carrier();
		int dbm = WR_Dbm();
		if (c->looks < 0xFFFFu) {
			c->looks++;
			c->busy = (uint16_t)(c->busy + busy);
		}
		if (!busy) {
			c->flags &= (uint8_t)~(F_LAST | F_TONED);
			next();
			break;
		}
		if (dbm > c->peak)
			c->peak = (int8_t)(dbm > 0 ? 0 : dbm);
		if (!(c->flags & F_LAST) && c->calls < 255u)
			c->calls++;
		c->flags |= F_LAST;
		if (c->flags & F_TONED) {             /* this transmission's tone is known already */
			next();
			break;
		}
		k->phase = PH_DWELL;
		k->t_ph = k->t_gone = now;
		TV_Reset(&k->vote);
		WR_Mute(false);
		WR_CssScan();
		break;
	}
	default: {                                /* the dwell: the tone of what is heard */
		uint16_t t;
		if (WR_Carrier())
			k->t_gone = now;
		t = TV_Add(&k->vote, WR_CssTake(WR_Carrier()));
		if (t) {
			tone_seen(c, t);
			c->flags |= F_TONED;
			next();
		} else if (now - k->t_gone >= GONE_MS || now - k->t_ph >= DWELL_MS) {
			if (now - k->t_ph >= DWELL_MS && c->notone < 255u) {   /* on all that time and no tone read */
				c->notone++;
				c->flags |= F_TONED;
			}
			next();
		}
		break;
	}
	}
}

static void start(void)
{
	load_set();
	if (!k->n) {
		UI_Note("No channels", C_ORANGE);
		return;
	}
	k->state = ST_RUN;
	k->cur = 0;
	k->phase = PH_TUNE;
	k->t0 = SYSTEM_Ms();
	k->t_end = k->t0 + MINS[k->mins] * 60000u;
}

/* ------------------------------------------------------------------------------------------- the screens */
static void label(char *b, const CkCh *c)       /* "GMRS 18", "MURS 2", "146.430", "012 HIKE" */
{
	switch (k->set) {
	case CK_GMRS: wx_strcpy(b, c->num >= 8 && c->num <= 14 ? "FRS " : "GMRS ", 8); wx_dec(b + wx_strlen(b), c->num, 0); break;
	case CK_MURS: wx_strcpy(b, "MURS ", 8); wx_dec(b + 5, c->num, 0); break;
	case CK_HAM:  UQ_Freq7(b, c->f); break;
	default:
		wx_dec(b, c->num, 3);
		if (c->name[0]) {
			wx_cat(b, " ");
			wx_cat(b, c->name);
		}
		break;
	}
}

static uint16_t busy_col(uint16_t pm)
{
	return pm <= 50u ? C_GREEN : pm <= 250u ? C_YELLOW : pm <= 500u ? C_ORANGE : C_RED;
}

/* the channels as columns, their height how busy (0-100 %), a dot over those where a tone was read */
static void chart(int top, int h, int mark)
{
	int n = k->n, w = 120 / n, x0;
	if (w > 12)
		w = 12;
	x0 = 64 - w * n / 2;
	gfx_rrect(2, top - 2, 124, h + 4, 6, C_CARD);
	for (int y = top; y < top + h; y += 3)
		gfx_fill(x0 - 1, y + (h % 3), 1, 1, C_HAIR);
	for (int i = 0; i < n; i++) {
		const CkCh *c = &k->ch[i];
		int x = x0 + i * w, bh = c->looks ? (int)permille(c) * (h - 4) / 1000 : 0;
		uint16_t col = c->looks ? busy_col(permille(c)) : C_DIM3;
		if (i == mark)
			gfx_rframe(x - 1, top - 1, w + 1, h + 2, 2, 1, C_TEXT);
		gfx_fill(x, top + h - 2 - bh, w > 2 ? w - 1 : w, bh + 2, c->looks ? col : C_HAIR);
		if (c->tone[0])
			gfx_fill(x + (w - 1) / 2 - (w > 3), top + 1, w > 3 ? 2 : 1, 2, C_TEAL);
	}
}

/* a channel's line: its name on the left, how busy and the tone heard on the right (the name cut to fit) */
static void detail(int y, const CkCh *c)
{
	char b[40], t[10];
	int x;
	if (c->looks) {
		wx_dec(b, (permille(c) + 5u) / 10u, 0);
		wx_cat(b, "%");
		if (c->tone[0]) {
			wx_cat(b, " ");
			wx_cat(b, TONE_Format(t, c->tone[0]));
			if (c->tone[1])
				wx_cat(b, "+");
		} else if (c->calls && c->notone)
			wx_cat(b, " no tone");
		x = gfx_text_r(&F_SMALL, 124, y, b, busy_col(permille(c)));
	} else
		x = gfx_text_r(&F_SMALL, 124, y, "not yet", C_DIM2);
	label(b, c);
	gfx_text_fit(&F_SMALLB, 4, y, x - 8, b, C_TEXT);
}

static void mmss(char *b, uint32_t s)
{
	wx_dec(b, s / 60u, 0);
	wx_cat(b, ":");
	wx_dec(b + wx_strlen(b), s % 60u, 2);
}

static void ck_draw(void)
{
	char b[32], f[12];

	if (k->state == ST_SETUP) {
		UI_Title("Channel check");
		gfx_rrect(3, 31, 122, 56, 10, C_CARD);
		gfx_text(&F_SMALL, 10, 43, "Listen round", C_DIM);
		gfx_text(&F_TITLE, 10, 60, SET_NAME[k->set], C_TEXT);
		wx_strcpy(b, "for ", sizeof b);
		wx_dec(b + 4, MINS[k->mins], 0);
		wx_cat(b, MINS[k->mins] == 1 ? " minute" : " minutes");
		gfx_text(&F_BODYB, 10, 76, b, C_TEAL);
		gfx_text_c(&F_SMALL, 64, 100, "Then the quietest one", C_DIM);
		gfx_text_c(&F_SMALL, 64, 110, "and a tone nobody used", C_DIM);
		UI_Hint(WX_UP WX_DOWN " set  * # time  MENU go");
		return;
	}
	/* the top line: the set, the time left or Done */
	UQ_Pill(3, 15, SET_NAME[k->set], k->state == ST_RUN ? C_BLUE : C_GREEN, C_TEXT);
	if (k->state == ST_RUN) {
		uint32_t left = (int32_t)(k->t_end - SYSTEM_Ms()) > 0 ? (k->t_end - SYSTEM_Ms() + 999u) / 1000u : 0;
		mmss(b, left);
		wx_cat(b, " left");
		gfx_text_r(&F_SMALL, 124, 23, b, C_DIM);
		UQ_Bar(3, 28, 122, 3, SYSTEM_Ms() - k->t0, k->t_end - k->t0, C_BLUE);
		chart(36, 54, k->cur);
		detail(103, &k->ch[k->cur]);
		gfx_text(&F_SMALL, 4, 114, k->phase == PH_DWELL ? "Hearing: reading its tone" : "Listening round",
		         k->phase == PH_DWELL ? C_GREEN : C_DIM2);
		UI_Hint("MENU or EXIT stop");
		return;
	}
	gfx_text_r(&F_SMALL, 124, 23, "Done", C_GREEN);
	if (k->best == 0xFF) {
		gfx_rrect(3, 28, 122, 34, 10, C_CARD);
		gfx_text_c(&F_ROW, 64, 44, "Nothing measured", C_TEXT);
		gfx_text_c(&F_SMALL, 64, 56, "0 checks again", C_DIM);
	} else {
		const CkCh *c = &k->ch[k->best];
		uint8_t code = code_of(k->tone);
		gfx_rrect(3, 28, 122, 36, 10, C_CARD);
		int x;
		wx_dec(b, (permille(c) + 5u) / 10u, 0);
		wx_cat(b, "% busy");
		x = gfx_text_r(&F_SMALLB, 120, 39, b, busy_col(permille(c)));
		label(b, c);
		wx_strcpy(f, "Use ", sizeof f);
		gfx_text(&F_SMALL, 9, 39, f, C_DIM);
		gfx_text_fit(gfx_text_w(&F_ROW, b) <= x - 13 - gfx_text_w(&F_SMALL, f) ? &F_ROW : &F_SMALLB,
		             9 + gfx_text_w(&F_SMALL, f), 40, x - 13 - gfx_text_w(&F_SMALL, f), b, C_TEXT);
		if (k->tone) {
			wx_strcpy(b, "Tone ", sizeof b);
			TONE_Format(b + 5, k->tone);
			if (code && k->set == CK_GMRS) {
				wx_cat(b, " (code ");
				wx_dec(b + wx_strlen(b), code, 0);
				wx_cat(b, ")");
			}
			gfx_text(&F_BODYB, 9, 51, b, C_TEAL);
			gfx_text(&F_SMALL, 9, 60, c->flags & F_TX ? "nobody used it" : "nobody used it: RX only here",
			         c->flags & F_TX ? C_DIM : C_ORANGE);
		}
	}
	chart(70, 28, k->sel);
	detail(110, &k->ch[k->sel]);
	UI_Hint(k->best == 0xFF ? "0 again   EXIT back" : "MENU tune  # save  0 again");
}

/* ------------------------------------------------------------------------------------------- keys */
static void save(void)
{
	const CkCh *c = &k->ch[k->sel];
	Channel_t ch;
	const char *why;
	uint16_t slot;
	char m[24];

	for (unsigned i = 0; i < sizeof ch; i++)
		((uint8_t *)&ch)[i] = 0;
	ch.rx = c->f;
	ch.tx = c->tx;
	ch.rx_tone = ch.tx_tone = k->tone;
	ch.low_power = true;
	ch.narrow = (c->flags & F_NARROW) != 0;
	ch.scan = true;
	label(m, c);
	wx_strcpy(ch.name, k->set == CK_MINE && c->name[0] ? c->name : m, sizeof ch.name);
	why = UQ_SaveChannel(&ch, &slot);
	if (why) {
		UI_Note(why, why[0] == 'S' ? C_RED : C_ORANGE);
		return;
	}
	wx_strcpy(m, "Saved to CH ", sizeof m);
	wx_dec(m + wx_strlen(m), slot + 1u, 3);
	UI_Note(m, C_GREEN);
}

/* the VFO there (one of the radio's repeater channels with its offset), with the tone; home (the result is kept) */
static void tune(void)
{
	const CkCh *c = &k->ch[k->sel];
	UQ_TuneVfo(c->f, c->tx, k->tone, (c->flags & F_NARROW) != 0);
}

static void ck_key(uint8_t key, bool lng, bool rpt)
{
	(void)lng;
	if (k->state == ST_SETUP) {
		switch (key) {
		case KEY_UP:   k->set = (uint8_t)((k->set + CK_SETS - 1u) % CK_SETS); break;
		case KEY_DOWN: k->set = (uint8_t)((k->set + 1u) % CK_SETS); break;
		case KEY_STAR: if (k->mins) k->mins--; break;
		case KEY_HASH: if (k->mins + 1u < sizeof MINS) k->mins++; break;
		case KEY_MENU: start(); break;
		case KEY_EXIT: UI_Back(); break;
		default: break;
		}
		return;
	}
	if (k->state == ST_RUN) {
		if (key == KEY_MENU || key == KEY_EXIT)
			finish();                         /* what was measured so far gives the result */
		return;
	}
	switch (key) {
	case KEY_UP:
		if (k->sel)
			k->sel--;
		break;
	case KEY_DOWN:
		if (k->sel + 1u < k->n)
			k->sel++;
		break;
	case KEY_MENU:
		if (k->best != 0xFF && !rpt)
			tune();
		break;
	case KEY_HASH:
		if (k->best != 0xFF && !rpt)
			save();
		break;
	case KEY_0:
		k->state = ST_SETUP;
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

static void ck_open(void)
{
	bool kept;
	k = UQ_Mem(SCR_CHCHECK, sizeof *k, &kept);
	if (!kept) {
		for (unsigned i = 0; i < sizeof *k; i++)
			((uint8_t *)k)[i] = 0;
		k->mins = 1;                          /* 2 minutes */
		k->best = 0xFF;
	}
	if (k->state == ST_RUN)
		k->state = ST_SETUP;                  /* (a check left half-way: start again) */
	FM_Stop();                                /* the FM watch would hear every channel */
}

static void ck_close(void)
{
	if (k->state == ST_RUN)
		k->state = ST_SETUP;
	UQ_MemDone(SCR_CHCHECK, sizeof *k);
	k = 0;
}

const UqApp UQ_CHCHECK = { SCR_CHCHECK, UQ_RADIO, 200, ck_open, ck_close, ck_draw, ck_key, ck_tick, 0, 0 };
