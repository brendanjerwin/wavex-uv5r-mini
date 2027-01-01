/* WaveX Mini / wavexradio.com: CAN'T TALK? Hold the other radio next to this one and press its PTT: its frequency and
 * tone are read as COUNTER does (counter.c FCD_*), compared with what the shown side is set to (matchl.c), and one press
 * of MENU makes this side match. Our own code. Receive only: nothing here transmits. On a stored channel whose
 * frequency and shift are right and only the tone isn't, MENU puts the tones into the channel, as Settings > CTCSS does
 * (0.2.2, a tester: with a saved channel their tone was "ignored": only the VFO got it), and # into the VFO, the channel
 * kept; anything else goes to the VFO, a channel's frequency is never changed. */
#include "wavex/apps3.h"
#include "wavex/ext.h"
#include "wavex/matchl.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "radio/tones.h"

typedef struct {
	FCount   c;
	MatchUs  us;
	MatchRes r;
	char     name[14];                /* what it is compared with: "CH 012", "VFO A" */
} Match;
static Match *s_m;

static void m_open(void)
{
	const WxSide *d = &gSide[gActive];
	bool kept;

	FM_Stop();
	s_m = (Match *)A3_Mem(A3M_TOOL, &kept);
	/* as it is set, not as Reverse or Talkaround make it: those are taken off first, they are a reason of their own */
	if (gWxReverse || gWxTalkaround) {
		gWxReverse = gWxTalkaround = false;
		APP_SideChanged(0);
		APP_SideChanged(1);
		UI_Note("Reverse, Talkaround off", C_ORANGE);
	}
	s_m->us.rx = d->t.rx;
	s_m->us.tx = d->t.tx;
	s_m->us.rx_tone = d->t.rx_tone;
	s_m->us.tx_tone = d->t.tx_tone;
	if (d->mode == MODE_CH) {
		wx_strcpy(s_m->name, "CH ", sizeof s_m->name);
		wx_dec(s_m->name + 3, d->ch + 1u, 3);
	} else
		wx_strcpy(s_m->name, gActive ? "VFO B" : "VFO A", sizeof s_m->name);
	FCD_Start(&s_m->c);
}

static void m_close(void) { FCD_Stop(); }

static void m_tick(void)
{
	if (FCD_Tick(&s_m->c)) {
		MT_Compare(&s_m->us, s_m->c.f, s_m->c.tone, &s_m->r);
		UI_Draw(true);
	}
}

static void freq(char *b, uint32_t f)            /* 146.520, 462.5625 */
{
	int n;
	wx_freq(b, f);
	n = wx_strlen(b);
	b[b[n - 2] == '0' && b[n - 1] == '0' ? n - 2 : b[n - 1] == '0' ? n - 1 : n] = 0;
}

static void tone(char *b, uint16_t t)
{
	if (t)
		TONE_Format(b, t);
	else
		wx_strcpy(b, "none", 6);
}

static void row(int y, const char *label, const char *us, const char *them, bool ok)
{
	uint16_t c = ok ? C_TEXT : C_ORANGE;
	gfx_text(label[0] == 'M' ? &F_TINY : &F_SMALL, 6, y, label, C_DIM);
	gfx_text_r(&F_SMALLB, 65, y, us, c);
	gfx_text_r(&F_SMALLB, 113, y, them, c);
	if (ok)
		gfx_icon(IC_CHECK, 9, 115, y - 8, C_GREEN);
	else {                                       /* a cross */
		gfx_line16(117 * 16, (y - 6) * 16, 122 * 16, (y - 1) * 16, 24, C_RED);
		gfx_line16(122 * 16, (y - 6) * 16, 117 * 16, (y - 1) * 16, 24, C_RED);
	}
}

static bool all_same(const MatchRes *r) { return r->verdict == MV_SAME || r->verdict == MV_SAME_RPT; }

/* only the tones differ, and this side is on a channel */
static bool ch_tones(void)
{
	const MatchRes *r = &s_m->r;
	return gSide[gActive].mode == MODE_CH && !r->tone_ok && r->shift_ok && r->freq <= MF_INPUT && r->freq != MF_OUTPUT;
}

