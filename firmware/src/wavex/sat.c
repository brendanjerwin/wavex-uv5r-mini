/* WaveX Mini / wavexradio.com: SAT, the FM satellites. A table of them (AMSAT's list of live FM satellites, December
 * 2026: downlink, uplink and its tone) and a pass page that follows one: the receiver on the downlink where it is
 * heard here, moved with the Doppler shift, the uplink set where the satellite hears it, and PTT talking on it from
 * this page (either PTT, on the shown side; the transmit gate decides as it does from home: Listen only sends
 * nothing, Ham + GMRS the ham bands, and these uplinks are all in them).
 *
 * The radio has no orbit data yet (passes worked out from the elements come later), so a pass is followed by hand or
 * by its clock: 1 at the rise (AOS) starts the clock, 2 when it is highest (TCA) sets its middle, 3 when it sets
 * (LOS); * # its length; up/down a step by hand (or the downlink trimmed while the clock runs). Between them, a
 * straight flyby at the distance that gives the pass its length (SAT_RangeRate; sat_host: within 1.4 kHz at
 * 437.8 MHz of a circular orbit when the times are right). With the RDS clock time known (wxtime.c, from an FM
 * station), the time shows and a rise can be typed ahead (4): the clock then starts itself.
 *
 * Nothing is saved: the pass page sets the shown side's tune only, and gives it back when it closes. Our own code. */
#include "wavex/uniq.h"
#include "wavex/satdop.h"
#include "wavex/wxtime.h"
#include "driver/keyboard.h"
#include "radio/tones.h"
#include "driver/system.h"

/* ------------------------------------------------------------------------------------------- the satellites */
typedef struct {
	char     name[10];
	uint32_t down, up;          /* 10 Hz; up 0: listen only */
	uint16_t tone, arm;         /* the uplink's CTCSS (tones.h: 0.1 Hz), a tone that arms it first (0: none) */
	uint16_t v;                 /* m/s: the range rate an overhead pass starts with (the orbit speed x Re / a) */
	uint16_t L;                 /* s: from the horizon to overhead on an overhead pass */
	const char *note;
} SatDef;

/* AMSAT, live FM satellites (updated 17 December 2026; CAS-3H is LilacSat-2); the orbits from the elements of early
 * December 2026 (ISS, SO-50, AO-123, AO-91, PO-101, CAS-3H: their mean motion), or near enough (IO-86 640 km, SO-131
 * 510 km, RS95S 520 km): v and L change the curve's shape a little, not where it goes */
static const SatDef SATS[] = {
	{ "ISS",       43780000u, 14599000u,  670,   0, 7180, 315, "Cross-band repeater" },
	{ "ISS voice", 14580000u,         0,    0,   0, 7180, 315, "The crew, SSTV" },
	{ "SO-50",     43679500u, 14585000u,  670, 744, 6873, 395, "74.4 Hz arms it (key 7)" },
	{ "AO-123",    43540000u, 14585000u,  670,   0, 7126, 330, "FM repeater" },
	{ "AO-91",     14596000u, 43525000u,    0,   0, 7020, 357, "Only in sunlight" },
	{ "PO-101",    14590000u, 43750000u, 1413,   0, 6954, 374, "Scheduled" },
	{ "IO-86",     43588000u, 14588000u,  885,   0, 6852, 400, "Near equator" },
	{ "CAS-3H",    43720000u, 14435000u,    0,   0, 7215, 306, "No set times" },
	{ "SO-131",    43688800u, 14592500u,    0,   0, 7047, 350, "Not on Wednesdays" },
	{ "RS95S",     43695000u, 14592000u,  670,   0, 7032, 354, "Testing" },
};
#define NSATS ((uint8_t)(sizeof SATS / sizeof SATS[0]))

/* ------------------------------------------------------------------------------------------- the state */
enum { P_LIST = 0, P_FOLLOW, P_HELP, P_AOS };
#define LEN_MIN   120u
#define LEN_STEP  30u
#define TRIM_10HZ 50                           /* a trim step: 0.5 kHz */

