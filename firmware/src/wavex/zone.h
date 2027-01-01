/* WaveX Mini / wavexradio.com: zones, named sets of the radio's channels (a channel may be in several), read and
 * written on the radio. Our own code; host-tested (tests/host/zones_host.c) against the format's published vectors.
 *
 * The table is MM9PDY's MMZ1 version 1, the one Codeplug Studio writes for the MM9PDY Mini firmware and Open UV-5R
 * Mini reads (its store/zones.h), in the sector the external flash driver keeps for it (driver/extflash.h
 * EXTFLASH_ZONES_LO, 0xC000-0xCFFF). So a table made in Codeplug Studio or Open's web CPS works here, one made here
 * works there, and the radio can go to either firmware and back with its zones:
 *   0xC000  64 bytes: "MMZ1", version 1, the zone count (0-24), flags 0, 0, u16 999 (the slot count), zeros, and at 62
 *           a CRC-16/XMODEM over bytes 0-61, the names and the bitmaps of the zones counted
 *   0xC200  16 bytes a zone: 12 of name (1-12 printable ASCII, zero padded), u16 its member count, 0, 0
 *   0xC400  128 bytes a zone: bit n & 7 of byte n >> 3 is channel n (0-based); bits from 999 on are 0
 *   0xC040-0xC1FF and 0xC380-0xC3FF: Codeplug Studio's scan sets (MMZS v1, "Scan in this zone") and zone order
 *           (MMZO v1), stamped with the table's generation (its CRC, 0 -> 1, 0xFFFF -> 0xFFFE)
 * WaveX reads the scan sets for a zone's scan; it doesn't use the zone order (Up / Down go in channel order, as Open
 * UV-5R Mini). A table WaveX writes keeps the scan sets (a channel added to a zone scans; the ones there keep their
 * mark) and leaves the zone order out, as a table from Open's CPS has none: MM9PDY's firmware then goes in channel
 * order. A channel number is a slot (0-998), so a zone points at whatever a slot holds, as on MM9PDY.
 *
 * The sector holds a table, is blank, or holds something else (another firmware's data, a table a cut write left
 * half done): then it is never written unless the user says so on the screen ("MENU erase", ZnEdit.fresh). Every write
 * is journaled (wxj.h): a power cut leaves the old table or the new one. */
#ifndef WAVEX_ZONE_H
#define WAVEX_ZONE_H

#include <stdbool.h>
#include <stdint.h>

#define ZN_ADDR       0xC000u
#define ZN_MAX        24u
#define ZN_NAME_LEN   12u
#define ZN_SLOTS      999u
#define ZN_BITS_LEN   128u
#define ZN_NAMES_OFF  0x200u
#define ZN_BITS_OFF   0x400u
#define ZN_STREAM_LEN 576u            /* the scan-set stream: 0x040-0x1FF, then 0x380-0x3FF */

enum { ZS_NOCHIP = 0, ZS_BLANK, ZS_TABLE, ZS_FOREIGN };
extern uint8_t gZone[2];              /* each side's zone: 0 all channels, else 1 to ZN_Count() */

void     ZN_Check(void);              /* what the sector holds now (start-up, after programming, after a write) */
uint8_t  ZN_State(void);
uint8_t  ZN_Count(void);              /* zones in the table: 0 when there is none */
void     ZN_Name(uint8_t z, char name[ZN_NAME_LEN + 1]);   /* z: 1 to ZN_Count() */
bool     ZN_Has(uint8_t z, uint16_t ch);
void     ZN_Bits(uint8_t z, uint8_t bits[ZN_BITS_LEN]);
uint16_t ZN_Live(uint8_t z);          /* the channels in zone z that hold one (0: all the radio's) */
int      ZN_First(uint8_t z);         /* zone z's first channel that holds one; -1 none */
/* the next (dir 1) or previous (-1) channel from n of side's zone, wrapping; all channels when the side is in none or
 * its zone has no channel left (as Open UV-5R Mini); -1 when there is no channel at all */
int      ZN_Next(uint8_t side, int n, int dir);
/* scan.c: channel ch is in the side's scan. In a zone with Codeplug Studio's scan set: its "Scan in this zone"; else
 * the channel's own scan mark (store/channels.h) */
bool     ZN_InScan(uint8_t side, uint16_t ch);
bool     ZN_HasScanSets(void);
bool     ZN_SectorIsTable(void);      /* the sector in the flash holds a whole MMZ1 table now (wxj.c's recovery) */
/* The shown side into zone z (0: all channels): channel mode, on its channel if that is in the zone, else the zone's
 * first. false (nothing changed) if the zone has no channel that holds one. */
bool     ZN_Use(uint8_t side, uint8_t z);
/* home: the side's zone name when it is shown (channel mode, a zone chosen, Show zone on) */
bool     ZN_Label(uint8_t side, char name[ZN_NAME_LEN + 1]);
bool     ZN_Show(void);
void     ZN_SetShow(bool on);
/* app.c: each side's zone and Show zone, kept in WaveX's settings bytes (gStock.ext: bits 1-5 of bytes 2 and 5, the
 * sides' mode bytes, and bit 1 of byte 8, the side shown; 0 in older records: all channels, shown). ext 0: none. */
void     ZN_Load(const uint8_t *ext);
void     ZN_Save(uint8_t *ext);

/* ------------------------------------------------------------------------------------------- writing */
enum { ZE_NEW = 1, ZE_RENAME, ZE_DELETE, ZE_MEMBERS, ZE_CHANNEL };
enum { ZN_ERR_FOREIGN = 20, ZN_ERR_FULL, ZN_ERR_NAME, ZN_ERR_ZONE };
typedef struct {
	uint8_t        op;             /* ZE_* */
	uint8_t        z;              /* RENAME, DELETE, MEMBERS: the zone (1-based) */
	bool           fresh;          /* the user said "erase": start from an empty table, whatever the sector holds */
	const char    *name;           /* NEW, RENAME: 1-12 printable characters */
	const uint8_t *bits;           /* NEW (0: none), MEMBERS: 128 bytes */
	uint16_t       ch;             /* CHANNEL: channel ch goes into zone k + 1 where bit k of in is set and out of it
	                                * where it is clear, for the zones whose bit is set in mask */
	uint32_t       in, mask;
} ZnEdit;
/* The table with one change, written whole and journaled. Uses the shared scratch block (app/scratch.h). XJ_OK, an
 * XJ_* reason (wxj.h), or ZN_ERR_*. */
int      ZN_Edit(const ZnEdit *e);
const char *ZN_Why(int err);
/* the sector image of the table that edit makes, from the sector old (both 4 KB; host tests): 0, or ZN_ERR_* */
int      ZN_Build(const ZnEdit *e, const uint8_t *old, bool old_table, uint8_t *out, uint8_t *stream);
uint16_t ZN_Crc16(uint16_t crc, const uint8_t *p, uint32_t n);
bool     ZN_ImageOk(const uint8_t *sec, uint8_t *count);   /* a 4 KB sector image: a whole MMZ1 table */

#endif
