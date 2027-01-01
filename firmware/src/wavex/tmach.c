/* WaveX Mini / wavexradio.com: TIME MACHINE. The Scope records the band's activity (its waterfall rows, with the
 * time since the recording started) into the external flash, and plays it back later. Our own code; the store is
 * tmring.c (0x180000-0x1BFFFF only, a ring with erase-ahead, safe against power cuts).
 *   The list: "Record" (MENU: the Scope opens recording; 5 in the Scope starts and stops it too; leaving the Scope
 *   stops it), then the recordings, newest first (MENU plays one); 0 erases them all.
 *   The space holding something that isn't WaveX's (another firmware's apps): nothing is written until the user says
 *   so here (MENU erase, EXIT cancel).
 *   The player: 72 rows of the waterfall round a cursor row, its time (and the clock time, when the FM radio's RDS
 *   gave one), its peak; up / down a row, * # 20 rows, MENU plays (about 12 times as fast), 0 to the start. */
#include "wavex/uniq.h"
#include "wavex/tmring.h"
#include "wavex/scope.h"
#include "wavex/wxtime.h"
#include "driver/keyboard.h"
#include "driver/system.h"

#define NREC   16u
#define WF_TOP 30
#define WF_H   72

enum { M_LIST = 0, M_CONFIRM, M_WIPING, M_PLAY };

typedef struct {
	uint16_t rec;
	uint32_t clock, center, rows, dur;   /* dur: 0.5 s */
} TmRec;

typedef struct {
	uint8_t  mode, space, sel, top, nrec, wipe, norder;
	bool     playing, all;               /* all: the erase is the user's "erase all" (not another firmware's data) */
	uint16_t total, cur;
	uint32_t play_ms;
	TmSec    sec[TM_SECTORS];
	TmRec    recs[NREC];
	uint8_t  order[TM_SECTORS];          /* the recording played: its sectors oldest first */
	uint16_t start[TM_SECTORS];          /* the first row of each */
	uint8_t  lvl[TM_COLS];
} Tm;
static Tm *m;

/* ------------------------------------------------------------------------------------------- reading the store */
static bool listed(uint16_t rec)
{
	for (unsigned k = 0; k < m->nrec; k++)
		if (m->recs[k].rec == rec)
			return true;
	return false;
}

static void scan(void)
{
	m->space = TM_Space();
	m->nrec = 0;
	if (m->space != TMS_OURS)
		return;
	TM_ReadSectors(m->sec);
	/* the recordings, newest first: the newest sector of a recording not listed yet gives the next one */
	while (m->nrec < NREC) {
		uint32_t top = 0;
		uint8_t at = 0, t = 0;
		TmRec *r;
		for (uint8_t i = 1; i < TM_SECTORS; i++)
			if (m->sec[i].ok && m->sec[i].rows && m->sec[i].seq > top && !listed(m->sec[i].rec)) {
				top = m->sec[i].seq;
				at = i;
			}
		if (!at)
			break;
		r = &m->recs[m->nrec++];
		r->rec = m->sec[at].rec;
		r->rows = 0;
		r->center = m->sec[at].center;
		r->clock = m->sec[at].clock;
		for (uint8_t i = 1; i < TM_SECTORS; i++)
			if (m->sec[i].ok && m->sec[i].rec == r->rec)
				r->rows += m->sec[i].rows;
		TM_ReadRow(at, m->sec[at].rows, m->lvl, &t, 0);
		r->dur = m->sec[at].base + t;
	}
}

/* a recording's sectors oldest first, and where each one's rows start */
static void order(uint16_t rec)
{
	m->norder = 0;
	m->total = 0;
	for (;;) {
		uint32_t lo = 0xFFFFFFFFu, after = m->norder ? m->sec[m->order[m->norder - 1u]].seq : 0;
		uint8_t at = 0;
		for (uint8_t i = 1; i < TM_SECTORS; i++)
			if (m->sec[i].ok && m->sec[i].rec == rec && m->sec[i].rows && m->sec[i].seq < lo && m->sec[i].seq > after) {
				lo = m->sec[i].seq;
				at = i;
			}
		if (!at)
			break;
		m->start[m->norder] = m->total;
		m->order[m->norder++] = at;
		m->total = (uint16_t)(m->total + m->sec[at].rows);
	}
}

/* row g of the recording: its levels and floor, its time (0.5 s from the start), its sector */
static bool row_at(uint16_t g, uint8_t *floor, uint32_t *t, uint8_t *sec)
{
	uint8_t k = 0, tt;
	if (g >= m->total)
		return false;
	while (k + 1u < m->norder && m->start[k + 1u] <= g)
		k++;
	*sec = m->order[k];
	if (!TM_ReadRow(*sec, (uint8_t)(g - m->start[k] + 1u), m->lvl, &tt, floor))
		return false;
	*t = m->sec[*sec].base + tt;
	return true;
}

