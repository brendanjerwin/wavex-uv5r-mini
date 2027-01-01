/* WaveX Mini / wavexradio.com: DIRECTION, a direction finder by body shielding. The radio is held flat against the
 * chest: the body shades the signal from behind, so the level is highest facing the transmitter. A guided turn takes
 * the level all the way round, and a polar plot points to the strongest way, relative to where the turn started.
 * Our own code. Receive only: the shown side's frequency, heard as usual.
 *   Turn (the default): a 3 s count-in, then one steady turn to the right in 20 s; the level is averaged into 16
 *     sectors by time, while a hand on the screen shows where to face now.
 *   8 steps (#): face each of 8 ways (45 degrees apart) and press MENU: a second's average each.
 * The result: the strongest sector, refined with its two neighbours (a parabola through the three levels in dB), as
 * degrees right of the start and a clock hour; how many dB the turn spans; the weakest way (the back of the body
 * towards the transmitter: the bearing is opposite it). */
#include "wavex/uniq.h"
#include "driver/keyboard.h"
#include "driver/system.h"

#define BINS      16u
#define STEPS     8u
#define SPIN_MS   20000u
#define COUNT_MS  3000u
#define READ_MS   1000u

enum { M_TURN = 0, M_STEPS };
enum { ST_INTRO = 0, ST_COUNT, ST_TURN, ST_STEP, ST_RESULT };

typedef struct {
	uint8_t  mode, state, n, step;
	bool     reading;
	uint32_t t0;
	uint32_t sum[BINS];        /* RSSI raw, (dBm + 160) x 2 */
	uint16_t cnt[BINS];
	uint16_t lvl[BINS];        /* the averages */
	uint16_t live;             /* smoothed now, x 8 */
	uint16_t bearing, weak;    /* degrees right of the start; 0xFFFF none */
	uint8_t  spread;           /* dB x 2 */
} Df;
static Df *d;

/* ------------------------------------------------------------------------------------------- the bearing (pure) */
/* the strongest of n sectors (n levels, sector 0 facing the start, clockwise), refined with its neighbours: degrees
 * 0-359; *weak the weakest sector's middle; *spread max - min */
uint16_t DF_Bearing(const uint16_t *lvl, uint8_t n, uint16_t *weak, uint16_t *spread)
{
	unsigned hi = 0, lo = 0;
	int32_t l, c, r, den, frac = 0;            /* frac: the peak's offset from its sector's middle, 1/256 sector */

	for (unsigned i = 1; i < n; i++) {
		if (lvl[i] > lvl[hi])
			hi = i;
		if (lvl[i] < lvl[lo])
			lo = i;
	}
	l = lvl[(hi + n - 1u) % n];
	c = lvl[hi];
	r = lvl[(hi + 1u) % n];
	den = l - 2 * c + r;                       /* <= 0 at a peak */
	if (den < 0)
		frac = (l - r) * 128 / den;            /* 256 x (l - r) / (2 den): -128 .. 128 */
	if (frac > 128)
		frac = 128;
	if (frac < -128)
		frac = -128;
	*weak = (uint16_t)(lo * 360u / n);
	*spread = (uint16_t)(lvl[hi] - lvl[lo]);
	return (uint16_t)(((int32_t)hi * 360 * 256 / n + frac * 360 / n + 360 * 256) / 256 % 360);
}

/* sin of a (degrees) x 1024 */
static int sin1k(int a)
{
	static const uint16_t Q[19] = { 0, 89, 178, 265, 350, 433, 512, 587, 658, 724, 784, 839, 887, 928, 962, 989, 1008, 1020, 1024 };
	int s = 1, i, f;
	a %= 360;
	if (a < 0)
		a += 360;
	if (a >= 180) {
		a -= 180;
		s = -1;
	}
	if (a > 90)
		a = 180 - a;
	i = a / 5;
	f = a % 5;
	return s * (Q[i] + (i < 18 ? (Q[i + 1] - Q[i]) * f / 5 : 0));
}

