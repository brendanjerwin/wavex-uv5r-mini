/* WaveX Mini / wavexradio.com: the apps of 0.1.2: their dispatch, their working memory and what they share (apps3.h).
 * Our own code. */
#include <stddef.h>
#include "wavex/apps3.h"
#include "wavex/g2048.h"
#include "wavex/snd.h"
#include "wavex/snake.h"
#include "wavex/tetris.h"
#include "app/scratch.h"
#include "driver/extflash.h"
#include "driver/keyboard.h"

static const A3App *const APPS[] = { &A3_GAMES, &A3_SNAKE, &A3_TETRIS, &A3_2048, &A3_COUNTER, &A3_LISTS, &A3_CLOCK,
                                     &A3_FOX };
#define N_APPS (sizeof APPS / sizeof APPS[0])

static const A3App *find(Screen_t s)
{
	for (unsigned i = 0; i < N_APPS; i++)
		if (APPS[i]->scr == s)
			return APPS[i];
	return 0;
}

bool APPS3_Open(Screen_t s)
{
	const A3App *a = find(s);
	if (!a)
		return false;
	if (a->flags & A3_RADIO) {               /* as SCOPE does: no scan, no monitor, the receiver on the shown side */
		SCAN_Stop();
		WR_Monitor(false);
		gListen = gActive;
	}
	if (a->open)
		a->open();
	return true;
}

bool APPS3_Close(Screen_t s)
{
	const A3App *a = find(s);
	if (!a)
		return false;
	if (a->close)
		a->close();
	if (a->flags & A3_RADIO) {               /* the receiver back to the side shown, as before */
		WR_Mute(false);
		gListen = gActive;
		DW_Reset();
		APP_Retune();
	}
	return true;
}

bool APPS3_Draw(Screen_t s)
{
	const A3App *a = find(s);
	if (!a)
		return false;
	a->draw();
	return true;
}

bool APPS3_Key(Screen_t s, uint8_t k, bool lng, bool rpt)
{
	const A3App *a = find(s);
	if (!a)
		return false;
	a->key(k, lng, rpt);
	return true;
}

bool APPS3_Tick(Screen_t s)
{
	const A3App *a = find(s);
	if (!a)
		return false;
	if (a->tick)
		a->tick();
	return true;
}

uint16_t APPS3_Every(Screen_t s)
{
	const A3App *a = find(s);
	return a ? (a->every ? a->every : 250u) : 0;
}

bool APPS3_HoldsRadio(Screen_t s)
{
	const A3App *a = find(s);
	return a && (a->flags & A3_RADIO);
}

void APPS3_Background(void)
{
	CLOCK_Background();
	SND_Tick();
}

/* ------------------------------------------------------------------------------------------- working memory */
#define A3_TOOL_MAX 2048u
typedef struct {
	Snake   sn;
	Tetris  tr;
	G2048   g4;
	uint8_t tool[A3_TOOL_MAX] __attribute__((aligned(4)));   /* the tools, one at a time */
} A3Mem;
_Static_assert(A3_MEM_OFF + sizeof(A3Mem) <= SCRATCH_LEN, "the apps' state doesn't fit the scratch block");

static const uint16_t MEM_OFF[A3M_COUNT] = { offsetof(A3Mem, sn), offsetof(A3Mem, tr), offsetof(A3Mem, g4),
                                             offsetof(A3Mem, tool) };
static const uint16_t MEM_LEN[A3M_COUNT] = { sizeof(Snake), sizeof(Tetris), sizeof(G2048), A3_TOOL_MAX };
static uint32_t s_sum[A3M_COUNT];
static uint8_t  s_ok;                          /* bit per owner: s_sum is good */

static uint32_t sum(uint8_t owner)             /* FNV-1a over the owner's place */
{
	const uint8_t *p = gScratch + A3_MEM_OFF + MEM_OFF[owner];
	uint32_t h = 2166136261u;
	for (unsigned i = 0; i < MEM_LEN[owner]; i++)
		h = (h ^ p[i]) * 16777619u;
	return h;
}

void *A3_Mem(uint8_t owner, bool *kept)
{
	if (owner >= A3M_COUNT)
		owner = A3M_TOOL;
	*kept = (s_ok >> owner & 1u) && sum(owner) == s_sum[owner];
	s_ok &= (uint8_t)~(1u << owner);           /* in use: its sum is taken again at A3_MemDone */
	return gScratch + A3_MEM_OFF + MEM_OFF[owner];
}

