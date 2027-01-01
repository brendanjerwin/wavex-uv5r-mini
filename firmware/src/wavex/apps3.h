/* WaveX Mini / wavexradio.com: the apps of 0.1.2, each in its own file, and what they share. Our own code.
 *   GAMES (games.c): Snake, Tetris, 2048 ... in one app: open it, pick a game.
 *   COUNTER (counter.c, fcount.c): a nearby radio's frequency and tone, copied to the VFO or saved as a channel.
 *   LISTS (lists.c): receive presets to tune the VFO from (marine by channel number, weather, air, the ISS, CB ...).
 *   CLOCK (clock.c, clockw.c): a stopwatch and a timer that can repeat (the 10-minute ID reminder); they count on
 *   while other screens show, the timer beeps through the DAC (snd.c) wherever you are.
 *   FOX (fox.c): a fox-hunt meter: the level big, its peak and trend, a pitch or clicks through the DAC, an attenuator.
 * None of them transmits. apps.c hands them their screens (APPS3_*), ui.c puts them on the grid. */
#ifndef WAVEX_APPS3_H
#define WAVEX_APPS3_H

#include "wavex/wx.h"
#include "wavex/fcount.h"
#include "store/channels.h"

/* ------------------------------------------------------------------------------------------- the dispatch (apps3.c) */
enum {
	A3_RADIO = 1,          /* it moves the receiver: no dual watch, no TEXT listening, no RECENT log (APPS2_HoldsRadio) */
};
typedef struct {
	uint8_t  scr;          /* Screen_t */
	uint8_t  flags;
	uint16_t every;        /* ms between redraws while open (0: when something changes, and every 250 ms) */
	void (*open)(void);
	void (*close)(void);
	void (*draw)(void);
	void (*key)(uint8_t k, bool lng, bool rpt);
	void (*tick)(void);    /* every 10 ms while shown */
} A3App;

/* the apps (each file's) */
extern const A3App A3_GAMES, A3_SNAKE, A3_TETRIS, A3_2048, A3_COUNTER, A3_LISTS, A3_CLOCK, A3_FOX;
void CLOCK_Background(void);                     /* clock.c: the timer, every 10 ms (APPS3_Background) */

/* ------------------------------------------------------------------------------------------- working memory
 * The apps' state lives in the shared scratch block (app/scratch.h gScratch, 16 KB "for one job at a time"), not in
 * RAM of their own: only the app shown runs. Each one has its place in the top half (A3Mem below; others may use the
 * bottom from its start). When an app closes, a sum of its place is taken; when it opens again and the sum still
 * matches, nothing else used that RAM meanwhile and its state is still good (a paused game goes on); otherwise it
 * starts afresh. */
#define A3_MEM_OFF 0x2000u
enum { A3M_SNAKE = 0, A3M_TETRIS, A3M_2048, A3M_TOOL, A3M_COUNT };
void *A3_Mem(uint8_t owner, bool *kept);         /* the place of owner; *kept: it is as owner left it */
void  A3_MemDone(uint8_t owner);                 /* closing: its sum, for A3_Mem next time */

/* (0.2.0) the frequency counter and the tone scan on the chip (counter.c), for COUNTER and CAN'T TALK? (match.c) */
void  FCD_Start(FCount *c);                      /* look again, from the start */
bool  FCD_Tick(FCount *c);                       /* every 10 ms; true: the tone is settled (or there is none) */
void  FCD_Stop(void);

/* ------------------------------------------------------------------------------------------- shared helpers */
int   A3_Digit(uint8_t key);                     /* 0-9, or -1 */
void  A3_Box(const char *title, const char *line, uint16_t tc);   /* a game's message box over the middle */
/* the shown side's VFO to f, simplex, tone (radio/tones.h, 0: none) both ways, narrow 0 / 1 (-1: as it was); home shows
 * it. What it may send is the transmit gate's to say, as always. */
enum { A3T_RX = 1, A3T_AM = 2 };                 /* receive only there (LISTS' receive-only presets); heard in AM */
void  A3_TuneVfo(uint32_t f, uint16_t tone, int narrow, uint8_t how);
/* c into the first channel slot that is wholly blank (programmed only, no erase: no other channel is touched), as the
 * Finder's MENU does: 0, or why not (*slot: where) */
const char *A3_SaveChannel(const Channel_t *c, uint16_t *slot);
void  A3_SaveNote(const Channel_t *c);           /* the same, said in the island ("Saved to CH 012", or why not) */
/* a game's top line (baseline 23): its name on the left, the score in the middle, "Best n" on the right; with big
 * numbers the name goes, then the smaller font, so nothing ever runs into anything else */
void  A3_Head(const char *name, uint16_t col, uint32_t score, uint32_t best);

#endif
