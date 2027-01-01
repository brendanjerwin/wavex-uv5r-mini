/* WaveX Mini / wavexradio.com: AX.25 UI frames as APRS sends them on 1200 baud AFSK. Our own code, written from the
 * public descriptions (the AX.25 2.2 specification, the FCS of ISO 13239 / RFC 1662); no hardware here (host-tested:
 * tests/host/sig_host.c, against tests/sig_wire.py, a second implementation written for the tests).
 *
 *   On the air: NRZI (a 0 bit changes the tone, a 1 keeps it; 1200 Hz mark, 2200 Hz space), HDLC flags 0x7E between
 *   frames, a 0 stuffed after five 1s inside a frame, every byte least significant bit first.
 *   A frame: addresses (7 bytes each: six characters shifted left one bit, then an SSID byte; the last address has bit 0
 *   of its SSID byte set), the control byte 0x03 (UI), the PID 0xF0 (no layer 3), the information field, and the FCS:
 *   CRC-16/X.25 (reflected 0x1021, from 0xFFFF, inverted), low byte first.
 *
 * The receiver here takes the bits the radio chip's FSK modem hands over (the tones as bits, most significant bit of
 * each byte first, after the chip found two flags as its sync word) and gives whole frames whose FCS is good. The
 * transmitter gives the bit stream of a frame as tones: leading flags, the frame stuffed, closing flags. */
#ifndef WAVEX_AX25_H
#define WAVEX_AX25_H

#include <stdbool.h>
#include <stdint.h>

#define AX_MAX      332u           /* the longest frame kept: 10 addresses, 256 of information, the FCS */
#define AX_MIN      18u            /* the shortest UI frame: two addresses, control, PID, FCS */
#define AX_ADDR_MAX 10u

uint16_t AX_Fcs(const uint8_t *p, unsigned n);   /* CRC-16/X.25 */

/* the receiver: the chip's bits in, frames out */
typedef struct {
	uint8_t  buf[AX_MAX];
	uint16_t n;                    /* bytes of the frame so far */
	uint8_t  byte, nbits;          /* the byte being built, its bits */
	uint8_t  sr;                   /* the last eight bits, the newest highest (flags, aborts, stuffing) */
	uint8_t  prev;                 /* the last tone (NRZI); 0xFF: none yet */
	bool     in;                   /* between flags (collecting) */
	uint16_t since;                /* bits since the last flag, to give up on noise */
	uint16_t frames, bad;          /* good frames, frames whose FCS failed */
	uint16_t flags;                /* (0.1.6, the modem test) flags found */
} AxRx;
void AX_RxStart(AxRx *r);          /* a new burst: just after the chip's sync (two flags) */
/* one byte from the chip (8 tones, the first heard in the most significant bit); returns the frame's length (FCS
 * left off) when one ended with a good FCS in this byte (in r->buf), else 0 */
uint16_t AX_RxByte(AxRx *r, uint8_t tones);
/* 0.1.7: tones one at a time, from anywhere in a transmission (no flag heard yet): for a chip that samples freely */
void AX_RxFree(AxRx *r);
uint16_t AX_RxTone(AxRx *r, uint8_t tone);
bool AX_RxIdle(const AxRx *r);     /* no flag for a while: the burst is over (or noise) */

/* addresses */
typedef struct {
	char    call[7];               /* up to six characters, no spaces */
	uint8_t ssid;
	bool    h;                     /* the "has been repeated" (digipeaters) or command bit */
} AxAddr;
/* the frame's addresses, control and PID: true for an APRS UI frame (0x03, 0xF0); n: the addresses; info: where the
 * information field starts */
bool AX_Parse(const uint8_t *f, uint16_t len, AxAddr *a, uint8_t *n, uint16_t *info);
void AX_AddrText(char *b, const AxAddr *a);        /* "N0CALL-7" */
bool AX_ParseCall(const char *s, AxAddr *a);       /* "N0CALL-7" or "WIDE2-1": true if it is one */

/* the transmitter: a UI frame from its addresses (destination, source, the path) and its information */
uint16_t AX_Build(uint8_t *f, uint16_t max, const AxAddr *a, uint8_t n, const char *info);   /* with the FCS; 0: too long */
typedef struct {
	const uint8_t *f;
	uint16_t n, i;                 /* the frame, its bytes, the byte now */
	uint8_t  bit, ones, phase;     /* the bit in the byte, 1s in a row, 0 leading flags / 1 the frame / 2 closing / 3 done */
	uint16_t flags, tail;          /* flags left in this phase; closing flags to send */
	uint8_t  tone;                 /* 1 mark (1200 Hz), 0 space (2200 Hz) */
	uint16_t bits;                 /* bits given so far */
} AxTx;
void AX_TxStart(AxTx *t, const uint8_t *f, uint16_t n, uint16_t lead_flags, uint16_t tail_flags);
int  AX_TxNext(AxTx *t);          /* the next bit's tone (1 mark, 0 space), -1 at the end */

#endif