/* ------------------------------------------------------------------------------------------- the screens */
static void hms(char *b, uint32_t half)          /* 0.5 s units: "4:32", "1:02:05" */
{
	uint32_t s = half / 2u;
	b[0] = 0;
	if (s >= 3600u) {
		wx_dec(b, s / 3600u, 0);
		wx_cat(b, ":");
		wx_dec(b + wx_strlen(b), s / 60u % 60u, 2);
	} else
		wx_dec(b, s / 60u, 0);
	wx_cat(b, ":");
	wx_dec(b + wx_strlen(b), s % 60u, 2);
}

static void clock_text(char *b, uint32_t s)      /* "3:07 PM" */
{
	uint32_t h = s / 3600u % 24u;
	wx_dec(b, h % 12u ? h % 12u : 12u, 0);
	wx_cat(b, ":");
	wx_dec(b + wx_strlen(b), s / 60u % 60u, 2);
	wx_cat(b, h < 12u ? " AM" : " PM");
}

static void list_draw(void)
{
	char b[24], f[12];
	int n = 1 + m->nrec, rows = n < 5 ? n : 5;

	UI_Title("Time machine");
	if (m->space == TMS_FOREIGN) {
		gfx_rrect(3, 31, 122, 70, 10, C_CARD);
		gfx_text(&F_BODYB, 9, 44, "Other data here", C_ORANGE);
		UQ_Lines(&F_SMALL, 9, 57, 110, 10, "The space for recordings holds data that isn't WaveX's: maybe another "
		         "firmware's apps.", C_DIM, 5);
		gfx_text_c(&F_SMALL, 64, 112, "Erase it to record here", C_DIM2);
		UI_Hint("MENU erase   EXIT back");
		return;
	}
	if (m->sel < m->top)
		m->top = m->sel;
	if (m->sel >= m->top + 5u)
		m->top = (uint8_t)(m->sel - 4u);
	gfx_rrect(3, 31, 122, rows * 17, 10, C_CARD);
	for (int r = 0; r < rows; r++) {
		uint8_t i = (uint8_t)(m->top + r);
		int y = 31 + r * 17;
		if (i == m->sel)
			gfx_rrect(4, y + (r ? 0 : 1), 120, 16, 8, C_SEL);
		else if (r)
			gfx_fill(9, y, 110, 1, C_HAIR);
		if (!i) {
			gfx_disc16(14 * 16, (y + 8) * 16 + 8, 4 * 16, C_RED);
			gfx_text(&F_ROW, 24, y + 12, "Record", C_TEXT);
			gfx_text_r(&F_SMALL, 119, y + 12, "in Scope", C_DIM);
			continue;
		}
		{
			const TmRec *e = &m->recs[i - 1u];
			if (e->clock != 0xFFFFFFFFu)
				clock_text(b, e->clock);
			else {
				wx_strcpy(b, "Rec ", sizeof b);
				wx_dec(b + 4, e->rec, 0);
			}
			gfx_text(&F_BODYB, 9, y + 12, b, C_TEXT);
			hms(b, e->dur);
			gfx_text_r(&F_SMALL, 119, y + 12, b, C_DIM);
			UQ_Freq7(f, e->center);
			gfx_text_r(&F_SMALL, 119 - gfx_text_w(&F_SMALL, b) - 6, y + 12, f, C_TEAL);
		}
	}
	gfx_text_c(&F_SMALL, 64, 31 + rows * 17 + 12, !m->nrec ? "Nothing recorded yet" : "0 erases them all", C_DIM2);
	UI_Hint(m->sel ? "MENU play   EXIT back" : "MENU record   EXIT back");
}

static void confirm_draw(void)
{
	UI_Title(m->all ? "Erase all" : "Erase it?");
	gfx_rrect(3, 31, 122, 72, 10, C_CARD);
	UQ_Lines(&F_SMALL, 9, 44, 110, 10, m->all ? "Every recording goes: 0x180000-0x1BFFFF is erased."
	         : "0x180000-0x1BFFFF holds another firmware's data (its apps?). Erasing it makes the space WaveX's.",
	         C_TEXT, 6);
	UI_Hint("MENU erase   EXIT cancel");
}

