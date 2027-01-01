/* WaveX Mini / wavexradio.com: GAMES, one app for the games, as the WaveX UV-32 9.2 and DM-32 have it: open it, pick a
 * game. Our own code; the games themselves are in snake.c, tetris.c and g2048.c (host-tested), this file times them,
 * reads the keys and draws. Each game's state is in the shared scratch block (apps3.c A3_Mem): a game left paused goes
 * on where it was unless another app used that RAM meanwhile. The best scores are kept over a power-off (keep.c,
 * external flash 0x1FD000, only while that sector is blank or ours). Nothing here transmits or tunes the radio. */
#include "wavex/apps3.h"
#include "wavex/g2048.h"
#include "wavex/keep.h"
#include "wavex/snake.h"
#include "wavex/tetris.h"
#include "driver/keyboard.h"
#include "driver/system.h"

#define LIST_X 3
#define LIST_Y 31

enum { GM_SNAKE = 0, GM_TETRIS, GM_2048, GM_N };    /* keep.h: their place in the kept scores (never renumbered) */
static const struct { const char *name; uint8_t icon; uint16_t col; uint8_t scr; } GAME[GM_N] = {
	{ "Snake", IC_SNAKE, C_GREEN, SCR_SNAKE },
	{ "Tetris", IC_TETRIS, C_PURPLE, SCR_TETRIS },
	{ "2048", IC_G2048, C_ORANGE, SCR_2048 },
};

static uint32_t seed(void) { return SYSTEM_Ms() * 2654435761u ^ (uint32_t)WR_Rssi() << 7; }

/* a new best (the game says it): kept now if it can be; if not (sending, an empty battery), at the next chance */
static bool s_dirty;
static void best_now(uint8_t g, uint32_t v)
{
	if (v > gKeep.best[g]) {
		gKeep.best[g] = v;
		s_dirty = true;
	}
	if (s_dirty && KEEP_Save())
		s_dirty = false;
}

/* ============================================================================================ the list of games */
#define GR_H    27
#define GR_ROWS 3
static uint8_t s_sel, s_top;

static void best_text(char *b, uint8_t g)
{
	if (!gKeep.best[g]) {
		wx_strcpy(b, "No score yet", 16);
		return;
	}
	wx_strcpy(b, "Best ", 16);
	wx_dec(b + 5, gKeep.best[g], 0);
}

static void list_draw(void)
{
	int rows = GM_N < GR_ROWS ? GM_N : GR_ROWS, h = rows * GR_H;
	char b[20];

	UI_Title("Games");
	gfx_rrect(LIST_X, LIST_Y, 122, h, 10, C_CARD);
	for (int r = 0; r < rows; r++) {
		int i = s_top + r, y = LIST_Y + r * GR_H;
		bool sel = i == s_sel;
		if (sel)
			gfx_rrect(LIST_X + 1, y + (r == 0 ? 1 : 0), 120, GR_H - (r == 0 || r == rows - 1 ? 1 : 0), 9, C_SEL);
		else if (r > 0 && i - 1 != s_sel)
			gfx_fill(LIST_X + 31, y, 88, 1, C_HAIR);
		gfx_tile(GAME[i].icon, LIST_X + 5, y + 4, 20, 12, GAME[i].col);
		gfx_text(&F_ROW, LIST_X + 31, y + 12, GAME[i].name, C_TEXT);
		best_text(b, (uint8_t)i);
		gfx_text(&F_SMALL, LIST_X + 31, y + 23, b, sel ? C_DIM : C_DIM2);
		gfx_icon(IC_CHEV, 8, LIST_X + 111, y + 10, sel ? C_DIM : C_DIM2);
	}
	{
		int n = GM_N;                                /* the scroll bar, once there are more than fit */
		if (n > GR_ROWS) {
			int bh = h * GR_ROWS / n, by = LIST_Y + (h - bh) * s_top / (n - GR_ROWS);
			gfx_rrect(LIST_X + 120, by + 2, 2, bh - 4, 1, C_DIM3);
		}
	}
	UI_Hint("MENU play   EXIT back");
}