typedef struct {
	uint8_t  page, sel, top, sat, side, nd;
	int8_t   step;              /* by hand: +4 the rise .. 0 overhead .. -4 the set */
	int8_t   trim;              /* the downlink, while the clock runs: 0.5 kHz steps */
	bool     timed, sched, arm, was_tx, applied;
	uint16_t len;               /* the pass's length, s */
	uint32_t aos_ms;            /* SYSTEM_Ms at the rise (timed, or typed ahead) */
	uint32_t tx_ms;
	int32_t  rr;                /* the range rate set, m/s */
	uint32_t rx, tx;            /* what is set (10 Hz) */
	char     dig[5];
	WxTune   own, set;          /* the side's own tune, and the one set here */
} Sat;
static Sat *m;

static const SatDef *cur(void) { return &SATS[m->sat < NSATS ? m->sat : 0]; }

static uint32_t elapsed10(void) { return (SYSTEM_Ms() - m->aos_ms) / 100u; }

static uint16_t len_max(void) { return (uint16_t)(cur()->L * 2u + 120u); }

/* the range rate now: the clock's, the rise's while it is awaited, or the step's */
static int32_t rr_now(void)
{
	const SatDef *s = cur();
	if (m->timed)
		return SAT_RangeRate(s->v, s->L, m->len * 10u, (int32_t)elapsed10());
	if (m->sched)
		return SAT_RangeRate(s->v, s->L, m->len * 10u, 0);
	return (int32_t)s->v * m->step / 4;
}

/* the side's tune to the satellite's, shifted; the receiver moved only when it is far enough out (0.5 kHz with the
 * squelch shut, 1.5 kHz while something is heard: each retune cuts the audio a moment) or force */
static void follow(bool force)
{
	const SatDef *s = cur();
	WxTune *t = &gSide[m->side].t;
	int32_t rr = rr_now();
	uint32_t rx = SAT_Heard(s->down, rr) + (uint32_t)((int32_t)m->trim * TRIM_10HZ);
	uint32_t d = rx > m->rx ? rx - m->rx : m->rx - rx;

	if (APP_Transmitting())
		return;                                /* sending: nothing moves until it ends */
	m->rr = rr;
	m->tx = s->up ? SAT_ToSend(s->up, rr) : 0;
	t->tx = m->tx;
	t->tx_tone = m->arm && s->arm ? s->arm : s->tone;
	if (force || !m->applied || d >= (WR_Open() ? 150u : 50u)) {
		m->rx = rx;
		t->rx = rx;
		t->rx_tone = 0;
		t->narrow = false;                     /* the satellites' 5 kHz deviation, and room for what is left */
		t->am = false;
		m->applied = true;
		APP_Retune();
	}
	m->set = *t;
}

static void start_follow(void)
{
	m->side = gActive;
	m->own = gSide[m->side].t;
	m->applied = false;
	m->was_tx = false;
	follow(true);
}

/* the side's own tune back, unless something else has set it since */
static void stop_follow(void)
{
	WxTune *t = &gSide[m->side].t;
	const uint8_t *a = (const uint8_t *)t, *b = (const uint8_t *)&m->set;
	bool same = true;

	if (!m->applied)
		return;
	for (unsigned i = 0; i < sizeof *t; i++)
		if (a[i] != b[i])
			same = false;
	if (same)
		*t = m->own;
	m->applied = false;
	APP_Retune();
}

/* ------------------------------------------------------------------------------------------- the clock */
static void sat_tick(void)
{
	bool tx = APP_Transmitting();

	if (!m || m->page == P_LIST || !m->applied)
		return;
	if (tx && !m->was_tx)
		m->tx_ms = SYSTEM_Ms();
	if (!tx && m->was_tx && m->arm && SYSTEM_Ms() - m->tx_ms >= 1500u) {
		char b[24], t[8];
		m->arm = false;                        /* armed (2 s with 74.4 Hz): the access tone from now on */
		wx_strcpy(b, "Armed: ", sizeof b);
		wx_cat(b, TONE_Format(t, cur()->tone));
		UI_Note(wx_cat(b, " Hz now"), C_GREEN);
	}
	m->was_tx = tx;
	if (tx)
		return;
	if (m->sched && (int32_t)(SYSTEM_Ms() - m->aos_ms) >= 0) {
		m->sched = false;
		m->timed = true;                       /* the typed rise: the clock starts itself */
	}
	if (m->timed && elapsed10() > m->len * 10u + 1200u) {
		m->timed = false;                      /* two minutes after the set: held there, by hand */
		m->step = -4;
		m->trim = 0;
	}
	follow(false);
}

