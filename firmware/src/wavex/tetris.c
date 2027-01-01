/* WaveX Mini / wavexradio.com: TETRIS, the game itself (tetris.h). Our own code. */
#include "wavex/tetris.h"

/* the seven pieces in their four turns, each a 4 x 4 box (bit 15 the top left, a row a nibble), turning clockwise */
static const uint16_t SHAPE[TR_KINDS][4] = {
	{ 0x0F00, 0x2222, 0x00F0, 0x4444 },   /* I */
	{ 0x6600, 0x6600, 0x6600, 0x6600 },   /* O */
	{ 0x4E00, 0x4640, 0x0E40, 0x4C40 },   /* T */
	{ 0x6C00, 0x4620, 0x06C0, 0x8C40 },   /* S */
	{ 0xC600, 0x2640, 0x0C60, 0x4C80 },   /* Z */
	{ 0x8E00, 0x6440, 0x0E20, 0x44C0 },   /* J */
	{ 0x2E00, 0x4460, 0x0E80, 0xC440 },   /* L */
};
static const uint16_t LINE_PTS[5] = { 0, 100, 300, 500, 800 };   /* lines cleared at once, times (level + 1) */
static const uint16_t STEP_MS[16] = { 800, 700, 610, 530, 460, 400, 350, 300, 260, 220, 190, 160, 140, 120, 100, 90 };

uint16_t TR_Shape(uint8_t kind, uint8_t rot) { return SHAPE[kind % TR_KINDS][rot & 3u]; }
uint16_t TR_StepMs(const Tetris *t) { return STEP_MS[t->level < 16u ? t->level : 15u]; }

static uint32_t rnd(Tetris *t)               /* xorshift32 */
{
	uint32_t x = t->rnd ? t->rnd : 0x2545F491u;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	t->rnd = x;
	return x;
}

static uint8_t from_bag(Tetris *t)
{
	if (!t->bag_n) {                         /* each of the seven once, shuffled */
		for (uint8_t i = 0; i < TR_KINDS; i++)
			t->bag[i] = i;
		for (uint8_t i = TR_KINDS - 1u; i > 0; i--) {
			uint8_t j = (uint8_t)(rnd(t) % (i + 1u)), v = t->bag[i];
			t->bag[i] = t->bag[j];
			t->bag[j] = v;
		}
		t->bag_n = TR_KINDS;
	}
	return t->bag[--t->bag_n];
}

static bool fits(const Tetris *t, uint8_t kind, uint8_t rot, int x, int y)
{
	uint16_t m = TR_Shape(kind, rot);
	for (int r = 0; r < 4; r++)
		for (int c = 0; c < 4; c++) {
			int bx = x + c, by = y + r;
			if (!(m & (0x8000u >> (r * 4 + c))))
				continue;
			if (bx < 0 || bx >= TR_W || by >= TR_H)
				return false;
			if (by >= 0 && t->cell[by][bx])
				return false;
		}
	return true;
}

static void spawn(Tetris *t)
{
	t->kind = t->next;
	t->next = from_bag(t);
	t->rot = 0;
	t->x = 3;
	t->y = t->kind == TR_I ? -1 : 0;      /* the I's row is its box's second */
	t->landed = false;
	if (!fits(t, t->kind, t->rot, t->x, t->y))
		t->state = TR_OVER;               /* no room for the next piece */
}

void TR_Start(Tetris *t, uint32_t seed)
{
	uint32_t best = t->best;

	for (unsigned i = 0; i < sizeof *t; i++)
		((uint8_t *)t)[i] = 0;
	t->best = best;
	t->rnd = seed ? seed : 1u;
	t->next = from_bag(t);
	t->state = TR_RUN;
	spawn(t);
}

bool TR_PieceAt(const Tetris *t, int x, int y)
{
	int c = x - t->x, r = y - t->y;
	if (c < 0 || c > 3 || r < 0 || r > 3)
		return false;
	return (TR_Shape(t->kind, t->rot) & (0x8000u >> (r * 4 + c))) != 0;
}

bool TR_Move(Tetris *t, int dx)
{
	if (t->state != TR_RUN || !fits(t, t->kind, t->rot, t->x + dx, t->y))
		return false;
	t->x = (int8_t)(t->x + dx);
	return true;
}

bool TR_Turn(Tetris *t)
{
	static const int8_t KICK[5] = { 0, -1, 1, -2, 2 };
	uint8_t r = (uint8_t)((t->rot + 1u) & 3u);

	if (t->state != TR_RUN || t->kind == TR_O)
		return false;
	for (unsigned i = 0; i < sizeof KICK; i++)
		if (fits(t, t->kind, r, t->x + KICK[i], t->y)) {
			t->x = (int8_t)(t->x + KICK[i]);
			t->rot = r;
			return true;
		}
	return false;
}

static void lock(Tetris *t)
{
	uint16_t m = TR_Shape(t->kind, t->rot);
	uint8_t n = 0;

	for (int r = 0; r < 4; r++)
		for (int c = 0; c < 4; c++)
			if (m & (0x8000u >> (r * 4 + c))) {
				int by = t->y + r;
				if (by < 0) {
					t->state = TR_OVER;   /* locked above the top */
					continue;
				}
				t->cell[by][t->x + c] = (uint8_t)(1u + t->kind);
			}
	/* full rows go, the ones above come down */
	for (int y = TR_H - 1; y >= 0; y--) {
		bool full = true;
		for (int x = 0; x < TR_W; x++)
			if (!t->cell[y][x])
				full = false;
		if (!full)
			continue;
		for (int k = y; k > 0; k--)
			for (int x = 0; x < TR_W; x++)
				t->cell[k][x] = t->cell[k - 1][x];
		for (int x = 0; x < TR_W; x++)
			t->cell[0][x] = 0;
		n++;
		y++;                                  /* the same row again: it now holds the one from above */
	}
	t->cleared = n;
	t->score += (uint32_t)LINE_PTS[n] * (t->level + 1u);
	t->lines = (uint16_t)(t->lines + n);
	t->level = (uint8_t)(t->lines / 10u < 15u ? t->lines / 10u : 15u);
	if (t->score > t->best)
		t->best = t->score;
	if (t->state == TR_RUN)
		spawn(t);
}

uint8_t TR_Fall(Tetris *t, bool soft)
{
	if (t->state != TR_RUN)
		return t->state;
	if (fits(t, t->kind, t->rot, t->x, t->y + 1)) {
		t->y++;
		t->landed = false;
		if (soft)
			t->score++;
	} else if (t->landed || soft)
		lock(t);
	else
		t->landed = true;                     /* one more fall's time to slide it */
	if (t->score > t->best)
		t->best = t->score;
	return t->state;
}

uint8_t TR_Drop(Tetris *t)
{
	if (t->state != TR_RUN)
		return t->state;
	while (fits(t, t->kind, t->rot, t->x, t->y + 1)) {
		t->y++;
		t->score += 2u;
	}
	lock(t);
	return t->state;
}

int TR_GhostY(const Tetris *t)
{
	int y = t->y;
	while (fits(t, t->kind, t->rot, t->x, y + 1))
		y++;
	return y;
}