static void list_key(uint8_t k, bool lng, bool rpt)
{
	int d = A3_Digit(k);
	(void)lng;
	(void)rpt;
	if (k == KEY_UP)
		s_sel = (uint8_t)(s_sel ? s_sel - 1u : GM_N - 1u);
	else if (k == KEY_DOWN)
		s_sel = (uint8_t)(s_sel + 1u < GM_N ? s_sel + 1u : 0u);
	else if (d >= 1 && d <= GM_N) {
		s_sel = (uint8_t)(d - 1);
		UI_Open((Screen_t)GAME[s_sel].scr);         /* EXIT in a game comes back here */
		return;
	} else if (k == KEY_MENU) {
		UI_Open((Screen_t)GAME[s_sel].scr);
		return;
	} else if (k == KEY_EXIT) {
		UI_Back();
		return;
	}
	if (s_sel < s_top)
		s_top = s_sel;
	if (s_sel >= s_top + GR_ROWS)
		s_top = (uint8_t)(s_sel - GR_ROWS + 1u);
}

static void list_open(void)
{
	KEEP_Ours();                                    /* the kept scores, read at the first opening */
	if (s_dirty && KEEP_Save())
		s_dirty = false;
}

const A3App A3_GAMES = { SCR_GAMES, 0, 0, list_open, 0, list_draw, list_key, 0 };

/* ============================================================================================ SNAKE (as 0.1's, kept here) */
#define SN_X0 4                 /* the board: 24 x 16 cells of 5 pixels */
#define SN_Y0 28
#define SN_CELL 5

static Snake   *s_sn;
static uint32_t s_sn_t;

static void sn_open(void)
{
	bool kept;
	s_sn = (Snake *)A3_Mem(A3M_SNAKE, &kept);
	if (!kept) {
		for (unsigned i = 0; i < sizeof *s_sn; i++)
			((uint8_t *)s_sn)[i] = 0;
		s_sn->state = SN_READY;
	}
	s_sn->best = (uint16_t)(gKeep.best[GM_SNAKE] > 0xFFFFu ? 0xFFFFu : gKeep.best[GM_SNAKE]);
	s_sn_t = SYSTEM_Ms();
}

static void sn_close(void)
{
	if (s_sn->state == SN_RUN)
		s_sn->state = SN_PAUSE;
	A3_MemDone(A3M_SNAKE);
}

static void sn_draw(void)
{
	const Snake *s = s_sn;
	int x0 = SN_X0, y0 = SN_Y0, w = (int)SN_W * SN_CELL, h = (int)SN_H * SN_CELL;

	A3_Head("Snake", C_GREEN, s->score, s->best);
	gfx_rrect(x0 - 2, y0 - 2, w + 4, h + 4, 5, C_CARD);
	if (s->state != SN_READY) {
		gfx_disc16((x0 + s->fx * SN_CELL) * 16 + 40, (y0 + s->fy * SN_CELL) * 16 + 40, 36, C_RED);
		for (uint16_t i = 0; i < s->len; i++) {
			uint16_t k = (uint16_t)((s->head + SN_MAX - i) % SN_MAX);
			uint16_t c = i == 0 ? C_MINT : gfx_mix(C_GREEN, C_TEAL, (unsigned)(i % 8u < 4u ? 12u : 16u), 16);
			gfx_rrect(x0 + s->x[k] * SN_CELL, y0 + s->y[k] * SN_CELL, SN_CELL - 1, SN_CELL - 1, 1, c);
		}
	}
	if (s->state != SN_RUN)
		A3_Box(s->state == SN_READY ? "Snake" : s->state == SN_PAUSE ? "Paused" : "Game over",
		       s->state == SN_PAUSE ? "MENU go on" : "MENU play", s->state == SN_OVER ? C_ORANGE : C_TEXT);
	UI_Hint(s->state == SN_RUN ? "2 4 6 8 steer   MENU pause" : "MENU play   EXIT back");   /* (0.1.2: 0.1's ran off) */
}

static void sn_tick(void)
{
	uint32_t now = SYSTEM_Ms();

	if (s_sn->state == SN_RUN && now - s_sn_t >= s_sn->step_ms) {
		s_sn_t = now;
		if (SNAKE_Step(s_sn) == SN_OVER) {
			best_now(GM_SNAKE, s_sn->best);
			UI_Draw(true);
		}
	}
}

