/* WaveX Mini / wavexradio.com: what the apps keep over a power-off: the games' best scores (0.1.2). Our own code.
 *
 * One 4 KB sector of the external flash's apps area, KEEP_SECTOR (0x1FD000; Text's settings are at 0x1FE000-0x1FFFFF,
 * a TIME MACHINE recording at 0x180000-0x1BFFFF), a log of 32-byte records: the newest good one counts; a full sector
 * is erased and the log starts again. Used only while every slot of the sector is blank or ours ("WG"): another
 * firmware's data there is never touched, and the scores then last until power-off. Nothing is written on an empty
 * battery, while transmitting, or without the memory chip. The record's layout and the rules are host-tested
 * (tests/host/tools_host.c, with a made-up flash). */
#ifndef WAVEX_KEEP_H
#define WAVEX_KEEP_H

#include <stdbool.h>
#include <stdint.h>

#define KEEP_SECTOR 0x1FD000u
#define KEEP_REC    32u
#define KEEP_SLOTS  (4096u / KEEP_REC)
#define KEEP_GAMES  8u                 /* the best score of each game (games.c GM_*), room for those to come */

typedef struct {
	uint32_t best[KEEP_GAMES];
} Keep;

extern Keep gKeep;

void KEEP_Load(void);                  /* at the first use: the newest good record of ours, or zeros */
bool KEEP_Save(void);                  /* gKeep as a new record; false: not now (later) or never (not ours) */
bool KEEP_Ours(void);                  /* the sector can be written (blank or ours) */

/* the record (host tests): 0-1 "WG", 2 layout, 3 0, 4-35 ... see keep.c */
void KEEP_Pack(uint8_t r[KEEP_REC], const Keep *k);
bool KEEP_Unpack(const uint8_t r[KEEP_REC], Keep *k);   /* false: not a good record of ours */

#endif