static void wiping_draw(void)
{
	char b[16];
	UI_Title("Erasing");
	gfx_rrect(3, 31, 122, 50, 10, C_CARD);
	UQ_Bar(13, 52, 102, 6, m->wipe, TM_SECTORS, C_ORANGE);
	wx_dec(b, m->wipe * 4u, 0);
	wx_cat(b, " of 256 KB");
	gfx_text_c(&F_SMALL, 64, 72, b, C_DIM);
}

static void play_draw(void)
{
	char b[32], f[12];
	uint8_t floor = 0, sec = 0, best_col = 0, best = 0;
	uint32_t t = 0;
	uint16_t heat[34];
	int mid = WF_H / 2;
	bool have = false;

	/* the waterfall round the cursor (older above it, later below) */
	gfx_rrect(2, WF_TOP - 2, 124, WF_H + 4, 6, C_CARD);
	for (int v = 0; v < WF_H; v++) {
		int g = (int)m->cur - mid + v;
		uint8_t fl, sc, cols;
		uint32_t tt;
		if (g < 0 || g >= m->total || !row_at((uint16_t)g, &fl, &tt, &sc))
			continue;
		cols = m->sec[sc].cols;
		for (unsigned i = 0; i < 34u; i++)
			heat[i] = SCOPE_Heat((uint8_t)(fl + i), fl);
		for (unsigned i = 0; i < cols; i++) {
			uint8_t l = m->lvl[i];
			int d = l > fl ? l - fl : 0, x0 = 4 + (int)(i * 120u / cols), x1 = 4 + (int)((i + 1u) * 120u / cols);
			gfx_fill(x0, WF_TOP + v, x1 - x0, 1, l ? heat[d > 33 ? 33 : d] : C_BG);
			if (g == m->cur && l > best) {
				best = l;
				best_col = (uint8_t)i;
			}
		}
		if (g == m->cur) {
			have = true;
			floor = fl;
			t = tt;
			sec = sc;
		}
	}
	gfx_fill(0, WF_TOP + mid, 2, 1, C_TEXT);         /* the cursor row's marks */
	gfx_fill(126, WF_TOP + mid, 2, 1, C_TEXT);
	if (have) {
		const TmSec *h = &m->sec[sec];
		UQ_Freq7(f, h->center);
		gfx_text(&F_SMALLB, 4, 23, f, C_TEXT);
		b[0] = '+';
		hms(b + 1, t);
		gfx_text_r(&F_SMALLB, 124, 23, b, m->playing ? C_GREEN : C_TEXT);
		if (h->clock != 0xFFFFFFFFu) {
			clock_text(b, h->clock + t / 2u);
			gfx_text_c(&F_SMALL, 70, 23, b, C_TEAL);
		}
		if (best >= floor + 8u) {
			uint32_t step = h->span / h->cols, pf = h->center - step * (h->cols / 2u) + step * best_col;
			wx_strcpy(b, "Peak ", sizeof b);
			wx_cat(b, UQ_Freq7(f, pf));
			gfx_text(&F_SMALLB, 4, 114, b, C_YELLOW);
			UI_SUnits(b, (int)best - 160);
			gfx_text_r(&F_SMALLB, 124, 114, b, C_TEXT);
		} else
			gfx_text(&F_SMALL, 4, 114, "Nothing over the noise", C_DIM2);
	}
	UI_Hint(m->playing ? "MENU pause   " WX_UP WX_DOWN " a row" : "MENU play  " WX_UP WX_DOWN " * # move");
}

static void tm_draw(void)
{
	switch (m->mode) {
	case M_CONFIRM: confirm_draw(); break;
	case M_WIPING:  wiping_draw(); break;
	case M_PLAY:    play_draw(); break;
	default:        list_draw(); break;
	}
}

static void tm_tick(void)
{
	if (m->mode == M_WIPING) {                   /* a sector a pass, so the screen and the keys stay alive */
		if (!TM_Wipe(m->wipe)) {
			UI_Note(BATT_Empty() ? "Battery low: stopped" : "Erase failed", C_RED);
			m->mode = M_LIST;
			scan();
			return;
		}
		if (++m->wipe >= TM_SECTORS) {
			if (!TM_Claim())
				UI_Note("Mark not written", C_RED);
			m->mode = M_LIST;
			m->sel = 0;
			scan();
		}
		return;
	}
	if (m->mode == M_PLAY && m->playing && SYSTEM_Ms() - m->play_ms >= 100u) {
		m->play_ms = SYSTEM_Ms();
		if (m->cur + 1u < m->total)
			m->cur++;
		else
			m->playing = false;
	}
}

static uint32_t clock_now(void) { return WXT_TimeValid() ? WXT_Seconds() : 0xFFFFFFFFu; }

