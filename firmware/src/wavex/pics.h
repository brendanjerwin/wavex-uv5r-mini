/* WaveX Mini / wavexradio.com: PICTURES (0.2.0): pictures sent by SSTV, and how they are kept. Our own code.
 *
 * FOUR SLOTS in the external flash (the apps area), slot n (0-3) at PIC_BASE + n * PIC_SLOT. The cable and Bluetooth
 * write them as areas 4-7 (docs/CPS-LINK.md has the same table). Numbers are little-endian.
 *
 *   offset 0   the head, 64 bytes (PicHead)
 *   offset 64  the picture just as Robot 36 sends it, 115200 bytes:
 *              Y        240 rows of 320 bytes, top row first, left to right
 *              colour   240 rows of 160 bytes, row n is sent with picture line n:
 *                       even n: R-Y, odd n: B-Y, both averaged over the lines n and n+1 (n even) and over 2 pixels
 *   the rest of the slot (from 115264) isn't used
 *
 * The values are the ones on the air: a byte v is the tone 1500 + v * 800 / 255 Hz. From R, G, B 0-255:
 *   Y   =  16 + ( 65.738 R + 129.057 G +  25.064 B) / 256
 *   R-Y = 128 + (112.439 R -  94.154 G -  18.285 B) / 256
 *   B-Y = 128 + (-37.945 R -  74.494 G + 112.439 B) / 256
 *
 * A slot counts only when head.done is PIC_DONE. The PC sends FF FF FF FF there; the radio writes it itself, last, at
 * the commit, after it checked the head and the CRC (PICS_Commit). A slot being written was erased first, so a
 * transfer cut off leaves an empty slot, never half a picture. */
#ifndef WAVEX_PICS_H
#define WAVEX_PICS_H

#include <stdbool.h>
#include <stdint.h>

#define PIC_BASE     0x100000u
#define PIC_SLOT     0x1D000u
#define PIC_SLOTS    4u
#define PIC_W        320u
#define PIC_H        240u
#define PIC_CW       160u                    /* a colour row */
#define PIC_LEN      115200u                 /* 320 * 240 + 160 * 240 */
#define PIC_DATA     64u                     /* where the picture starts in a slot */
#define PIC_MAGIC    0x43505857u             /* "WXPC" */
#define PIC_DONE     0x454E4F44u             /* "DONE" */
#define PIC_FMT_R36  1u

typedef struct {
	uint32_t magic;      /*  0 PIC_MAGIC */
	uint8_t  ver;        /*  4 1 */
	uint8_t  fmt;        /*  5 PIC_FMT_R36 */
	uint16_t res6;       /*  6 0 */
	uint16_t w, h;       /*  8 320, 240 */
	uint32_t len;        /* 12 PIC_LEN */
	uint32_t crc;        /* 16 CRC-32 (as in ZIP: EXT_Crc32) of the PIC_LEN bytes of the picture */
	char     name[24];   /* 20 printable ASCII, padded with 0 */
	uint8_t  res44[16];  /* 44 0 */
	uint32_t done;       /* 60 FF FF FF FF from the PC; PIC_DONE once the radio has checked it all */
} PicHead;
_Static_assert(sizeof(PicHead) == 64, "the head is 64 bytes");

/* for the cable and Bluetooth (areas 4-7) */
bool PICS_Head(uint8_t slot, PicHead *h);    /* a complete picture there? its head in h (name with a 0 at its end) */
bool PICS_Commit(uint8_t slot);              /* checks the head and the CRC (about 0.3 s), then marks it complete;
                                              * false: refused, the slot stays empty. True at once if it was complete */
bool PICS_Busy(void);                        /* a picture is on the air: nothing may be written now */

#endif