static void m_draw(void)
{
	const FCount *c = &s_m->c;
	const MatchRes *r = &s_m->r;
	char a[16], b[16];

	UI_Title("Can't talk?");
	gfx_rrect(3, 31, 122, 86, 12, C_CARD);
	if (c->state != FC_DONE) {
		gfx_tile(IC_MATCH, 9, 37, 22, 18, c->state == FC_TONE ? C_GREEN : C_BLUE);
		gfx_text(&F_BODYB, 37, 47, c->state == FC_TONE ? "Got it: reading" : "Two radios that", C_TEXT);
		gfx_text(&F_BODYB, 37, 58, c->state == FC_TONE ? "its tone" : "won't talk?", C_TEXT);
		if (c->state == FC_TONE) {
			freq(a, c->f);
			gfx_text(&F_NUM, 9, 86, a, C_GREEN);
			gfx_text(&F_SMALL, 9, 100, "Keep its PTT pressed", C_ORANGE);
		} else {
			/* 0.2.0's sheet, 3.1: "Not sure what this is or how to use it": what it is for, then the steps */
			gfx_text(&F_SMALLB, 9, 74, "1  Put them side by side", C_TEXT);
			gfx_text(&F_SMALLB, 9, 86, "2  Hold the other's PTT", C_ORANGE);
			gfx_text(&F_SMALLB, 9, 98, "3  See what's different", C_TEXT);
		}
		for (int i = 0; i < (int)FC_HITS; i++)       /* the readings that agree so far */
			gfx_disc16((12 + i * 8) * 16, 109 * 16, 40, c->state == FC_TONE || i < c->hits ? C_GREEN : C_DIM3);
		gfx_text_r(&F_SMALL, 119, 112, s_m->name, C_DIM2);
		UI_Hint("Receive only   EXIT back");
		return;
	}
	gfx_text_r(&F_SMALL, 65, 41, s_m->name, C_DIM);
	gfx_text_r(&F_SMALL, 113, 41, "They", C_DIM);
	/* the frequency each sends on; through a repeater that is the input for both */
	freq(a, s_m->us.tx && r->freq != MF_OUTPUT && r->freq != MF_SAME ? s_m->us.tx : s_m->us.rx);
	freq(b, c->f);
	row(52, "MHz", a, b, r->freq <= MF_OUTPUT);
	tone(a, r->our_tone);
	tone(b, c->tone);
	row(63, "Tone", a, b, r->tone_ok);
	{
		uint32_t t = s_m->us.tx ? s_m->us.tx : s_m->us.rx, o = t > s_m->us.rx ? t - s_m->us.rx : s_m->us.rx - t;
		if (o) {
			a[0] = t > s_m->us.rx ? '+' : '-';
			wx_dec(a + 1, o / 100000u, 0);
			{
				int n = wx_strlen(a);
				a[n] = '.';
				wx_dec(a + n + 1, o % 100000u / 1000u, 2);
			}
		} else
			wx_strcpy(a, "none", sizeof a);
	}
	row(74, "Shift", a, r->freq == MF_INPUT || r->freq == MF_OFFSET ? "input" : r->freq == MF_OUTPUT ? "output" : "-", r->shift_ok);
	gfx_fill(9, 79, 110, 1, C_HAIR);
	{
		const char *v = MT_Verdict(r->verdict), *w = MT_Why(r->verdict);
		gfx_text_c(gfx_text_w(&F_BODYB, v) <= 114 ? &F_BODYB : &F_SMALLB, 64, 91, v, all_same(r) ? C_GREEN : C_ORANGE);
		gfx_text_c(&F_SMALL, 64, 102, w, C_TEXT);
		gfx_text_c(&F_SMALL, 64, 113, "Width isn't read: try both", C_DIM2);
	}
	UI_Hint(all_same(r) ? "MENU doctor   0 again" : ch_tones() ? "MENU fix channel  # VFO" : "MENU fix it   0 again");
}

static void m_key(uint8_t k, bool lng, bool rpt)
{
	const MatchRes *r = &s_m->r;
	WxSide *d = &gSide[gActive];

	(void)lng;
	(void)rpt;
	if (k == KEY_EXIT)
		UI_Back();
	else if (k == KEY_0)
		FCD_Start(&s_m->c);
	else if (k == KEY_MENU || (k == KEY_HASH && s_m->c.state == FC_DONE && ch_tones())) {
		if (s_m->c.state != FC_DONE)
			UI_Note(s_m->c.state == FC_TONE ? "Reading its tone" : "Nothing heard yet", C_ORANGE);
		else if (all_same(r))
			UI_Open(SCR_DOCTOR);
		else if (k == KEY_MENU && ch_tones()) {
			APP_SetTones(gActive, r->fix_rx_tone, r->fix_tx_tone);
			UI_Go(SCR_MAIN);
			UI_Note("Channel's tone fixed", C_GREEN);
		} else {
			bool was_ch = d->mode == MODE_CH;
			if (was_ch) {                            /* the channel's values into the VFO; the channel stays as it is */
				d->power = d->t.power;
				d->narrow = d->t.narrow;
			}
			d->mode = MODE_VFO;
			d->rxo_f = 0;
			d->rxo_am = false;
			d->freq = r->fix_rx;
			d->shift = r->fix_shift;
			if (r->fix_shift)
				d->offset = r->fix_ofs;
			d->rx_tone = r->fix_rx_tone;
			d->tx_tone = r->fix_tx_tone;
			APP_SideChanged(gActive);
			UI_Go(SCR_MAIN);
			UI_Note(was_ch ? "VFO set, channel kept" : "Matched: try it now", C_GREEN);
		}
	}
}

const ExtApp X_MATCH = { SCR_MATCH, true, m_open, m_close, m_draw, m_tick, m_key, 150 };