void A3_MemDone(uint8_t owner)
{
	if (owner >= A3M_COUNT)
		return;
	s_sum[owner] = sum(owner);
	s_ok |= (uint8_t)(1u << owner);
}

/* ------------------------------------------------------------------------------------------- shared helpers */
int A3_Digit(uint8_t k)
{
	switch (k) {
	case KEY_0: return 0;
	case KEY_1: return 1;
	case KEY_2: return 2;
	case KEY_3: return 3;
	case KEY_4: return 4;
	case KEY_5: return 5;
	case KEY_6: return 6;
	case KEY_7: return 7;
	case KEY_8: return 8;
	case KEY_9: return 9;
	default:    return -1;
	}
}

/* a game's message box: a dark card over the middle, a title and a line (as SNAKE's) */
void A3_Box(const char *title, const char *line, uint16_t tc)
{
	gfx_rrect(18, 50, 92, 40, 10, gfx_mix(C_CARD2, C_BG, 14, 16));
	gfx_text_c(&F_ROW, 64, 66, title, tc);
	gfx_text_c(&F_SMALL, 64, 80, line, C_DIM);
}

void A3_Head(const char *name, uint16_t col, uint32_t score, uint32_t best)
{
	char sc[12], b[20];
	const WxFont *fs = &F_SMALLB, *fb = &F_SMALL;
	int nw = gfx_text_w(&F_SMALLB, name), sw, bw;

	wx_dec(sc, score, 0);
	wx_strcpy(b, "Best ", sizeof b);
	wx_dec(b + 5, best, 0);
	sw = gfx_text_w(fs, sc);
	bw = gfx_text_w(fb, b);
	/* the score centred: room for it between the name and the best? */
	if (4 + nw + 6 > 64 - sw / 2 || 64 + (sw + 1) / 2 + 6 > 124 - bw) {
		nw = -1;                                 /* no name: the score on the left instead */
		if (4 + sw + 8 + bw > 124) {
			fs = &F_TINY;
			fb = &F_TINY;
			sw = gfx_text_w(fs, sc);
		}
	}
	if (nw >= 0) {
		gfx_text(&F_SMALLB, 4, 23, name, col);
		gfx_text_c(fs, 64, 23, sc, C_TEXT);
	} else
		gfx_text(fs, 4, 23, sc, C_TEXT);
	gfx_text_r(fb, 124, 23, b, C_DIM);
}

void A3_TuneVfo(uint32_t f, uint16_t tone, int narrow, uint8_t how)
{
	WxSide *d = &gSide[gActive];

	d->freq = f;
	d->rxo_f = how & A3T_RX ? f : 0u;            /* receive only while it stays there (app.c side_tune) */
	d->rxo_am = (how & A3T_AM) != 0;
	d->mode = MODE_VFO;
	d->shift = 0;
	d->rx_tone = d->tx_tone = tone;
	if (narrow >= 0)
		d->narrow = narrow != 0;
	APP_SideChanged(gActive);
	UI_Go(SCR_MAIN);
}

/* the Finder's MENU (0.1) and COUNTER's #: the first slot that is wholly blank (store/channels.c STORE_Put then only
 * programs: no erase, so no other channel is touched); not on an empty battery or without the memory chip */
const char *A3_SaveChannel(const Channel_t *c, uint16_t *slot)
{
	uint8_t r[CHANNEL_SIZE];

	if (!APP_MemoryOk() || BATT_Empty())
		return "Not saved now";
	for (uint16_t n = 0; n < CHANNEL_COUNT; n++) {
		bool blank = true;
		if (CHANNEL_Filled(n))
			continue;
		EXTFLASH_Read((uint32_t)n * CHANNEL_SIZE, r, sizeof r);
		for (unsigned i = 0; i < sizeof r; i++)
			if (r[i] != 0xFF)
				blank = false;
		if (!blank)
			continue;
		if (CHANNEL_Save(n, c))
			return "Save failed";
		*slot = n;
		return 0;
	}
	return "No free channel";
}

void A3_SaveNote(const Channel_t *c)
{
	uint16_t slot = 0;
	const char *why = A3_SaveChannel(c, &slot);
	char m[20];

	if (why) {
		UI_Note(why, why[0] == 'S' ? C_RED : C_ORANGE);
		return;
	}
	wx_strcpy(m, "Saved to CH ", sizeof m);
	wx_dec(m + wx_strlen(m), (uint32_t)slot + 1u, 3);
	UI_Note(m, C_GREEN);
}
