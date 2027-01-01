/* WaveX Mini / wavexradio.com: 2048, a game in GAMES (games.c). This part is the game itself: the board, the slides
 * and merges, the new tiles, the score; games.c reads the keys and draws. Our own code; no hardware here
 * (host-tested). */
#ifndef WAVEX_G2048_H
#define WAVEX_G2048_H

#include <stdbool.h>
#include <stdint.h>

enum { G4_UP = 0, G4_RIGHT, G4_DOWN, G4_LEFT };
enum { G4_READY = 0, G4_RUN, G4_OVER };

typedef struct {
	uint8_t  v[4][4];            /* [row][column]: 0 empty, else the tile 2^v */
	uint8_t  state;
	uint8_t  top;                /* the largest tile so far (2^top) */
	uint8_t  nr, nc;             /* the tile that came last (shown growing) */
	bool     won;                /* 2048 reached (said once; the game goes on) */
	uint32_t score, best;
	uint32_t rnd;
} G2048;

void G4_Start(G2048 *g, uint32_t seed);       /* a new game: two tiles (keeps the best) */
bool G4_Move(G2048 *g, uint8_t dir);          /* slide: true if anything moved (then a new tile comes); OVER when stuck */
bool G4_CanMove(const G2048 *g);

#endif