static void sn_key(uint8_t k, bool lng, bool rpt)
{
	Snake *s = s_sn;
	(void)lng;
	(void)rpt;
	switch (k) {
	case KEY_2: case KEY_UP:   SNAKE_Turn(s, SN_UP); break;
	case KEY_8: case KEY_DOWN: SNAKE_Turn(s, SN_DOWN); break;
	case KEY_4:                SNAKE_Turn(s, SN_LEFT); break;
	case KEY_6:                SNAKE_Turn(s, SN_RIGHT); break;
	case KEY_MENU:
		if (s->state == SN_RUN)
			s->state = SN_PAUSE;
		else if (s->state == SN_PAUSE)
			s->state = SN_RUN;
		else {
			SNAKE_Start(s, seed());
			s_sn_t = SYSTEM_Ms();
		}
		break;
	case KEY_EXIT:
		UI_Back();                                  /* paused (sn_close) */
		break;
	default:
		break;
	}
}

const A3App A3_SNAKE = { SCR_SNAKE, 0, 40, sn_open, sn_close, sn_draw, sn_key, sn_tick };

/* ============================================================================================ TETRIS
 * The well on the left (10 x 20 cells of 5 pixels), the score, lines, level, the next piece and the keys on the right.
 * 4 and 6 move, 2 (or UP, or 5) turns, 8 (or DOWN, held: faster) one row down, 0 drops; MENU starts and pauses. A piece
 * that lands has one more fall's time to slide before it locks. */
#define TR_X0 6
#define TR_Y0 16
#define TR_CELL 5
static Tetris  *s_tr;
static uint32_t s_tr_t;

static const uint16_t TR_COL[TR_KINDS] = { C_CYAN, C_YELLOW, C_PURPLE, C_GREEN, C_RED, C_BLUE, C_ORANGE };

static void tr_open(void)
{
	bool kept;
	s_tr = (Tetris *)A3_Mem(A3M_TETRIS, &kept);
	if (!kept) {
		for (unsigned i = 0; i < sizeof *s_tr; i++)
			((uint8_t *)s_tr)[i] = 0;
		s_tr->state = TR_READY;
	}
	if (gKeep.best[GM_TETRIS] > s_tr->best)
		s_tr->best = gKeep.best[GM_TETRIS];
	s_tr_t = SYSTEM_Ms();
}

static void tr_close(void)
{
	if (s_tr->state == TR_RUN)
		s_tr->state = TR_PAUSE;
	if (s_tr->best > gKeep.best[GM_TETRIS])
		best_now(GM_TETRIS, s_tr->best);
	A3_MemDone(A3M_TETRIS);
}

static void tr_cell(int x, int y, uint16_t c)
{
	gfx_rrect(x, y, TR_CELL - 1, TR_CELL - 1, 1, c);
}

