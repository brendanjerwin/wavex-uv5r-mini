/* WaveX Mini / wavexradio.com: COUNTER: key up a radio close by and its frequency is read with the radio chip's
 * frequency counter (as stock's "frequency search" and Open UV-5R Mini's FREQ COPY do), then its CTCSS / DCS with the
 * chip's tone scan (as TONE SCAN). MENU copies it to the shown side's VFO; # saves it as a channel, the way the Finder
 * saves a repeater (the first wholly blank slot, nothing else touched); 0 looks again. Receive only: nothing here
 * transmits. Our own code; the decisions are in fcount.c (host-tested).
 *
 * The counter (BK4819 REG_32 bit 0 on, a reading every 0.2 s, REG_0D bit 15 clear when one is ready, the frequency in
 * 10 Hz in REG_0D bits 0-10 and REG_0E) is the UV-K5 community's reading of the chip, as Open UV-5R Mini uses it. It
 * counts through the receive front end, so the VHF and the UHF front ends are tried in turn until three readings agree
 * within 1 kHz. A radio a metre or two away is enough; farther, it may find nothing. */
#include "wavex/apps3.h"
#include "wavex/fcount.h"
#include "driver/bk4819.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "radio/tones.h"

#define LIST_X 3
#define LIST_Y 31
#define REG_FSCAN   0x32u
#define FSCAN_ON    0x0245u            /* the counter on, a reading every 0.2 s */
#define FSCAN_OFF   0x0244u

static FCount  *s_c;
static uint16_t s_tunes;
static bool     s_counting;

/* ---- the chip's part, shared with CAN'T TALK? (match.c; one of the two is open at a time) */
static void count_on(bool on)
{
	BK4819_WriteRegister(REG_FSCAN, FSCAN_OFF);
	if (on)
		BK4819_WriteRegister(REG_FSCAN, FSCAN_ON);
	s_counting = on;
}

/* the receiver on the front end's band, quiet, the counter on */
static void front(const FCount *c)
{
	WxTune t = { 0 };

	t.rx = FC_Front(c);
	t.squelch = 9;
	WR_Mute(true);
	WR_Tune(&t);
	count_on(true);
}

/* the receiver on what was found, heard, its tone looked for */
static void listen(const FCount *c)
{
	WxTune t = { 0 };

	count_on(false);
	t.rx = c->f;
	t.narrow = gSide[gActive].mode == MODE_CH ? gSide[gActive].t.narrow : gSide[gActive].narrow;   /* 0.2.2: a channel's own width */
	t.squelch = 1;                       /* the squelch on the carrier: any tone is heard */
	WR_Mute(false);
	WR_Tune(&t);
	WR_CssScan();
	s_tunes = WR_Tunes();
}

/* (0.2.3) is what was counted where the signal is? a tester's video: a DM-32 at 10 W beside the Mini on 465.7625 was
 * counted as 438.365, three times alike: 16/17 of it, to the Hz. The counter's divider goes by 16 or 17 and a very
 * strong signal can make it miss. So the receiver listens, its gain far down, on what was counted, on 17/16 of it and
 * on what the two sides are set to; one that is clearly stronger is the right one (fcount.c FC_Pick). 0.1 to 0.2 s. */
static void check(FCount *c)
{
	static const int8_t DOWN[2] = { 15, 11 };        /* 60 dB down (radio.c GAIN); if nothing shows there, 36 */
	uint32_t f[FC_CANDS];
	uint16_t r[FC_CANDS];
	unsigned n, g;

	count_on(false);
	n = FC_Cands(c, gSide[gActive].t.rx, gSide[gActive ^ 1u].t.rx, f);
	for (g = 0; g < 2u; g++) {
		for (unsigned i = 0; i < n; i++) {
			SYSTEM_WatchdogClear();
			r[i] = WR_Probe(f[i], DOWN[g]);
		}
		if (FC_Pick(c, f, r, n))
			break;
	}
	WR_Gain(-1);
}

void FCD_Start(FCount *c)
{
	FC_Start(c, SYSTEM_Ms());
	front(c);
}

void FCD_Stop(void) { count_on(false); }

bool FCD_Tick(FCount *c)
{
	uint32_t now = SYSTEM_Ms();

	if (APP_Transmitting())
		return false;
	if (c->state == FC_LOOK) {
		uint32_t f = 0;
		uint16_t hi;
		if (!s_counting) {
			front(c);
			return false;
		}
		hi = BK4819_ReadRegister(0x0D);
		if (!(hi & 0x8000u)) {                       /* a reading is ready: take it, and start the next one */
			f = (uint32_t)(hi & 0x7FFu) << 16 | BK4819_ReadRegister(0x0E);
			count_on(true);
		}
		switch (FC_Reading(c, f, now)) {
		case FCR_SWAP:  front(c); break;
		case FCR_FOUND: check(c); listen(c); break;
		default: break;
		}
		return false;
	}
	if (c->state == FC_TONE) {
		if (WR_Tunes() != s_tunes) {                 /* the receiver was set up again: the tone scan too */
			WR_CssScan();
			s_tunes = WR_Tunes();
		}
		return FC_Tone(c, WR_CssTake(WR_Open() || WR_Carrier()), now) == FCR_DONE;
	}
	return false;
}

static void start(void) { FCD_Start(s_c); }

static void c_open(void)
{
	bool kept;
	s_c = (FCount *)A3_Mem(A3M_TOOL, &kept);
	start();
}

static void c_close(void) { FCD_Stop(); }

static void c_tick(void)
{
	if (FCD_Tick(s_c))
		UI_Draw(true);
}

