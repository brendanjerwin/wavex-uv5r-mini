/* WaveX Mini / wavexradio.com: 2048, the game itself (g2048.h). Our own code. */
#include "wavex/g2048.h"

static uint32_t rnd(G2048 *g)                /* xorshift32 */
{
	uint32_t x = g->rnd ? g->rnd : 0x9E3779B9u;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	g->rnd = x;
	return x;
}

static void add_tile(G2048 *g)               /* a 2 (nine times in ten) or a 4 on an empty cell */
{
	uint8_t n = 0, k;
	for (int i = 0; i < 16; i++)
		if (!g->v[i / 4][i % 4])
			n++;
	if (!n)
		return;
	k = (uint8_t)(rnd(g) % n);
	for (int i = 0; i < 16; i++)
		if (!g->v[i / 4][i % 4] && !k--) {
			g->v[i / 4][i % 4] = rnd(g) % 10u ? 1u : 2u;
			g->nr = (uint8_t)(i / 4);
			g->nc = (uint8_t)(i % 4);
			if (g->v[i / 4][i % 4] > g->top)
				g->top = g->v[i / 4][i % 4];
			return;
		}
}

void G4_Start(G2048 *g, uint32_t seed)
{
	uint32_t best = g->best;

	for (unsigned i = 0; i < sizeof *g; i++)
		((uint8_t *)g)[i] = 0;
	g->best = best;
	g->rnd = seed ? seed : 1u;
	g->state = G4_RUN;
	add_tile(g);
	add_tile(g);
}

/* the cell at step i (0-3) of line l, walking against the slide: step 0 is the edge the tiles slide to */
static uint8_t *at(G2048 *g, uint8_t dir, int l, int i)
{
	switch (dir) {
	case G4_UP:    return &g->v[i][l];
	case G4_DOWN:  return &g->v[3 - i][l];
	case G4_LEFT:  return &g->v[l][i];
	default:       return &g->v[l][3 - i];
	}
}

bool G4_Move(G2048 *g, uint8_t dir)
{
	bool moved = false;

	if (g->state != G4_RUN)
		return false;
	for (int l = 0; l < 4; l++) {
		uint8_t out[4] = { 0 }, n = 0;
		bool merged = false;                     /* the last tile out came from a merge: it takes no other */
		for (int i = 0; i < 4; i++) {
			uint8_t v = *at(g, dir, l, i);
			if (!v)
				continue;
			if (n && out[n - 1] == v && !merged) {
				out[n - 1]++;
				g->score += 1u << out[n - 1];
				if (out[n - 1] > g->top)
					g->top = out[n - 1];
				if (out[n - 1] >= 11u)
					g->won = true;
				merged = true;
			} else {
				out[n++] = v;
				merged = false;
			}
		}
		for (int i = 0; i < 4; i++) {
			uint8_t *c = at(g, dir, l, i);
			if (*c != out[i]) {
				*c = out[i];
				moved = true;
			}
		}
	}
	if (g->score > g->best)
		g->best = g->score;
	if (moved)
		add_tile(g);
	if (!G4_CanMove(g))
		g->state = G4_OVER;
	return moved;
}

bool G4_CanMove(const G2048 *g)
{
	for (int r = 0; r < 4; r++)
		for (int c = 0; c < 4; c++) {
			uint8_t v = g->v[r][c];
			if (!v || (c < 3 && g->v[r][c + 1] == v) || (r < 3 && g->v[r + 1][c] == v))
				return true;
		}
	return false;
}