static void tr_draw(void)
{
	const Tetris *t = s_tr;
	char b[20];
	int gy = TR_GhostY(t);

	gfx_rrect(TR_X0 - 2, TR_Y0 - 2, TR_W * TR_CELL + 3, TR_H * TR_CELL + 3, 4, C_CARD);
	for (int y = 0; y < TR_H; y++)
		for (int x = 0; x < TR_W; x++) {
			int px = TR_X0 + x * TR_CELL, py = TR_Y0 + y * TR_CELL;
			if (t->cell[y][x])
				tr_cell(px, py, TR_COL[(t->cell[y][x] - 1u) % TR_KINDS]);
			else if (t->state == TR_RUN || t->state == TR_PAUSE) {
				if (TR_PieceAt(t, x, y))
					tr_cell(px, py, TR_COL[t->kind]);
				else {
					/* where it would land: its shadow */
					int c = x - t->x, r = y - gy;
					if (c >= 0 && c < 4 && r >= 0 && r < 4 && (TR_Shape(t->kind, t->rot) & (0x8000u >> (r * 4 + c))))
						tr_cell(px, py, gfx_mix(TR_COL[t->kind], C_CARD, 5, 16));
				}
			}
		}
	/* the side: the game, the score, lines and level, the next piece, the best, the keys */
	gfx_text(&F_SMALLB, 64, 23, "Tetris", C_PURPLE);
	wx_dec(b, t->score, 0);
	gfx_text(gfx_text_w(&F_ROW, b) <= 60 ? &F_ROW : &F_BODYB, 64, 37, b, C_TEXT);
	wx_strcpy(b, "Lines ", sizeof b);
	wx_dec(b + 6, t->lines, 0);
	gfx_text(&F_SMALL, 64, 49, b, C_DIM);
	wx_strcpy(b, "Level ", sizeof b);
	wx_dec(b + 6, t->level + 1u, 0);
	gfx_text(&F_SMALL, 64, 60, b, C_DIM);
	gfx_rrect(64, 64, 42, 24, 5, C_CARD);
	gfx_text(&F_TINY, 67, 71, "Next", C_DIM2);
	if (t->state != TR_READY) {
		uint16_t m = TR_Shape(t->next, 0);
		int ox = t->next == TR_I || t->next == TR_O ? 75 : 78, oy = t->next == TR_I ? 69 : 73;
		for (int r = 0; r < 4; r++)
			for (int c = 0; c < 4; c++)
				if (m & (0x8000u >> (r * 4 + c)))
					tr_cell(ox + c * TR_CELL, oy + r * TR_CELL, TR_COL[t->next]);
	}
	wx_strcpy(b, "Best ", sizeof b);
	wx_dec(b + 5, t->best, 0);
	gfx_text(gfx_text_w(&F_SMALL, b) <= 60 ? &F_SMALL : &F_TINY, 64, 99, b, C_DIM);
	if (t->state == TR_RUN) {
		gfx_text(&F_TINY, 64, 110, "4 6 move  2 turn", C_DIM2);
		gfx_text(&F_TINY, 64, 119, "8 down  0 drop", C_DIM2);
	} else {                                        /* the state in the keys' place: nothing is drawn over the well */
		gfx_text(&F_SMALLB, 64, 110, t->state == TR_PAUSE ? "Paused" : t->state == TR_OVER ? "Game over" : "Ready",
		         t->state == TR_OVER ? C_ORANGE : C_TEXT);
		gfx_text(&F_SMALL, 64, 121, t->state == TR_PAUSE ? "MENU go on" : "MENU play", C_DIM);
	}
}

static void tr_tick(void)
{
	uint32_t now = SYSTEM_Ms();

	if (s_tr->state == TR_RUN && now - s_tr_t >= TR_StepMs(s_tr)) {
		s_tr_t = now;
		if (TR_Fall(s_tr, false) == TR_OVER) {
			best_now(GM_TETRIS, s_tr->best);
			UI_Draw(true);
		}
	}
}

static void tr_key(uint8_t k, bool lng, bool rpt)
{
	Tetris *t = s_tr;
	(void)lng;
	if (k == KEY_MENU) {
		if (t->state == TR_RUN)
			t->state = TR_PAUSE;
		else if (t->state == TR_PAUSE)
			t->state = TR_RUN;
		else
			TR_Start(t, seed());
		s_tr_t = SYSTEM_Ms();
		return;
	}
	if (k == KEY_EXIT) {
		UI_Back();
		return;
	}
	if (t->state != TR_RUN)
		return;
	switch (k) {
	case KEY_4: TR_Move(t, -1); break;
	case KEY_6: TR_Move(t, 1); break;
	case KEY_2: case KEY_5: case KEY_UP:
		if (!rpt)
			TR_Turn(t);
		break;
	case KEY_8: case KEY_DOWN:
		TR_Fall(t, true);
		s_tr_t = SYSTEM_Ms();
		break;
	case KEY_0:
		TR_Drop(t);
		s_tr_t = SYSTEM_Ms();
		break;
	default:
		break;
	}
	if (t->state == TR_OVER)
		best_now(GM_TETRIS, t->best);
}

const A3App A3_TETRIS = { SCR_TETRIS, 0, 50, tr_open, tr_close, tr_draw, tr_key, tr_tick };

/* ============================================================================================ 2048
 * The board in WaveX colours: 2 4 6 8 (or UP and DOWN) slide the tiles, equal tiles merge; MENU starts a game. */
