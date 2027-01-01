/* WaveX Mini / wavexradio.com: CLOCK: a stopwatch (with laps) and a countdown timer that can repeat, with a "10-minute
 * ID" preset that beeps when a ham station's identification is due (47 CFR 97.119: at least every ten minutes). The
 * radio has no clock crystal of its own: they count on the radio's millisecond clock while it is on (clockw.c,
 * host-tested), nothing is kept over a power-off. Both go on counting while another screen is shown; when the timer
 * reaches 0 it beeps through the DAC (snd.c; never the radio chip, nothing is sent) wherever you are, and says so in
 * the island. Our own code. */
#include "wavex/apps3.h"
#include "wavex/clockw.h"
#include "wavex/snd.h"
#include "driver/keyboard.h"
#include "driver/system.h"

#define LIST_X 3
#define LIST_Y 31

static ClockW   s_ck;                        /* not in the scratch block: it counts while other apps run */
static bool     s_ck_ok, s_timer_page, s_typing;
static uint8_t  s_beeps;                     /* the alarm's beeps still to come */
static uint32_t s_beep_t, s_ring_t;
static bool     s_ring_due;                  /* reached 0 while sending: it rings when the sending ends */
static bool     s_ring_id;                   /* the timer that rang was the ID reminder (kept for a ring held back) */

static const struct { uint16_t s; bool repeat, id; const char *name; } PRESET[] = {
	{ 60, false, false, "1 min" },    { 300, false, false, "5 min" }, { CLK_ID_S, true, true, "10-min ID" },
	{ 900, false, false, "15 min" },  { 1800, false, false, "30 min" }, { 3600, false, false, "1 hour" },
};
#define N_PRESET (sizeof PRESET / sizeof PRESET[0])
static uint8_t s_preset = 0xFF;

static ClockW *ck(void)
{
	if (!s_ck_ok) {
		CLK_Init(&s_ck);
		s_ck_ok = true;
	}
	return &s_ck;
}

/* the alarm: three times three beeps (the ID reminder: two beeps), a note in the island, the light on. 0.2.2 (testers):
 * a beep that can't play now (the FM radio has the speaker) waits for up to a minute; it was lost */
static void ring(void)
{
	s_beeps = s_ring_id ? 2u : 9u;
	s_ring_t = SYSTEM_Ms();
	s_beep_t = s_ring_t - 1000u;
	APP_Beep();                              /* (the light) */
	UI_Note(s_ring_id ? "Time to ID" : "Timer done", C_ORANGE);
}

/* every 10 ms whatever is shown (apps3.c APPS3_Background) */
void CLOCK_Background(void)
{
	uint32_t now = SYSTEM_Ms();

	if (!s_ck_ok)
		return;
	if (CLK_CdTick(&s_ck, now)) {
		s_ring_id = s_ck.cd_id;
		if (APP_Transmitting())
			s_ring_due = true;               /* not over the transmission: right after it */
		else
			ring();
	}
	if (s_ring_due && !APP_Transmitting()) {
		s_ring_due = false;
		ring();
	}
	if (s_beeps && now - s_beep_t >= (s_beeps == 6u || s_beeps == 3u ? 700u : 300u) && !APP_Transmitting()) {
		s_beep_t = now;
		if (SND_Play(s_ring_id ? 1400 : 1000, 150))
			s_beeps--;
		else if (now - s_ring_t >= 60000u)
			s_beeps = 0;
	}
}

static void ck_open(void)
{
	ck();
	s_typing = false;
}

static void seg(int y)                       /* Stopwatch | Timer, as the Flashlight's modes */
{
	static const char *const N[2] = { "Stopwatch", "Timer" };
	gfx_rrect(4, y, 120, 16, 7, C_CARD2);
	for (int i = 0; i < 2; i++) {
		int x = 4 + i * 60;
		bool on = (i == 1) == s_timer_page;
		if (on)
			gfx_rrect(x + 1, y + 1, 58, 14, 6, C_SEL);
		gfx_text_c(on ? &F_SMALLB : &F_SMALL, x + 30, y + 11, N[i], on ? C_TEXT : C_DIM);
	}
}

static void big_time(int y, const char *t, uint16_t col)
{
	int w = gfx_text_w(&F_NUM, t);
	gfx_text(&F_NUM, 64 - w / 2, y, t, col);
}