/* ------------------------------------------------------------------------------------------- the screens */
static char *f4(char *b, uint32_t f10)          /* "436.8050" */
{
	uint32_t r = f10 % 100000u / 10u;
	wx_dec(b, f10 / 100000u, 0);
	wx_cat(b, ".");
	wx_dec(b + wx_strlen(b), r, 4);
	return b;
}

static char *khz(char *b, int32_t d10)          /* "+10.0 kHz" (10 Hz in) */
{
	uint32_t a = (uint32_t)(d10 < 0 ? -d10 : d10);
	b[0] = d10 < 0 ? '-' : '+';
	b[1] = 0;
	wx_dec(b + 1, (a + 5u) / 100u, 0);
	wx_cat(b, ".");
	wx_dec(b + wx_strlen(b), (a + 5u) % 100u / 10u, 0);
	wx_cat(b, " kHz");
	return b;
}

static char *mss(char *b, uint32_t s)            /* "3:07" */
{
	wx_dec(b, s / 60u, 0);
	wx_cat(b, ":");
	wx_dec(b + wx_strlen(b), s % 60u, 2);
	return b;
}

static char *tone_txt(char *b, uint16_t t)       /* "67.0 Hz", "No tone" */
{
	if (!t) {
		wx_strcpy(b, "No tone", 8);
		return b;
	}
	TONE_Format(b, t);
	wx_cat(b, " Hz");
	return b;
}

static void list_draw(void)
{
	char b[24], c[12];
	const SatDef *s;

	UI_Title("Satellites");
	if (m->sel < m->top)
		m->top = m->sel;
	if (m->sel >= m->top + 4u)
		m->top = (uint8_t)(m->sel - 3u);
	gfx_rrect(3, 31, 122, 4 * 13 + 2, 8, C_CARD);
	for (int r = 0; r < 4; r++) {
		uint8_t i = (uint8_t)(m->top + r);
		int y = 32 + r * 13;
		if (i >= NSATS)
			break;
		s = &SATS[i];
		if (i == m->sel)
			gfx_rrect(4, y, 120, 13, 6, C_SEL);
		else if (r)
			gfx_fill(9, y, 110, 1, C_HAIR);
		gfx_text(&F_SMALLB, 8, y + 10, s->name, C_TEXT);
		gfx_text_r(&F_SMALL, 119, y + 10, UQ_Freq7(b, s->down), C_TEAL);
	}
	/* the chosen one: its uplink and tone, and its note */
	s = &SATS[m->sel];
	if (s->up) {
		wx_strcpy(b, "Up ", sizeof b);
		UQ_Freq7(b + 3, s->up);
		gfx_text(&F_SMALLB, 4, 97, b, C_ORANGE);
		gfx_text_r(&F_SMALL, 124, 97, tone_txt(c, s->tone), C_DIM);
	} else
		gfx_text(&F_SMALLB, 4, 97, "Listen only", C_DIM);
	gfx_text(&F_SMALL, 4, 108, s->note, C_DIM2);
	UI_Hint("MENU follow   EXIT back");
}

static void help_draw(void)
{
	gfx_text(&F_SMALLB, 4, 23, "Following a pass", C_TEAL);
	gfx_rrect(3, 27, 122, 90, 10, C_CARD);
	UQ_Lines(&F_SMALL, 8, 38, 112, 10, "1 as it rises: the shift follows the pass (its length: * #). 2 when it is "
	         "highest, 3 as it sets; up/down a step. PTT talks on the uplink. 4: the rise time (FM clock).", C_TEXT, 8);
	UI_Hint("MENU back");
}

