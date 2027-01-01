/* WaveX Mini / wavexradio.com: SNAKE, the game itself (snake.h). Our own code. */
#include "wavex/snake.h"

static uint32_t rnd(Snake *s)
{
	uint32_t x = s->rnd ? s->rnd : 0x9E3779B9u;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	s->rnd = x;
	return x;
}

bool SNAKE_At(const Snake *s, uint8_t x, uint8_t y)
{
	for (uint16_t i = 0; i < s->len; i++) {
		uint16_t k = (uint16_t)((s->head + SN_MAX - i) % SN_MAX);
		if (s->x[k] == x && s->y[k] == y)
			return true;
	}
	return false;
}

/* food on a free cell: a few random tries, then the first free one; false: the board is full */
static bool food(Snake *s)
{
	for (int t = 0; t < 64; t++) {
		uint8_t x = (uint8_t)(rnd(s) % SN_W), y = (uint8_t)(rnd(s) % SN_H);
		if (!SNAKE_At(s, x, y)) {
			s->fx = x;
			s->fy = y;
			return true;
		}
	}
	for (uint8_t y = 0; y < SN_H; y++)
		for (uint8_t x = 0; x < SN_W; x++)
			if (!SNAKE_At(s, x, y)) {
				s->fx = x;
				s->fy = y;
				return true;
			}
	return false;
}

void SNAKE_Start(Snake *s, uint32_t seed)
{
	uint16_t best = s->best;

	s->rnd = seed | 1u;
	s->len = 3;
	s->head = 2;
	for (uint8_t i = 0; i < 3; i++) {             /* three cells in the middle, going right */
		s->x[i] = (uint8_t)(SN_W / 2u - 2u + i);
		s->y[i] = (uint8_t)(SN_H / 2u);
	}
	s->dir = s->next = SN_RIGHT;
	s->score = 0;
	s->best = best;
	s->step_ms = 160;
	s->state = SN_RUN;
	food(s);
}

void SNAKE_Turn(Snake *s, uint8_t dir)
{
	if (dir <= SN_LEFT && dir != (uint8_t)((s->dir + 2u) & 3u))
		s->next = dir;
}

uint8_t SNAKE_Step(Snake *s)
{
	int nx, ny;
	bool eat;
	uint16_t h;

	if (s->state != SN_RUN)
		return s->state;
	s->dir = s->next;
	nx = s->x[s->head] + (s->dir == SN_RIGHT) - (s->dir == SN_LEFT);
	ny = s->y[s->head] + (s->dir == SN_DOWN) - (s->dir == SN_UP);
	eat = nx == s->fx && ny == s->fy;
	if (nx < 0 || ny < 0 || nx >= (int)SN_W || ny >= (int)SN_H)
		goto over;
	/* itself: the tail's cell is free this step unless it eats (the tail stays then) */
	for (uint16_t i = 0; i < s->len - (eat ? 0u : 1u); i++) {
		uint16_t k = (uint16_t)((s->head + SN_MAX - i) % SN_MAX);
		if (s->x[k] == nx && s->y[k] == ny)
			goto over;
	}
	h = (uint16_t)((s->head + 1u) % SN_MAX);
	s->x[h] = (uint8_t)nx;
	s->y[h] = (uint8_t)ny;
	s->head = h;
	if (eat) {
		s->len++;
		s->score++;
		if (s->step_ms > 74u)
			s->step_ms = (uint16_t)(s->step_ms - 4u);
		if (s->len >= SN_MAX || !food(s))
			goto over;                            /* the whole board: that's a win, and the end */
	}
	return SN_RUN;
over:
	s->state = SN_OVER;
	if (s->score > s->best)
		s->best = s->score;
	return SN_OVER;
}
