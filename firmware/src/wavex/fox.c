/* WaveX Mini / wavexradio.com: FOX, a fox-hunt meter. The receiver stays on the shown side's frequency (no scan, no
 * dual watch) and the signal's level is shown big, with its peak and whether it is getting stronger or weaker as you
 * turn and walk, and heard as a pitch that rises with it, or as clicks that come faster (a Geiger counter), through the
 * MCU's DAC (snd.c; never the radio chip's tone generator: nothing is sent). Close to the fox the receiver is swamped and
 * every direction reads the same: the attenuator (*) turns the receiver's gain down in steps (radio.c WR_Gain), so the
 * bar moves again; the number stays the signal's own level (the attenuation added back). The receiver's own audio
 * (the fox's tone or voice) plays as usual through the squelch. Receive only. Our own code. */
#include "wavex/apps3.h"
#include "wavex/snd.h"
#include "driver/keyboard.h"
#include "driver/system.h"

#define CARD_Y 31
#define LO_DBM (-125)                        /* the bar's ends, measured (dBm) */
#define HI_DBM (-35)
#define QUIET_DBM (-118)                     /* below this, no sound: the noise floor */

typedef struct {
	int16_t  lv8;                            /* the level as measured, dBm x 8, smoothed */
	int16_t  peak;                           /* its highest since MENU, dBm */
	int32_t  sum;                            /* this second's sum of levels (dBm), for the trend */
	int16_t  last_avg;                       /* the last second's mean, dBm */
	int8_t   trend;                          /* +1 stronger, -1 weaker, 0 steady, 2 not yet */
	uint8_t  n;                              /* levels in sum */
	uint8_t  secs;                           /* seconds so far (the trend needs two) */
	uint16_t snd_wait;                       /* ms to the next sound */
} Fox;

enum { SND_PITCH = 0, SND_CLICKS, SND_OFF, SND_MODES };
static const char *const SND_NAME[SND_MODES] = { "Pitch", "Clicks", "Silent" };
/* the attenuator's steps on radio.c's gain ladder (-1: the chip's own AGC) */
static const int8_t ATT[] = { -1, 4, 6, 9, 12, 15 };
#define ATT_N (sizeof ATT / sizeof ATT[0])

static uint8_t s_snd, s_att;                 /* kept while the radio is on (two bytes) */
static Fox    *s_f;

static int raw_dbm(void) { return (int)WR_RawRssi() / 2 - 160; }

static void fx_open(void)
{
	bool kept;
	s_f = A3_Mem(A3M_TOOL, &kept);
	s_f->lv8 = (int16_t)(raw_dbm() * 8);
	s_f->peak = -160;
	s_f->sum = 0;
	s_f->n = 0;
	s_f->trend = 2;
	s_f->secs = 0;
	s_f->snd_wait = 0;
	WR_Gain(ATT[s_att % ATT_N]);
	SND_Hold(SND_APP, s_snd != SND_OFF);     /* the DAC ready, so the first sound comes at once */
}

static void fx_close(void)
{
	WR_Gain(-1);                             /* the chip's AGC back */
	SND_Hold(SND_APP, false);
	A3_MemDone(A3M_TOOL);
}

/* the clicks' spacing, ms, every 10 dB up from the noise floor: faster as it gets stronger */
static uint16_t click_ms(int dbm)
{
	static const uint16_t MS[] = { 900, 600, 380, 240, 150, 95, 60, 40, 30 };
	int i = (dbm - QUIET_DBM) / 10;
	return MS[i < 0 ? 0 : i > 8 ? 8 : i];
}

static uint16_t pitch_hz(int dbm)            /* 300 Hz at the noise floor, up 25 Hz a dB, 2400 Hz at most */
{
	int hz = 300 + (dbm - QUIET_DBM) * 25;
	return (uint16_t)(hz < 300 ? 300 : hz > 2400 ? 2400 : hz);
}

static void fx_tick(void)                    /* every 10 ms */
{
	Fox *f = s_f;
	int raw = raw_dbm(), lv;

	f->lv8 = (int16_t)(f->lv8 + (raw * 8 - f->lv8) / 4);   /* quick, without the reading's jitter */
	lv = f->lv8 / 8;
	f->sum += WR_Dbm();
	if (++f->n >= 100u) {                    /* each second: stronger, weaker or steady, from the mean (2 dB) */
		int16_t avg = (int16_t)(f->sum / 100);
		if (f->secs)
			f->trend = (int8_t)(avg >= f->last_avg + 2 ? 1 : avg <= f->last_avg - 2 ? -1 : 0);
		else
			f->secs = 1;
		f->last_avg = avg;
		f->sum = 0;
		f->n = 0;
	}
	if (WR_Dbm() > f->peak)
		f->peak = (int16_t)WR_Dbm();
	if (f->snd_wait > WX_TICK_MS) {
		f->snd_wait = (uint16_t)(f->snd_wait - WX_TICK_MS);
		return;
	}
	f->snd_wait = 0;
	if (s_snd == SND_OFF || lv < QUIET_DBM)
		return;
	if (s_snd == SND_PITCH) {
		SND_Play(pitch_hz(lv), 70);
		f->snd_wait = 150;
	} else {
		SND_Play(2600, 4);
		f->snd_wait = click_ms(lv);
	}
}