#define G4_X0 17
#define G4_Y0 30
#define G4_CELL 22
#define G4_GAP 2
static G2048 *s_g4;

static void g4_open(void)
{
	bool kept;
	s_g4 = (G2048 *)A3_Mem(A3M_2048, &kept);
	if (!kept) {
		for (unsigned i = 0; i < sizeof *s_g4; i++)
			((uint8_t *)s_g4)[i] = 0;
		s_g4->state = G4_READY;
	}
	if (gKeep.best[GM_2048] > s_g4->best)
		s_g4->best = gKeep.best[GM_2048];
}

static void g4_close(void)
{
	if (s_g4->best > gKeep.best[GM_2048])
		best_now(GM_2048, s_g4->best);
	A3_MemDone(A3M_2048);
}

static uint16_t g4_col(uint8_t v)
{
	static const uint16_t C[12] = { C_CARD2, RGB(98, 98, 106), RGB(128, 128, 138), C_TEAL, C_BLUE, C_INDIGO, C_PURPLE,
	                                C_PINK, C_RED, C_ORANGE, C_YELLOW, C_GREEN };
	return v < 12 ? C[v] : C_MINT;
}

static void g4_draw(void)
{
	const G2048 *g = s_g4;
	char b[20];

	A3_Head("2048", C_ORANGE, g->score, g->best);
	gfx_rrect(G4_X0 - G4_GAP, G4_Y0 - G4_GAP, 4 * (G4_CELL + G4_GAP) + G4_GAP, 4 * (G4_CELL + G4_GAP) + G4_GAP, 7, C_CARD);
	for (int r = 0; r < 4; r++)
		for (int c = 0; c < 4; c++) {
			int x = G4_X0 + c * (G4_CELL + G4_GAP), y = G4_Y0 + r * (G4_CELL + G4_GAP);
			uint8_t v = g->state == G4_READY ? 0 : g->v[r][c];
			uint16_t bg = g4_col(v);
			gfx_rrect(x, y, G4_CELL, G4_CELL, 4, bg);
			if (v) {
				uint32_t n = 1u << v;
				const WxFont *f = n < 100u ? &F_ROW : n < 1000u ? &F_BODYB : &F_TINY;
				int ty = y + G4_CELL / 2 + f->cap / 2;     /* the number's baseline */
				if (g->state != G4_RUN && ty > 50 && ty - f->cap - 1 < 90)
					continue;                    /* under the message box: no number */
				bool dark = bg == C_YELLOW || bg == C_MINT || bg == C_TEAL;
				if (n >= 16384u) {                   /* five digits don't fit: 16K, 32K ... */
					wx_dec(b, n >> 10, 0);
					wx_cat(b, "K");
				} else
					wx_dec(b, n, 0);
				gfx_text_c(f, x + G4_CELL / 2, ty, b, dark ? RGB(28, 28, 30) : C_TEXT);
			}
		}
	if (g->state == G4_READY)
		A3_Box("2048", "MENU play", C_TEXT);
	else if (g->state == G4_OVER)
		A3_Box("Game over", "MENU play again", C_ORANGE);
}

static void g4_key(uint8_t k, bool lng, bool rpt)
{
	G2048 *g = s_g4;
	uint8_t dir = 0xFF;
	bool won = g->won;
	(void)lng;
	(void)rpt;
	if (k == KEY_EXIT) {
		UI_Back();
		return;
	}
	if (k == KEY_MENU && g->state != G4_RUN) {
		G4_Start(g, seed());
		return;
	}
	switch (k) {
	case KEY_2: case KEY_UP:   dir = G4_UP; break;
	case KEY_8: case KEY_DOWN: dir = G4_DOWN; break;
	case KEY_4:                dir = G4_LEFT; break;
	case KEY_6:                dir = G4_RIGHT; break;
	default:                   return;
	}
	if (G4_Move(g, dir) || g->state == G4_OVER) {
		if (g->won && !won)
			UI_Note("2048!", C_GREEN);
		if (g->state == G4_OVER)
			best_now(GM_2048, g->best);
	}
}

const A3App A3_2048 = { SCR_2048, 0, 0, g4_open, g4_close, g4_draw, g4_key, 0 };