static void aos_draw(void)
{
	char b[12], now[10];

	UI_Title("Rise at");
	gfx_rrect(3, 31, 122, 56, 10, C_CARD);
	for (int i = 0; i < 4; i++) {
		b[0] = i < m->nd ? m->dig[i] : '_';
		b[1] = 0;
		gfx_text_c(&F_TITLE, 34 + i * 16 + (i >= 2 ? 10 : 0), 60, b, i < m->nd ? C_TEXT : C_DIM3);
	}
	gfx_text_c(&F_TITLE, 64, 59, ":", C_DIM);
	gfx_text_c(&F_SMALL, 64, 78, "24 h, the radio's time", C_DIM);
	wx_strcpy(b, "Now ", sizeof b);
	gfx_text_c(&F_SMALL, 64, 104, wx_cat(b, WXT_Format(now)), C_TEAL);
	UI_Hint("MENU set  * delete  EXIT");
}

static void follow_draw(void)
{
	const SatDef *s = cur();
	char b[24], c[12];
	bool tx = APP_Transmitting();
	int px;
	uint32_t e = m->timed ? elapsed10() / 10u : 0;

	/* the name; what it is doing */
	gfx_text(&F_BODYB, 4, 24, s->name, C_TEXT);
	if (tx)
		UQ_Pill(124 - gfx_text_w(&F_SMALLB, "TX") - 8, 15, "TX", C_RED, C_TEXT);
	else if (m->arm && s->arm)
		UQ_Pill(124 - gfx_text_w(&F_SMALLB, "ARM 74.4") - 8, 15, "ARM 74.4", C_ORANGE, C_TEXT);
	else if (!s->up)
		UQ_Pill(124 - gfx_text_w(&F_SMALLB, "LISTEN") - 8, 15, "LISTEN", C_DIM3, C_TEXT);
	/* the downlink as heard here, the uplink to send */
	gfx_rrect(3, 28, 122, 50, 10, C_CARD);
	gfx_text(&F_TINY, 9, 37, "RX", C_DIM2);
	if (m->trim) {
		khz(c, m->trim * TRIM_10HZ);
		c[wx_strlen(c) - 4] = 0;               /* "+0.5": the downlink trimmed by ear */
		gfx_text(&F_SMALL, 24, 37, c, C_YELLOW);
	}
	gfx_text_r(&F_SMALL, 119, 37, khz(b, (int32_t)m->rx - (int32_t)s->down), C_DIM);
	gfx_text(&F_TITLE, 9, 53, f4(b, m->rx), tx ? C_DIM : C_TEAL);
	gfx_fill(9, 58, 110, 1, C_HAIR);
	if (s->up) {
		if (tx)
			gfx_rrect(5, 60, 118, 16, 7, gfx_mix(C_RED, C_CARD, 10, 16));
		gfx_text(&F_TINY, 9, 71, "TX", tx ? C_TEXT : C_DIM2);
		gfx_text(&F_BODYB, 22, 72, f4(b, m->tx), tx ? C_TEXT : C_ORANGE);
		gfx_text_r(&F_SMALL, 119, 72, tone_txt(c, m->arm && s->arm ? s->arm : s->tone), C_DIM);
	} else
		gfx_text(&F_SMALL, 9, 72, "Listen only", C_DIM);
	/* the pass: rise, overhead, set, and where it is on it */
	gfx_fill(12, 87, 105, 2, C_DIM3);
	for (int i = 0; i < 3; i++)
		gfx_fill(12 + i * 52, 84, 1, 8, C_DIM2);
	gfx_text(&F_TINY, 6, 99, "AOS", C_DIM2);
	gfx_text_c(&F_TINY, 64, 99, "TCA", C_DIM2);
	gfx_text_r(&F_TINY, 123, 99, "LOS", C_DIM2);
	if (m->timed)
		px = 12 + (int)((e > m->len ? m->len : e) * 104u / m->len);
	else if (m->sched)
		px = 12;
	else
		px = 64 - m->step * 13;
	if (m->sched) {
		gfx_disc16(px * 16 + 8, 88 * 16, 5 * 16, C_TEAL);
		gfx_disc16(px * 16 + 8, 88 * 16, 3 * 16, C_BG);
	} else
		gfx_disc16(px * 16 + 8, 88 * 16, 5 * 16, m->timed ? C_TEAL : C_TEXT);
	/* the clock: the pass's, the rise to come, or the length set; the time of day */
	if (m->timed) {
		mss(b, e);
		wx_cat(b, " of ");
		mss(b + wx_strlen(b), m->len);
		gfx_text(&F_SMALLB, 4, 113, b, C_TEXT);
	} else if (m->sched) {
		int32_t w = (int32_t)(m->aos_ms - SYSTEM_Ms()) / 1000;
		wx_strcpy(b, "Rises in ", sizeof b);
		mss(b + wx_strlen(b), (uint32_t)(w < 0 ? 0 : w));
		gfx_text(&F_SMALLB, 4, 113, b, C_TEAL);
	} else {
		wx_strcpy(b, "Pass ", sizeof b);
		mss(b + wx_strlen(b), m->len);
		gfx_text(&F_SMALL, 4, 113, b, C_DIM);
	}
	if (WXT_TimeValid())
		gfx_text_r(&F_SMALL, 124, 113, WXT_Format(c), C_TEAL);
	UI_Hint("1 AOS  2 TCA  3 LOS  " WX_UP WX_DOWN);
}

