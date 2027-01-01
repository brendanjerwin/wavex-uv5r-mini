/* WaveX Mini / wavexradio.com: writing a sector so that a power cut leaves the old one or the new one, never half of
 * each (a journal), and the one function every channel record the radio itself saves goes through. Our own code; the
 * rules are host-tested with a power cut at every erase and program (tests/host/zones_host.c) and in the emulator
 * (tests/s_zcut*.txt).
 *
 * Only two kinds of sector are ever written here: a channel sector (0x0000-0x7FFF, 128 records each; the other 127
 * are copied as they are) and the zone table (0xC000, store: zone.h). Never the calibration (0xF000), the settings
 * logs, the DTMF block, nor anything at or above 0xD000 but the journal's own two sectors; never on an empty battery,
 * while the radio sends, or without the memory chip.
 *
 * The journal: two sectors of the external flash's apps area (Open UV-5R Mini's area, blank on stock radios; WaveX
 * keeps Text at 0x1FE000-0x1FFFFF, the games at 0x1FD000, the signalling apps at 0x1FC000):
 *   XJ_LOG   0x1FA000  64 slots of 64 bytes: slot 0 claims the two sectors ("WXJC"), then one record a write ("WXJ1":
 *                      the sector it is for, the CRC-32 of its new and old contents, a CRC-16 of the record, a byte
 *                      that is 0xFF until the write is done and 0x00 after)
 *   XJ_IMAGE 0x1FB000  the new contents of the sector being written, whole
 * A write: the new contents into XJ_IMAGE (read back), its record (pending), then the sector itself erased and written
 * (its first page last), read back, and the record marked done. At start-up a pending record is finished from the
 * image (XJ_Recover): the sector ends up new. A cut before the record is complete leaves the sector untouched: old.
 * The two sectors are used only while both are blank or claimed by WaveX; anything else there (another firmware's
 * data) is never erased unless the user says so on the screen (XJ_Take). */
#ifndef WAVEX_WXJ_H
#define WAVEX_WXJ_H

#include <stdbool.h>
#include <stdint.h>

#define XJ_LOG      0x1FA000u
#define XJ_IMAGE    0x1FB000u
#define XJ_SECTOR   0x1000u
#define XJ_SLOT     64u
#define XJ_SLOTS    (XJ_SECTOR / XJ_SLOT)
#define XJ_ZONES_AT 0xC000u              /* the zone table's sector (driver/extflash.h EXTFLASH_ZONES_LO) */

enum { XJ_OK = 0, XJ_NOCHIP, XJ_BATTERY, XJ_SENDING, XJ_FOREIGN, XJ_TARGET, XJ_FAILED };
enum { XJO_FREE = 0, XJO_OURS, XJO_FOREIGN };

/* The 4 KB img into the sector at target (a channel sector or the zone table), journaled. XJ_OK when it is there. */
int     XJ_Write(uint32_t target, const uint8_t *img);
/* A write a power cut stopped: finished now (at start-up, and before every write). XJ_OK if nothing is left. */
int     XJ_Recover(void);
bool    XJ_Pending(void);
uint8_t XJ_Owner(void);                  /* the two sectors: free, ours, or holding something else */
int     XJ_Take(void);                   /* the user said erase: both erased and claimed (XJ_OK) */
/* THE way the radio saves a channel record: slot n (0-998) to these 32 bytes (0xFF x 32 empties it), the other
 * records of its sector as they are. Uses the shared scratch block (app/scratch.h) for the sector. */
int     XJ_PutRecord(uint16_t n, const uint8_t rec[32]);
const char *XJ_Why(int err);             /* for a note on the screen */
uint32_t XJ_Crc32(uint32_t crc, const uint8_t *p, uint32_t n);

#endif
