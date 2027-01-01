/* WaveX Mini / wavexradio.com: CLOCK's stopwatch and countdown timer (clock.c draws them). The radio has no clock
 * crystal of its own and nothing here is kept over a power-off: they count on SYSTEM_Ms (Timer 2 on the 24 MHz crystal)
 * while the radio is on, and go on counting while another screen is shown. Our own code; no hardware here
 * (host-tested). */
#ifndef WAVEX_CLOCKW_H
#define WAVEX_CLOCKW_H

#include <stdbool.h>
#include <stdint.h>

#define CLK_LAPS   3u
#define CLK_CD_MAX (99u * 60u + 59u)          /* the longest countdown, seconds (99:59) */
#define CLK_ID_S   600u                       /* the ham ID reminder: every 10 minutes */

typedef struct {
	/* the stopwatch */
	bool     sw_run;
	uint32_t sw_t0, sw_acc;                   /* when it last started; what it had counted before that (ms) */
	uint32_t sw_lap_at;                       /* its time at the last lap (ms) */
	uint32_t lap[CLK_LAPS];                   /* the last laps, newest first (ms) */
	uint8_t  laps;                            /* laps so far */
	/* the countdown */
	uint16_t cd_set;                          /* the time set, seconds */
	bool     cd_run, cd_repeat, cd_id;        /* counting; starts again at 0; it is the 10-minute ID reminder */
	uint32_t cd_end;                          /* running: when it reaches 0 (SYSTEM_Ms) */
	uint32_t cd_left;                         /* stopped: what is left (ms) */
	uint16_t rings;                           /* times it reached 0 */
} ClockW;

void     CLK_Init(ClockW *c);
uint32_t CLK_SwMs(const ClockW *c, uint32_t now);
void     CLK_SwStartStop(ClockW *c, uint32_t now);
void     CLK_SwLapReset(ClockW *c, uint32_t now);      /* running: a lap; stopped: back to 0 */
uint32_t CLK_CdLeftMs(const ClockW *c, uint32_t now);
void     CLK_CdSet(ClockW *c, uint16_t secs, bool repeat, bool id);   /* stopped, full */
void     CLK_CdStartStop(ClockW *c, uint32_t now);     /* with nothing left: from the time set again */
void     CLK_CdReset(ClockW *c);                       /* stopped, back to the time set */
bool     CLK_CdTick(ClockW *c, uint32_t now);          /* true: it reached 0 now (repeat: counting again from the set) */
uint16_t CLK_Typed(uint16_t secs_so_far, uint8_t digit);   /* a digit typed in from the right: 1 0 0 is 1:00 */
char    *CLK_Fmt(char *b, uint32_t ms, bool hundredths);   /* the stopwatch: "12:34.56", "1:02:03.4"; the timer: "10:00", "60:00" */

#endif