static void sat_draw(void)
{
	switch (m->page) {
	case P_FOLLOW: follow_draw(); break;
	case P_HELP:   help_draw(); break;
	case P_AOS:    aos_draw(); break;
	default:       list_draw(); break;
	}
}

/* ------------------------------------------------------------------------------------------- the keys */
static void aos_set(void)
{
	uint32_t hh, mm, at, now;
	int32_t w;

	if (m->nd < 4u || !WXT_TimeValid())
		return;
	hh = (uint32_t)(m->dig[0] - '0') * 10u + (uint32_t)(m->dig[1] - '0');
	mm = (uint32_t)(m->dig[2] - '0') * 10u + (uint32_t)(m->dig[3] - '0');
	if (hh > 23u || mm > 59u) {
		UI_Note("Not a time", C_ORANGE);
		return;
	}
	at = hh * 3600u + mm * 60u;
	now = WXT_Seconds();
	w = (int32_t)at - (int32_t)now;
	if (w < -(int32_t)m->len)
		w += 86400;                            /* gone today: tomorrow's */
	m->aos_ms = SYSTEM_Ms() + (uint32_t)(w * 1000);
	if (w <= 0) {
		m->timed = true;                       /* already up: the clock from its rise */
		m->sched = false;
	} else {
		m->sched = true;
		m->timed = false;
	}
	m->trim = 0;
	m->page = P_FOLLOW;
	follow(true);
}

