/* WaveX Mini / wavexradio.com: TETRIS, a game in GAMES (games.c). This part is the game itself: the well, the pieces,
 * the turns, the lines and the score; games.c times the falls, reads the keys and draws. Our own code; no hardware here
 * (host-tested). */
#ifndef WAVEX_TETRIS_H
#define WAVEX_TETRIS_H

#include <stdbool.h>
#include <stdint.h>

#define TR_W 10                  /* the well, cells */
#define TR_H 20
enum { TR_I = 0, TR_O, TR_T, TR_S, TR_Z, TR_J, TR_L, TR_KINDS };
enum { TR_READY = 0, TR_RUN, TR_PAUSE, TR_OVER };

typedef struct {
	uint8_t  cell[TR_H][TR_W];   /* 0 empty, else 1 + the kind of the piece that left it there (its colour) */
	uint8_t  kind, rot, next;    /* the falling piece, its turn (0-3), and the one after it */
	int8_t   x, y;               /* the falling piece's 4 x 4 box: its top left cell (y can be above the well) */
	bool     landed;             /* it lies on something: the next fall locks it (time to slide it first) */
	uint8_t  state;
	uint8_t  level;              /* 0-15: a level every 10 lines */
	uint8_t  cleared;            /* lines the last lock cleared (0-4), for the screen */
	uint16_t lines;
	uint32_t score, best;
	uint8_t  bag[TR_KINDS], bag_n;   /* the next pieces: each of the seven once, shuffled, then again */
	uint32_t rnd;
} Tetris;

void     TR_Start(Tetris *t, uint32_t seed);     /* a new game (keeps the best) */
bool     TR_Move(Tetris *t, int dx);             /* one cell left (-1) or right (+1); false: blocked */
bool     TR_Turn(Tetris *t);                     /* a quarter turn clockwise, moved a cell or two if the wall is there */
uint8_t  TR_Fall(Tetris *t, bool soft);          /* one row down; landed, the next one (or a soft drop) locks it: state */
uint8_t  TR_Drop(Tetris *t);                     /* straight down and locked (two points a row): state */
uint16_t TR_Shape(uint8_t kind, uint8_t rot);    /* the 4 x 4 box: bit 15 its top left, row by row */
bool     TR_PieceAt(const Tetris *t, int x, int y);   /* the falling piece covers that cell */
int      TR_GhostY(const Tetris *t);             /* where a drop would put the piece's box (y) */
uint16_t TR_StepMs(const Tetris *t);             /* the time between falls at this level */

#endif