/* ------------------------------------------------------------------------------------------- the readings */
static void clear(void)
{
	for (unsigned i = 0; i < BINS; i++) {
		d->sum[i] = 0;
		d->cnt[i] = 0;
		d->lvl[i] = 0;
	}
	d->n = d->mode == M_TURN ? BINS : STEPS;
	d->step = 0;
	d->reading = false;
	d->bearing = d->weak = 0xFFFFu;
}

/* a sector's middle, degrees right of the start: a turn's sector is the average over its span, so half a sector on
 * from where it began; a step is read facing its way */
static unsigned mid(unsigned i) { return d->mode == M_TURN ? (i * 2u + 1u) * 180u / d->n : i * 360u / d->n; }

static void result(void)
{
	uint16_t sp;
	for (unsigned i = 0; i < d->n; i++)
		d->lvl[i] = d->cnt[i] ? (uint16_t)(d->sum[i] / d->cnt[i]) : 0;
	d->bearing = (uint16_t)((DF_Bearing(d->lvl, d->n, &d->weak, &sp) + mid(0)) % 360u);
	d->weak = (uint16_t)((d->weak + mid(0)) % 360u);
	d->spread = (uint8_t)(sp > 255u ? 255u : sp);
	d->state = ST_RESULT;
}

static void df_tick(void)
{
	uint32_t now = SYSTEM_Ms();
	uint16_t raw;

	if (APP_Transmitting())
		return;
	raw = WR_Rssi();
	d->live = d->live ? (uint16_t)(d->live - d->live / 8u + raw) : (uint16_t)(raw * 8u);
	switch (d->state) {
	case ST_COUNT:
		if (now - d->t0 >= COUNT_MS) {
			d->state = ST_TURN;
			d->t0 = now;
		}
		break;
	case ST_TURN: {
		uint32_t t = now - d->t0;
		if (t >= SPIN_MS) {
			result();
			break;
		}
		d->sum[t * BINS / SPIN_MS] += raw;
		d->cnt[t * BINS / SPIN_MS]++;
		break;
	}
	case ST_STEP:
		if (!d->reading)
			break;
		d->sum[d->step] += raw;
		d->cnt[d->step]++;
		if (now - d->t0 >= READ_MS) {
			d->reading = false;
			if (++d->step >= STEPS)
				result();
		}
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------------------------------- the screens */
#define CX 64
#define CY 69
#define R  36

static void pt(int deg, int r, int *x, int *y)      /* in 1/16 px: deg clockwise from up */
{
	*x = CX * 16 + 8 + r * 16 * sin1k(deg) / 1024;
	*y = CY * 16 + 8 - r * 16 * sin1k(deg + 90) / 1024;
}

static void rose(void)
{
	gfx_arc16(CX * 16 + 8, CY * 16 + 8, R * 16, 16, 0, 1023, C_HAIR);
	gfx_arc16(CX * 16 + 8, CY * 16 + 8, R * 8, 16, 0, 1023, C_CARD2);
	for (int a = 0; a < 360; a += 45) {
		int x0, y0, x1, y1;
		pt(a, 6, &x0, &y0);
		pt(a, R - 2, &x1, &y1);
		gfx_line16(x0, y0, x1, y1, 12, a ? C_CARD2 : C_DIM3);
	}
	gfx_text_c(&F_TINY, CX, CY - R - 2, "start", C_DIM);
}

static void plot(void)
{
	int lo = 0xFFFF, hi = 0;
	int px = 0, py = 0;

	for (unsigned i = 0; i < d->n; i++) {
		if (d->lvl[i] < lo)
			lo = d->lvl[i];
		if (d->lvl[i] > hi)
			hi = d->lvl[i];
	}
	for (unsigned i = 0; i <= d->n; i++) {
		unsigned k = i % d->n;
		int r = 9 + (hi > lo ? (d->lvl[k] - lo) * (R - 11) / (hi - lo) : (R - 11) / 2), x, y;
		pt((int)mid(k), r, &x, &y);
		if (i)
			gfx_line16(px, py, x, y, 22, C_TEAL);
		px = x;
		py = y;
	}
	for (unsigned i = 0; i < d->n; i++) {
		int r = 9 + (hi > lo ? (d->lvl[i] - lo) * (R - 11) / (hi - lo) : (R - 11) / 2), x, y;
		pt((int)mid(i), r, &x, &y);
		gfx_disc16(x, y, 26, C_MINT);
	}
}

static void arrow(int deg, uint16_t c)
{
	int x0, y0, x1, y1, xl, yl, xr, yr;
	pt(deg, 4, &x0, &y0);
	pt(deg, R - 3, &x1, &y1);
	pt(deg - 12, R - 12, &xl, &yl);
	pt(deg + 12, R - 12, &xr, &yr);
	gfx_line16(x0, y0, x1, y1, 40, c);
	gfx_line16(xl, yl, x1, y1, 40, c);
	gfx_line16(xr, yr, x1, y1, 40, c);
	gfx_disc16(CX * 16 + 8, CY * 16 + 8, 48, c);
}

static void header(void)
{
	char b[20];
	int dbm = (int)(d->live / 8u) / 2 - 160;
	b[0] = gActive ? 'B' : 'A';
	b[1] = ' ';
	UQ_Freq7(b + 2, gSide[gActive].t.rx);
	gfx_text(&F_SMALLB, 4, 23, b, C_TEXT);
	UI_SUnits(b, dbm);
	gfx_text_r(&F_SMALLB, 124, 23, b, WR_Open() ? C_GREEN : C_DIM);
}

static void intro_draw(void)
{
	UI_Title("Direction");
	gfx_rrect(3, 31, 122, 76, 10, C_CARD);
	gfx_text(&F_BODYB, 9, 44, "Hold the radio flat", C_TEXT);
	gfx_text(&F_BODYB, 9, 55, "on your chest", C_TEXT);
	UQ_Lines(&F_SMALL, 9, 68, 108, 10, "Your body shades it from behind: it reads highest facing it", C_DIM, 3);
	gfx_text(&F_SMALL, 9, 100, d->mode == M_TURN ? "One turn right, 20 s" : "8 ways, MENU at each", C_TEAL);
	gfx_text_c(&F_SMALL, 64, 116, d->mode == M_TURN ? "# 8 steps instead" : "# one turn instead", C_DIM2);
	UI_Hint("MENU start   EXIT back");
}

static void turn_draw(void)
{
	uint32_t now = SYSTEM_Ms();
	char b[24];

	header();
	rose();
	if (d->state == ST_COUNT) {
		wx_dec(b, (COUNT_MS - (now - d->t0) + 999u) / 1000u, 0);
		gfx_text_c(&F_NUM, CX, CY + 8, b, C_TEXT);
		gfx_text_c(&F_SMALL, 64, 116, "Face the start, get ready", C_DIM);
		UI_Hint("EXIT stop");
		return;
	}
	/* the sectors done so far, and the hand: where to face now */
	{
		uint32_t t = now - d->t0;
		unsigned done = t * BINS / SPIN_MS;
		for (unsigned i = 0; i < done && i < BINS; i++) {
			int x, y;
			pt((int)(i * 360u / BINS + 11u), R - 6, &x, &y);
			gfx_disc16(x, y, 40, C_TEAL);
		}
		arrow((int)(t * 360u / SPIN_MS), C_BLUE);
		wx_dec(b, (SPIN_MS - t + 999u) / 1000u, 0);
		wx_cat(b, " s: keep turning");
		gfx_text_c(&F_SMALL, 64, 116, b, C_TEXT);
	}
	UI_Hint("Turn right with the hand");
}

static const char *const WAY[8] = { "Face the start", "45 right", "90 right", "135 right", "Face the back", "135 left",
                                    "90 left", "45 left" };

static void step_draw(void)
{
	header();
	rose();
	for (unsigned i = 0; i < d->step; i++) {
		int x, y;
		pt((int)(i * 45u), R - 6, &x, &y);
		gfx_disc16(x, y, 44, C_TEAL);
	}
	arrow((int)(d->step * 45u), d->reading ? C_GREEN : C_BLUE);
	gfx_text_c(&F_SMALL, 64, 116, d->reading ? "Reading, hold still" : WAY[d->step], d->reading ? C_GREEN : C_TEXT);
	UI_Hint(d->reading ? "" : "MENU read   EXIT stop");
}

static void result_draw(void)
{
	char b[32];
	int spread = d->spread / 2, hour;

	header();
	rose();
	plot();
	if (spread >= 3) {
		arrow(d->bearing, C_ORANGE);
		hour = (d->bearing + 15) / 30 % 12;
		if (!hour)
			hour = 12;
		if (d->bearing < 8 || d->bearing > 352)
			wx_strcpy(b, "Ahead, ", sizeof b);
		else {
			wx_dec(b, d->bearing <= 180 ? d->bearing : 360u - d->bearing, 0);
			wx_cat(b, d->bearing <= 180 ? " right, " : " left, ");
		}
		wx_dec(b + wx_strlen(b), (uint32_t)hour, 0);
		wx_cat(b, " o'clock");
		gfx_text_c(&F_SMALLB, 64, 116, b, C_ORANGE);
	} else
		gfx_text_c(&F_SMALL, 64, 116, "No clear way: try in the open", C_ORANGE);
	wx_dec(b, (uint32_t)spread, 0);
	wx_cat(b, " dB");
	gfx_text_r(&F_SMALL, 124, 34, b, C_DIM);
	{
		unsigned top = 0;
		for (unsigned i = 0; i < d->n; i++)
			if (d->lvl[i] > top)
				top = d->lvl[i];
		if ((int)top / 2 - 160 > -45)            /* near S9+30 the reading flattens: the peak blurs */
			gfx_text(&F_SMALL, 4, 34, "Too strong", C_RED);
	}
	UI_Hint("MENU again  # mode  EXIT");
}

static void df_draw(void)
{
	switch (d->state) {
	case ST_INTRO:  intro_draw(); break;
	case ST_STEP:   step_draw(); break;
	case ST_RESULT: result_draw(); break;
	default:        turn_draw(); break;
	}
}

static void go(void)
{
	clear();
	d->t0 = SYSTEM_Ms();
	d->state = d->mode == M_TURN ? ST_COUNT : ST_STEP;
}

static void df_key(uint8_t k, bool lng, bool rpt)
{
	(void)lng;
	if (rpt)
		return;
	switch (k) {
	case KEY_MENU:
		if (d->state == ST_STEP) {
			if (!d->reading) {
				d->reading = true;
				d->t0 = SYSTEM_Ms();
			}
		} else if (d->state == ST_INTRO || d->state == ST_RESULT)
			go();
		break;
	case KEY_HASH:
		if (d->state == ST_INTRO || d->state == ST_RESULT) {
			d->mode ^= 1u;
			d->state = ST_INTRO;
		}
		break;
	case KEY_EXIT:
		if (d->state == ST_INTRO || d->state == ST_RESULT)
			UI_Back();
		else
			d->state = ST_INTRO;
		break;
	default:
		break;
	}
}

static void df_open(void)
{
	d = UQ_Mem(SCR_DFIND, sizeof *d, 0);
	for (unsigned i = 0; i < sizeof *d; i++)
		((uint8_t *)d)[i] = 0;
	d->state = ST_INTRO;
	WR_Tune(&gSide[gActive].t);                 /* the shown side, whatever dual watch was doing */
}

static void df_close(void) { d = 0; }

const UqApp UQ_DFIND = { SCR_DFIND, UQ_RADIO, 200, df_open, df_close, df_draw, df_key, df_tick, 0, 0 };
