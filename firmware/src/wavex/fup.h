/* WaveX Mini / wavexradio.com: FAST UPDATE (0.2.7): a radio that already runs WaveX takes the next WaveX over the
 * programming cable at 115200, about a minute instead of ten, and puts it in by itself. Our own code.
 *
 *   1. prog.c's session, area 12 of the 'X' commands (proglink.c, docs/CPS-LINK.md): the new system, the part from
 *      0x01E06000 on, goes into free places of the external flash (FUP_At). Nothing the radio runs from is touched.
 *   2. The commit checks all of it (both CRC-32s, its header, this kind of radio, its two parts).
 *   3. When the session ends the radio restarts, and before anything else is switched on (main.c, FUP_Boot) the updater
 *      goes to RAM and runs there: nothing runs from the flash that is being written, no
 *      interrupt is on and nothing else writes into RAM. One try for each commit: its mark is used up first. It puts itself in the system's first sector, so a power cut
 *      from there on carries on by itself at the next power-on; then every other sector, each read back; the new first
 *      sector last, its magic word at the very end; then it restarts the radio.
 *
 * The core (Open UV-5R Mini's, below 0x01E06000: the cable update mode with PTT-A + the FM key) is never written: neither
 * here nor in the blob can an address under the system come out of a sector number. Nor is anything past the app slot
 * (JieLi's own store), nor the calibration (external flash 0xF000). */
#ifndef WAVEX_FUP_H
#define WAVEX_FUP_H

#include <stdbool.h>
#include <stdint.h>

#define FUP_SYSTEM   0x01E06000u         /* module/map.h MAP_SYSTEM */
#define FUP_END      0x01E77000u         /* MAP_END: the end of the app slot */
#define FUP_FLASH(x) ((x) - 0x01E00000u + 0x4000u)   /* MAP_FL: where the flash chip has it */
#define FUP_SECTOR   0x1000u
#define FUP_MAX      (FUP_END - FUP_SYSTEM)          /* 0x71000: 113 sectors */
#define FUP_TAIL     16u                 /* the last: "WXUP", the system's length, its CRC-32, the updater's CRC-32 */
#define FUP_TAIL_MAGIC 0x50555857u       /* "WXUP" */

/* where it waits in the external flash: three places WaveX uses for nothing else (ext.h has the map) */
#define FUP_TOTAL(len) ((len) + FUP_SECTOR + FUP_TAIL)

#define FUP_X1       0x0C9000u           /* after the power-on picture and the font sector, to the pictures */
#define FUP_X1_LEN   0x37000u
#define FUP_X2       0x174000u           /* after the four pictures, to TIME MACHINE's store */
#define FUP_X2_LEN   0x0C000u
#define FUP_X3       0x1C0000u           /* after TIME MACHINE's store, to the settings' log (0x1F9000) */
#define FUP_X3_LEN   0x39000u
#define FUP_BATT     20u                 /* percent: below it a fast update isn't taken */
#define FUP_ROOM     (FUP_X1_LEN + FUP_X2_LEN + FUP_X3_LEN)
#define FUP_MARK_AT  (FUP_X3 + FUP_X3_LEN - FUP_SECTOR)   /* the room's last sector, never reached by a system: the mark: */
#define FUP_MARK     0x4F475857u         /* "WXGO", the total, "WXGO" ^ the total, FFFFFFFF until it has been tried */

static inline uint32_t FUP_At(uint32_t off)
{
	if (off < FUP_X1_LEN)
		return FUP_X1 + off;
	off -= FUP_X1_LEN;
	return off < FUP_X2_LEN ? FUP_X2 + off : FUP_X3 + (off - FUP_X2_LEN);
}

/* the updater's sector: a system header the core takes (entry in the flash at +0x80), then this at +0x40 */
typedef struct {
	uint32_t magic;                      /* FUP_JOB */
	uint32_t len, crc;                   /* the new system's */
	uint32_t check;                      /* magic ^ len ^ crc ^ FUP_JOB_KEY */
} FupJob;
#define FUP_JOB      0x424F4A57u         /* "WJOB" */
#define FUP_JOB_KEY  0x5A17C0DEu
#define FUP_JOB_AT   0x40u
#define FUP_RAM      0x1000u             /* it runs at 0x02000000 + this (as every RAM code here) */
#define FUP_RUN      0xC0u               /* its entry in RAM; r0: 0 from the running system, 1 at power-on */

uint32_t FUP_Crc32(uint32_t crc, const uint8_t *p, uint32_t n);
bool     FUP_Begin(void);                /* a new one comes: an old mark goes */
bool     FUP_Commit(uint32_t total);     /* what waits is whole and is a system for this radio: marked, tried at the restart */
bool     FUP_Ready(void);                /* committed since power-on */
void     FUP_Restart(void);              /* does not return */
void     FUP_Boot(void);                 /* main.c, first of all: returns when nothing waits */
void     FUP_Go(void);                   /* fup.c's own; the PC tests have theirs */

#endif