static void freq_big(int x, int y, uint32_t f, uint16_t col)   /* 146.520 large, the 10 Hz digits small, MHz */
{
	char b[14];
	int n;
	wx_freq(b, f);
	n = wx_strlen(b);
	if (b[n - 1] == '0' && b[n - 2] == '0')
		b[n - 2] = 0;
	else {                                           /* 462.5625: the last two small, as home shows them */
		char s[3] = { b[n - 2], b[n - 1], 0 };
		b[n - 2] = 0;
		x = gfx_text(&F_NUM, x, y, b, col);
		gfx_text(&F_BODYB, x + 1, y, s, col);
		return;
	}
	x = gfx_text(&F_NUM, x, y, b, col);
	gfx_text(&F_SMALL, x + 3, y, "MHz", C_DIM);
}

static void c_draw(void)
{
	const FCount *c = s_c;
	char b[24];
	const char *pill = c->state == FC_LOOK ? "Looking" : c->state == FC_TONE ? "Reading tone" : "Found";
	uint16_t pc = c->state == FC_LOOK ? C_BLUE : c->state == FC_TONE ? C_ORANGE : C_GREEN;
	int w = gfx_text_w(&F_SMALLB, pill) + 8;

	UI_Title("Counter");
	gfx_rrect(LIST_X, LIST_Y, 122, 86, 12, C_CARD);
	gfx_rrect(LIST_X + 6, LIST_Y + 5, w, 11, 5, pc);
	gfx_text(&F_SMALLB, LIST_X + 10, LIST_Y + 13, pill, C_TEXT);
	if (c->state == FC_LOOK) {
		gfx_text_r(&F_SMALL, LIST_X + 116, LIST_Y + 13, c->uhf ? "UHF side" : "VHF side", C_DIM);
		gfx_text(&F_NUM, LIST_X + 6, LIST_Y + 42, "---.---", C_DIM3);
		gfx_text(&F_SMALL, LIST_X + 6, LIST_Y + 56, "Key up a radio close by", C_TEXT);
		gfx_text(&F_SMALL, LIST_X + 6, LIST_Y + 67, "a metre or two away", C_DIM);
		/* the readings that agree so far: three dots */
		for (int i = 0; i < (int)FC_HITS; i++)
			gfx_disc16((LIST_X + 9 + i * 8) * 16, (LIST_Y + 77) * 16, 40, i < c->hits ? C_GREEN : C_DIM3);
		if (c->raw) {
			wx_freq(b, c->raw);
			gfx_text_r(&F_SMALL, LIST_X + 116, LIST_Y + 80, b, C_DIM2);
		}
		UI_Hint("Receive only   EXIT back");
		return;
	}
	UI_SUnits(b, WR_Dbm());
	gfx_text_r(&F_SMALLB, LIST_X + 116, LIST_Y + 13, b, WR_Open() ? C_GREEN : C_DIM2);
	freq_big(LIST_X + 6, LIST_Y + 42, c->f, c->state == FC_DONE ? C_GREEN : C_TEXT);
	if (c->state == FC_TONE)
		wx_strcpy(b, "Tone: reading" WX_ELL, sizeof b);
	else if (!c->tone)
		wx_strcpy(b, "Tone: none", sizeof b);
	else {
		wx_strcpy(b, TONE_Kind(c->tone) == TONE_CTCSS ? "CTCSS " : "DCS ", sizeof b);
		TONE_Format(b + wx_strlen(b), c->tone);
		if (TONE_Kind(c->tone) == TONE_CTCSS)
			wx_cat(b, " Hz");
	}
	gfx_text(&F_BODYB, LIST_X + 6, LIST_Y + 57, b, c->tone ? C_TEAL : C_DIM);
	wx_strcpy(b, "Counted ", sizeof b);
	wx_freq(b + 8, c->raw);
	gfx_text(&F_SMALL, LIST_X + 6, LIST_Y + 69, b, C_DIM2);
	UI_Meter(LIST_X + 7, LIST_Y + 75, 108, WR_Dbm(), WR_Open(), false);
	UI_Hint("MENU to VFO  # save  0 again");
}

static void c_key(uint8_t k, bool lng, bool rpt)
{
	FCount *c = s_c;
	(void)rpt;
	switch (k) {
	case KEY_MENU:
		if (c->state == FC_LOOK)
			UI_Note("Nothing found yet", C_ORANGE);
		else
			A3_TuneVfo(c->f, c->state == FC_DONE ? c->tone : TV_Best(&c->vote), -1, 0);   /* home shows it */
		break;
	case KEY_HASH:
		if (lng)
			break;
		if (c->state == FC_LOOK)
			UI_Note("Nothing found yet", C_ORANGE);
		else {
			Channel_t ch;
			char f[12];
			uint16_t tone = c->state == FC_DONE ? c->tone : TV_Best(&c->vote);
			for (unsigned i = 0; i < sizeof ch; i++)
				((uint8_t *)&ch)[i] = 0;
			ch.rx = ch.tx = c->f;
			ch.rx_tone = ch.tx_tone = tone;
			ch.low_power = true;
			ch.narrow = gSide[gActive].narrow;
			ch.scan = true;
			wx_freq(f, c->f);
			f[7] = 0;                                /* 146.520 */
			wx_strcpy(ch.name, "COPY ", sizeof ch.name);
			wx_cat(ch.name, f);
			A3_SaveNote(&ch);
		}
		break;
	case KEY_0:
		start();
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

const A3App A3_COUNTER = { SCR_COUNTER, A3_RADIO, 100, c_open, c_close, c_draw, c_key, c_tick };
