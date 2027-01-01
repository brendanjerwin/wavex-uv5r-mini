/* WaveX Mini / wavexradio.com: MDC-1200 caller IDs (Motorola's 1200-baud signalling on FM voice channels), receive
 * only. Our own code, written from the public descriptions of the format; no other implementation's code is in it, and
 * nothing here touches the hardware (host-tested: tests/host/sig_host.c, and tests/sig_wire.py, a second implementation
 * of the format written from the same descriptions).
 *
 * The format, as the descriptions give it:
 *   On the air: 1200 bit/s MSK on the 1200 and 1800 Hz tones. Each bit goes out as "the same as the bit before" (one
 *   cycle of 1200 Hz) or "changed" (one and a half cycles of 1800 Hz): XOR precoding, so the leader of 0x55 bytes is a
 *   steady 1800 Hz tone.
 *   A burst: the leader, the 40-bit sync 07 09 2A 44 6F (each byte most significant bit first), then a block of 112
 *   bits. The block is 14 bytes taken least significant bit first and interleaved 16 x 7: bit n of the block goes out
 *   at place 16 x (n mod 7) + n / 7.
 *   The block's bytes: op, arg, the unit ID (high byte, then low), the CRC of those four (low byte first), a pad byte,
 *   then 7 bytes of parity: a rate 1/2 systematic convolutional code over the first 7 bytes' 56 bits (least significant
 *   bit of each byte first), parity bit t = bit t ^ bit t-2 ^ bit t-5 ^ bit t-6 (bits before the first are 0).
 *   The CRC: CRC-16/CCITT bit-reversed (polynomial 0x1021 reflected, 0x8408), starting at 0, the result XORed with
 *   0xFFFF (CRC-16/KERMIT, inverted).
 *   Ops 0x35 and 0x55 are followed at once by a second block (no sync between): a call from one unit to another; the
 *   second block's unit ID is the caller's.
 *
 * The radio chip's FSK modem, in its FFSK 1200/1800 mode, turns the tones into bits (1200 Hz = 1: "the same") and finds
 * the sync's last 32 bits as tones (MDC_SYNC_HI / MDC_SYNC_LO); then it hands over the block's 112 bits. MDC_Block
 * undoes the precoding from the sync's last bit, the interleaving, up to two bit errors in each run of the code
 * (majority-logic decoding: the code is self-orthogonal), and checks the CRC. */
#ifndef WAVEX_MDC1200_H
#define WAVEX_MDC1200_H

#include <stdbool.h>
#include <stdint.h>

#define MDC_RAW_LEN   14u          /* a block as the chip gives it: 112 bits */
#define MDC_SYNC_HI   0x7240u      /* the sync's last 32 bits (09 2A 44 6F) as tones, 1 = 1200 Hz: REG_5A, REG_5B */
#define MDC_SYNC_LO   0x99A7u
#define MDC_SYNC_LAST 1u           /* the sync's last data bit (0x6F's least significant bit): the first block's "before" */

typedef struct {
	uint8_t  op, arg;
	uint16_t unit;
	uint8_t  last;                 /* the block's last data bit: the "before" of a second block */
	uint8_t  fixed;                /* bits the code corrected */
	uint8_t  ex[4];                /* the block's first four bytes as they are (a second block: its own meaning) */
} MdcBlock;

/* One block as the chip gave it (time order: raw[0] first, each byte most significant bit first) and the data bit sent
 * before it. inv: the chip's tones the other way round (1800 Hz = 1). true: the CRC is good (b filled in). */
bool        MDC_Block(const uint8_t raw[MDC_RAW_LEN], uint8_t prev, bool inv, MdcBlock *b);
uint16_t    MDC_Crc(const uint8_t *p, unsigned n);
bool        MDC_TwoBlocks(uint8_t op);   /* op 0x35, 0x55: a second block follows */

/* what an op and arg mean, as far as the public lists go; kind for the colour */
enum { MDC_K_ID = 0, MDC_K_EMERG, MDC_K_ACK, MDC_K_CALL, MDC_K_STATUS, MDC_K_OTHER };
const char *MDC_What(uint8_t op, uint8_t arg, uint8_t *kind);

/* the heard list, newest first. A repeat of the same unit, op and arg within MDC_SAME_MS (an emergency goes out three
 * times, a radio sends its ID at the start and end of a transmission) counts on the same line. */
#define MDC_LOG_N   12u
#define MDC_SAME_MS 3000u
typedef struct {
	uint16_t unit, from;           /* from: a call's caller (two blocks); else 0 */
	uint8_t  op, arg, kind, n;     /* n: how many times (to 99) */
	bool     two;                  /* a call: from and unit */
	int8_t   dbm;
	uint32_t ms;                   /* when last heard */
} MdcHeard;
typedef struct {
	MdcHeard e[MDC_LOG_N];
	uint8_t  n;
} MdcLog;
void MDC_LogClear(MdcLog *l);
void MDC_LogAdd(MdcLog *l, const MdcHeard *h);

#endif