static void ck_draw(void)
{
	ClockW *c = ck();
	uint32_t now = SYSTEM_Ms();
	char b[20], t[20];

	UI_Title(s_timer_page ? "Timer" : "Stopwatch");
	gfx_rrect(LIST_X, LIST_Y, 122, 66, 12, C_CARD);
	if (!s_timer_page) {
		CLK_Fmt(t, CLK_SwMs(c, now), true);
		big_time(LIST_Y + 27, t, c->sw_run ? C_TEXT : C_DIM);
		for (unsigned i = 0; i < CLK_LAPS && i < c->laps; i++) {
			int y = LIST_Y + 41 + (int)i * 10;
			wx_strcpy(b, "Lap ", sizeof b);
			wx_dec(b + 4, c->laps - i, 0);
			gfx_text(&F_SMALL, LIST_X + 10, y, b, i ? C_DIM2 : C_DIM);
			gfx_text_r(&F_SMALLB, LIST_X + 112, y, CLK_Fmt(t, c->lap[i], true), i ? C_DIM2 : C_TEXT);
		}
		if (!c->laps)
			gfx_text_c(&F_SMALL, 64, LIST_Y + 51, c->sw_run ? "* lap" : c->sw_acc ? "Stopped" : "MENU starts it", C_DIM2);
		seg(LIST_Y + 70);
		UI_Hint(c->sw_run ? "MENU stop   * lap" : c->sw_acc ? "MENU go on   * reset" : "MENU start   " WX_UP WX_DOWN " Timer");
		return;
	}
	{
		uint32_t left = CLK_CdLeftMs(c, now), all = (uint32_t)c->cd_set * 1000u;
		bool done = !left && !c->cd_run;
		CLK_Fmt(t, s_typing ? (uint32_t)c->cd_set * 1000u : left + 999u, false);   /* 9:59.2 left shows 10:00 */
		big_time(LIST_Y + 27, t, s_typing ? C_BLUE : done ? C_ORANGE : c->cd_run ? C_TEXT : C_DIM);
		/* how much is left, as a bar */
		gfx_rrect(LIST_X + 10, LIST_Y + 33, 102, 4, 2, C_DIM3);
		if (all && left)
			gfx_rrect(LIST_X + 10, LIST_Y + 33, (int)(left * 102u / all) < 4 ? 4 : (int)(left * 102u / all), 4, 2,
			          c->cd_id ? C_ORANGE : C_BLUE);
		if (c->cd_id)
			wx_strcpy(b, "10-min ID", sizeof b);
		else if (s_preset < N_PRESET && !s_typing)
			wx_strcpy(b, PRESET[s_preset].name, sizeof b);
		else
			wx_strcpy(b, s_typing ? "Typing the time" : "Timer", sizeof b);
		gfx_text(&F_SMALLB, LIST_X + 10, LIST_Y + 50, b, c->cd_id ? C_ORANGE : C_TEXT);
		gfx_text_r(&F_SMALL, LIST_X + 112, LIST_Y + 50, c->cd_repeat ? "Repeats" : "Once", c->cd_repeat ? C_GREEN : C_DIM2);
		if (c->rings && c->cd_repeat) {
			wx_strcpy(b, "Rang ", sizeof b);
			wx_dec(b + 5, c->rings, 0);
			wx_cat(b, c->rings == 1u ? " time" : " times");
			gfx_text(&F_SMALL, LIST_X + 10, LIST_Y + 61, b, C_DIM2);
		} else
			gfx_text(&F_SMALL, LIST_X + 10, LIST_Y + 61, "# presets   * hold: repeat", C_DIM2);
		seg(LIST_Y + 70);
		UI_Hint(c->cd_run ? "MENU pause   * reset" : done ? "MENU again   0-9 set" : "MENU start   0-9 set");
	}
}

static void ck_key(uint8_t k, bool lng, bool rpt)
{
	ClockW *c = ck();
	uint32_t now = SYSTEM_Ms();
	int d = A3_Digit(k);

	(void)rpt;
	s_beeps = 0;                             /* any key ends the alarm */
	if (k == KEY_UP || k == KEY_DOWN) {
		s_timer_page = !s_timer_page;
		s_typing = false;
		return;
	}
	if (k == KEY_EXIT) {
		if (s_typing)
			s_typing = false;
		else
			UI_Back();                       /* both go on counting */
		return;
	}
	if (!s_timer_page) {
		if (k == KEY_MENU)
			CLK_SwStartStop(c, now);
		else if (k == KEY_STAR && !lng)
			CLK_SwLapReset(c, now);
		return;
	}
	if (d >= 0 && !c->cd_run) {              /* typed in from the right: 1 0 0 is 1:00, 1 0 0 0 is 10:00 */
		uint16_t s = s_typing ? c->cd_set : 0u;
		CLK_CdSet(c, CLK_Typed(s, (uint8_t)d), c->cd_repeat && !c->cd_id, false);
		s_typing = true;
		s_preset = 0xFF;
		return;
	}
	s_typing = false;
	switch (k) {
	case KEY_MENU:
		CLK_CdStartStop(c, now);
		break;
	case KEY_HASH:
		if (lng || c->cd_run)
			break;
		s_preset = (uint8_t)(s_preset < N_PRESET - 1u ? s_preset + 1u : 0u);   /* none yet (0xFF): the first */
		CLK_CdSet(c, PRESET[s_preset].s, PRESET[s_preset].repeat, PRESET[s_preset].id);
		break;
	case KEY_STAR:
		if (lng)
			c->cd_repeat = !c->cd_repeat;
		else
			CLK_CdReset(c);
		break;
	default:
		break;
	}
}

const A3App A3_CLOCK = { SCR_CLOCK, 0, 50, ck_open, 0, ck_draw, ck_key, 0 };
