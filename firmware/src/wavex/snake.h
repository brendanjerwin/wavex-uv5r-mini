/* WaveX Mini / wavexradio.com: SNAKE, a game in GAMES (0.1.2). This part is the game itself: the board, the moves, the
 * food; games.c times the steps, reads the keys and draws. Our own code; no hardware here (host-tested). */
#ifndef WAVEX_SNAKE_H
#define WAVEX_SNAKE_H

#include <stdbool.h>
#include <stdint.h>

#define SN_W   24u               /* the board, cells */
#define SN_H   16u
#define SN_MAX (SN_W * SN_H)
enum { SN_UP = 0, SN_RIGHT, SN_DOWN, SN_LEFT };
enum { SN_READY = 0, SN_RUN, SN_PAUSE, SN_OVER };

typedef struct {
	uint8_t  x[SN_MAX], y[SN_MAX];   /* the body, a ring: the head at [head], the tail len - 1 before it */
	uint16_t head, len;
	uint8_t  dir, next;              /* the way it goes, and the way asked for (taken at the next step) */
	uint8_t  fx, fy;                 /* the food */
	uint8_t  state;
	uint16_t score, best;
	uint16_t step_ms;                /* a step's time now: 160 ms, 4 less for each food, down to 70 */
	uint32_t rnd;
} Snake;

void    SNAKE_Start(Snake *s, uint32_t seed);   /* a new game (keeps the best) */
void    SNAKE_Turn(Snake *s, uint8_t dir);      /* never straight back into itself */
uint8_t SNAKE_Step(Snake *s);                   /* one move: SN_RUN, or SN_OVER (a wall, itself, or the board full) */
bool    SNAKE_At(const Snake *s, uint8_t x, uint8_t y);   /* the body is on that cell */

#endif