static void bar(int x, int y, int w, int dbm, int peak)
{
	int n = (dbm - LO_DBM) * w / (HI_DBM - LO_DBM), p = (peak - LO_DBM) * w / (HI_DBM - LO_DBM);

	gfx_rrect(x, y, w, 10, 4, C_CARD2);
	if (n > 0) {
		gfx_clip(x, y, n > w ? w : n, 10);
		gfx_hgrad(x, y, w, 10, C_TEAL, C_ORANGE);
		gfx_clip_all();
	}
	if (p > 0 && p < w)
		gfx_fill(x + p - 1, y - 2, 2, 14, C_TEXT);
}

static void fx_draw(void)
{
	Fox *f = s_f;
	char b[24], s[8];
	int lv = f->lv8 / 8, dbm = WR_Dbm(), x;
	int8_t st = ATT[s_att % ATT_N];
	uint16_t col;

	UI_Title("Fox");
	gfx_rrect(3, CARD_Y, 122, 68, 12, C_CARD);
	/* the frequency hunted, and the attenuator */
	wx_freq(b, WR_TunedRx());
	b[7] = 0;                                /* "146.520" */
	x = gfx_text(&F_BODYB, 11, CARD_Y + 14, b, C_TEXT);
	gfx_text(&F_SMALL, x + 3, CARD_Y + 14, "MHz", C_DIM);
	if (st < 0)
		wx_strcpy(b, "ATT off", sizeof b);
	else {
		wx_strcpy(b, "ATT -", sizeof b);
		wx_dec(b + 5, WR_GainAtt(st), 0);
	}
	gfx_text_r(&F_SMALLB, 115, CARD_Y + 14, b, st < 0 ? C_DIM2 : C_ORANGE);
	/* the level: the signal's own (attenuation added back), and in S units */
	col = dbm >= -73 ? C_ORANGE : dbm >= QUIET_DBM ? C_TEXT : C_DIM;
	wx_dec(b + 1, (uint32_t)(dbm < 0 ? -dbm : dbm), 0);
	b[0] = dbm < 0 ? '-' : '+';
	x = gfx_text(&F_NUM, 9, CARD_Y + 41, b, col);
	x = gfx_text(&F_SMALL, x + 2, CARD_Y + 41, "dBm", C_DIM);
	UI_SUnits(s, dbm);
	/* S9+20 is wide: a smaller font then, so it never runs into the dBm */
	gfx_text_r(116 - gfx_text_w(&F_TITLE, s) >= x + 4 ? &F_TITLE : &F_BODYB, 116, CARD_Y + 40, s,
	           dbm >= -73 ? C_ORANGE : C_TEXT);
	/* the bar: what the receiver measures (under the attenuator), the peak's mark */
	bar(11, CARD_Y + 47, 106, lv, f->peak - (st < 0 ? 0 : WR_GainAtt(st)));
	/* stronger or weaker than a second ago; the peak */
	if (f->trend == 1)
		gfx_text(&F_SMALLB, 11, CARD_Y + 66, WX_UP " Stronger", C_GREEN);
	else if (f->trend == -1)
		gfx_text(&F_SMALLB, 11, CARD_Y + 66, WX_DOWN " Weaker", C_RED);
	else
		gfx_text(&F_SMALL, 11, CARD_Y + 66, f->trend ? "Listening" : "Steady", C_DIM);
	if (f->peak > -160) {
		wx_strcpy(b, "Peak ", sizeof b);
		wx_dec(b + 6, (uint32_t)(f->peak < 0 ? -f->peak : f->peak), 0);
		b[5] = f->peak < 0 ? '-' : '+';
		gfx_text_r(&F_SMALL, 115, CARD_Y + 66, b, C_DIM);
	}
	/* the sound */
	gfx_rrect(3, 103, 122, 15, 7, C_CARD2);
	gfx_icon(IC_SPEAKER, 9, 9, 106, s_snd == SND_OFF ? C_DIM3 : C_TEXT);
	gfx_text(&F_SMALLB, 22, 114, SND_NAME[s_snd], s_snd == SND_OFF ? C_DIM2 : C_TEXT);
	gfx_text_r(&F_SMALL, 119, 114, s_snd == SND_PITCH ? "higher: closer" : s_snd == SND_CLICKS ? "faster: closer" : "",
	           C_DIM2);
	UI_Hint("* attn  # sound  MENU peak");
}

static void fx_key(uint8_t k, bool lng, bool rpt)
{
	(void)rpt;
	switch (k) {
	case KEY_STAR:
		if (lng)
			s_att = 0;                       /* held: the attenuator off */
		else
			s_att = (uint8_t)((s_att + 1u) % ATT_N);
		WR_Gain(ATT[s_att]);
		s_f->peak = -160;
		break;
	case KEY_HASH:
		if (lng)
			break;
		s_snd = (uint8_t)((s_snd + 1u) % SND_MODES);
		SND_Hold(SND_APP, s_snd != SND_OFF);
		s_f->snd_wait = 0;
		break;
	case KEY_MENU:
		s_f->peak = (int16_t)WR_Dbm();      /* the peak from here */
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

const A3App A3_FOX = { SCR_FOX, A3_RADIO, 100, fx_open, fx_close, fx_draw, fx_key, fx_tick };
