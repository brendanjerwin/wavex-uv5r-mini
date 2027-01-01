/* WaveX Mini / wavexradio.com: TIME MACHINE's store: the Scope's waterfall rows in the external flash, a ring with
 * erase-ahead, safe against power cuts. Our own code (tmring.c); no screen here (tmach.c).
 *
 * Only 0x180000-0x1BFFFF (256 KB, 64 sectors of 4 KB), and only when that space is blank or carries WaveX's mark:
 *   sector 0     the mark ("WaveX Time machine 1"): written when the space is blank, or after the user agreed to
 *                erase what another firmware left there (Open UV-5R Mini keeps its apps from 0x100000);
 *   sectors 1-63 the ring: each a 64-byte head (magic, its sequence number and its complement, the recording it
 *                belongs to, the plan: centre, span and columns, the time it starts at, the clock time at the
 *                recording's start) and 63 rows of 64 bytes: a commit byte, the time (0.5 s from the sector's
 *                start), the noise floor, a check byte, then up to 120 columns of 4 bits (0: not heard; 1-15: 3 dB
 *                steps over the floor). A Scope with more columns is recorded at 120 (each the strongest of the
 *                columns it covers).
 * A row's body is programmed first, then its commit byte: a row cut short by a power cut is never read (and its check
 * byte catches one damaged). A sector is erased only after its head is made unreadable, so an erase cut short never
 * leaves rows to read. The sector after the one being written is erased ahead. Nothing is written while the
 * battery reads empty. Every erase and program is checked here to be inside the space (and the flash driver's own
 * fence, the apps area, holds besides). */
#ifndef WAVEX_TMRING_H
#define WAVEX_TMRING_H

#include <stdbool.h>
#include <stdint.h>

#define TM_BASE     0x180000u
#define TM_END      0x1C0000u
#define TM_SECTORS  64u
#define TM_ROWS     63u                  /* a sector's rows: slots 1-63 */
#define TM_COLS     120u

enum { TMS_BLANK = 0, TMS_OURS, TMS_FOREIGN };
uint8_t TM_Space(void);                  /* what the space holds (reads all of it unless the mark is there) */
bool    TM_Wipe(uint8_t sector);         /* the user agreed: erase sector 0-63 of the space (false: not now / failed) */
bool    TM_Claim(void);                  /* the mark, into a blank sector 0 */

/* recording: rows come from the Scope (each sweep); a plan change or a full sector opens the next sector */
bool     TM_Start(uint32_t now_ms, uint32_t clock_s);   /* clock_s: the local time of day, 0xFFFFFFFF unknown */
bool     TM_Row(const uint8_t *lvl, uint8_t cols, uint8_t floor, uint32_t center, uint32_t span, uint32_t now_ms);
void     TM_Stop(void);
bool     TM_Recording(void);
uint32_t TM_RecMs(uint32_t now_ms);      /* how long it has recorded */
uint16_t TM_Rows(void);                  /* rows this recording */
const char *TM_Why(void);                /* why recording stopped by itself (0: it didn't) */

/* reading */
typedef struct {
	bool     ok;
	uint8_t  rows, cols;                 /* rows committed; columns a row */
	uint16_t rec;
	uint32_t seq, center, span, base, clock;   /* base: 0.5 s from the recording's start */
} TmSec;
void TM_ReadSectors(TmSec *t);           /* t[1..63] */
/* a row: its levels (dBm + 160, 0 not heard; the sector's columns), its time (0.5 s from its sector's start) and noise
 * floor (floor may be 0); false: not a good one */
bool TM_ReadRow(uint8_t sec, uint8_t slot, uint8_t *lvl, uint8_t *t, uint8_t *floor);

/* the row's coding (tests) */
void TM_Pack(uint8_t *rec, const uint8_t *lvl, uint8_t floor, uint8_t t);
bool TM_Unpack(const uint8_t *rec, uint8_t *lvl, uint8_t *t, uint8_t *floor);

#endif