static void follow_key(uint8_t k, bool rpt)
{
	const SatDef *s = cur();
	uint32_t now = SYSTEM_Ms();

	switch (k) {
	case KEY_UP:
	case KEY_DOWN:
		if (m->timed || m->sched) {
			int t = m->trim + (k == KEY_UP ? 1 : -1);
			if (t >= -6 && t <= 6)
				m->trim = (int8_t)t;           /* +-3 kHz on the downlink, by ear */
		} else {
			int st = m->step + (k == KEY_UP ? 1 : -1);
			if (st >= -4 && st <= 4)
				m->step = (int8_t)st;
		}
		break;
	case KEY_1:                                    /* the rise: the clock starts */
		if (rpt)
			break;
		m->timed = true;
		m->sched = false;
		m->aos_ms = now;
		m->trim = 0;
		break;
	case KEY_2:                                    /* highest now: the middle of the pass */
		if (rpt)
			break;
		if (m->timed) {
			uint32_t e = elapsed10() / 10u;
			if (e >= 60u && e * 2u <= len_max())
				m->len = (uint16_t)(e * 2u);
			else
				m->aos_ms = now - (uint32_t)m->len * 500u;
		} else {
			m->timed = true;
			m->sched = false;
			m->aos_ms = now - (uint32_t)m->len * 500u;
		}
		m->trim = 0;
		break;
	case KEY_3:                                    /* set: held at the set's shift */
		m->timed = m->sched = false;
		m->step = -4;
		m->trim = 0;
		break;
	case KEY_0:                                    /* the satellite's own frequencies */
		m->timed = m->sched = false;
		m->step = 0;
		m->trim = 0;
		break;
	case KEY_STAR:
		if (m->len >= LEN_MIN + LEN_STEP)
			m->len = (uint16_t)(m->len - LEN_STEP);
		break;
	case KEY_HASH:
		if (m->len + LEN_STEP <= len_max())
			m->len = (uint16_t)(m->len + LEN_STEP);
		break;
	case KEY_4:
		if (rpt)
			break;
		if (!WXT_TimeValid()) {
			UI_Note("No clock: FM + RDS", C_ORANGE);
			break;
		}
		m->nd = 0;
		m->page = P_AOS;
		break;
	case KEY_7:
		if (!rpt && s->arm)
			m->arm = !m->arm;
		break;
	case KEY_MENU:
		if (!rpt)
			m->page = P_HELP;
		break;
	case KEY_EXIT:
		stop_follow();
		m->timed = m->sched = false;
		m->page = P_LIST;
		return;
	default:
		return;
	}
	follow(true);
}

static void sat_key(uint8_t k, bool lng, bool rpt)
{
	int dgt;

	(void)lng;
	switch (m->page) {
	case P_HELP:
		if (k == KEY_MENU || k == KEY_EXIT || k == KEY_STAR)
			m->page = P_FOLLOW;
		return;
	case P_AOS:
		dgt = UQ_Digit(k);
		if (dgt >= 0 && m->nd < 4u && !rpt)
			m->dig[m->nd++] = (char)('0' + dgt);
		else if (k == KEY_STAR && m->nd)
			m->nd--;
		else if (k == KEY_MENU || k == KEY_HASH)
			aos_set();
		else if (k == KEY_EXIT)
			m->page = P_FOLLOW;
		return;
	case P_FOLLOW:
		follow_key(k, rpt);
		return;
	default:
		break;
	}
	switch (k) {
	case KEY_UP:
		m->sel = m->sel ? (uint8_t)(m->sel - 1u) : (uint8_t)(NSATS - 1u);
		break;
	case KEY_DOWN:
		m->sel = (uint8_t)((m->sel + 1u) % NSATS);
		break;
	case KEY_MENU:
		if (rpt)
			break;
		m->sat = m->sel;
		m->step = 4;                           /* ready for the rise */
		m->trim = 0;
		m->arm = SATS[m->sat].arm != 0;        /* SO-50: the arming tone first */
		m->timed = m->sched = false;
		m->len = (uint16_t)((SATS[m->sat].L * 17u / 10u + 15u) / 30u * 30u);   /* a good pass: 85 % of an overhead one */
		m->page = P_FOLLOW;
		start_follow();
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

/* PTT talks from the pass page (app.c, through UQ_Ptt): only on a satellite with an uplink, once set */
static bool sat_ptt(void) { return m && m->page != P_LIST && m->applied && cur()->up; }

static void sat_open(void)
{
	bool kept;

	m = UQ_Mem(SCR_SAT, sizeof *m, &kept);
	if (!kept) {
		for (unsigned i = 0; i < sizeof *m; i++)
			((uint8_t *)m)[i] = 0;
		m->len = 540;
	}
	FM_Stop();                                     /* the speaker: the downlink's */
	m->applied = false;
	if (m->page != P_LIST) {
		m->page = P_FOLLOW;                        /* back where it was: the clock ran on */
		start_follow();
	}
}

static void sat_close(void)
{
	stop_follow();
	UQ_MemDone(SCR_SAT, sizeof *m);
	m = 0;
}

const UqApp UQ_SAT = { SCR_SAT, UQ_RADIO, 250, sat_open, sat_close, sat_draw, sat_key, sat_tick, 0, sat_ptt };