static void record(void)
{
	if (m->space == TMS_FOREIGN) {
		m->mode = M_CONFIRM;
		m->all = false;
		return;
	}
	if (!TM_Start(SYSTEM_Ms(), clock_now())) {
		UI_Note(TM_Why() ? TM_Why() : "Can't record", C_ORANGE);
		return;
	}
	UI_Open(SCR_SCOPE);                          /* EXIT there stops it and comes back here */
}

static void tm_key(uint8_t k, bool lng, bool rpt)
{
	(void)lng;
	if (m->mode == M_CONFIRM) {
		if (k == KEY_MENU && !rpt) {
			if (BATT_Empty())
				UI_Note("Battery low: not now", C_ORANGE);
			else {
				m->mode = M_WIPING;
				m->wipe = 0;
			}
		} else if (k == KEY_EXIT)
			m->mode = M_LIST;
		return;
	}
	if (m->mode == M_WIPING)
		return;
	if (m->mode == M_PLAY) {
		switch (k) {
		case KEY_UP:   if (m->cur) m->cur--; break;
		case KEY_DOWN: if (m->cur + 1u < m->total) m->cur++; break;
		case KEY_STAR: m->cur = m->cur > 20u ? (uint16_t)(m->cur - 20u) : 0; break;
		case KEY_HASH: m->cur = (uint16_t)(m->cur + 20u < m->total ? m->cur + 20u : m->total - 1u); break;
		case KEY_0:    m->cur = 0; break;
		case KEY_MENU:
			if (!rpt) {
				m->playing = !m->playing;
				m->play_ms = SYSTEM_Ms();
			}
			break;
		case KEY_EXIT: m->mode = M_LIST; m->playing = false; break;
		default: break;
		}
		return;
	}
	if (m->space == TMS_FOREIGN) {
		if (k == KEY_MENU && !rpt) {
			m->mode = M_CONFIRM;
			m->all = false;
		} else if (k == KEY_EXIT)
			UI_Back();
		return;
	}
	switch (k) {
	case KEY_UP:   if (m->sel) m->sel--; break;
	case KEY_DOWN: if (m->sel < m->nrec) m->sel++; break;
	case KEY_0:
		if (m->nrec && !rpt) {
			m->mode = M_CONFIRM;
			m->all = true;
		}
		break;
	case KEY_MENU:
		if (rpt)
			break;
		if (!m->sel)
			record();
		else {
			order(m->recs[m->sel - 1u].rec);
			if (m->total) {
				m->mode = M_PLAY;
				m->cur = 0;
				m->playing = false;
			}
		}
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

static void tm_open(void)
{
	m = UQ_Mem(SCR_TMACH, sizeof *m, 0);
	for (unsigned i = 0; i < sizeof *m; i++)
		((uint8_t *)m)[i] = 0;
	scan();
}

static void tm_close(void) { m = 0; }

const UqApp UQ_TMACH = { SCR_TMACH, 0, 200, tm_open, tm_close, tm_draw, tm_key, tm_tick, 0, 0 };

/* ------------------------------------------------------------------------------------------- in the Scope (apps2.c) */
void TMACH_ScopeRow(const uint8_t *lvl, uint8_t cols, uint8_t floor, uint32_t center, uint32_t span)
{
	if (TM_Recording() && !TM_Row(lvl, cols, floor, center, span, SYSTEM_Ms()) && TM_Why())
		UI_Note(TM_Why(), C_RED);
}

void TMACH_ScopeKey(void)                        /* 5: recording on or off */
{
	if (TM_Recording()) {
		TM_Stop();
		UI_Note("Recording stopped", C_DIM);
	} else if (TM_Start(SYSTEM_Ms(), clock_now()))
		UI_Note("Recording", C_RED);
	else
		UI_Note(TM_Why() && TM_Why()[0] == 'O' ? "Time machine: erase first" : TM_Why() ? TM_Why() : "Can't record",
		        C_ORANGE);
}

/* while it records: the Scope's key line becomes a red dot, REC and how long, and how to stop */
void TMACH_ScopeBadge(void)
{
	char b[40];
	int x;
	if (!TM_Recording())
		return;
	gfx_fill(0, 117, 128, 11, C_BG);
	wx_strcpy(b, "REC ", sizeof b);
	hms(b + 4, TM_RecMs(SYSTEM_Ms()) / 500u);
	wx_cat(b, "   5 or EXIT stop");
	x = 64 - (gfx_text_w(&F_SMALL, b) + 7) / 2;
	gfx_disc16((x + 2) * 16 + 8, 121 * 16 + 8, 40, C_RED);
	gfx_text(&F_SMALL, x + 7, 125, b, C_RED);
}
