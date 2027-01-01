/* WaveX Mini / wavexradio.com: one channel record (the stock 32 bytes, store/channels.h) as the channel editor sees it,
 * and what typing into the editor's rows means. Our own code; no hardware here (host-tested: tests/host/zones_host.c).
 *
 * A record changes only where a field was edited: every byte of a field left alone stays as it was read, so a record
 * that CHIRP, Codeplug Studio or the channel manager wrote keeps their padding and raw forms (TX 00 00 00 00 for
 * simplex, tone 0xFFFF, power 2 or 3, a name padded with spaces) and the bytes WaveX doesn't model (signal code, PTT-ID,
 * scramble, RX DTMF, FHSS, the unnamed bits, Open UV-5R Mini's bytes 16-19). An edited field is written as stock and
 * CHIRP's UV-5R Mini driver keep it:
 *   0-3 RX, 4-7 TX: little-endian BCD in 10 Hz (TX FF FF FF FF: receive only)
 *   8-9 RX tone, 10-11 TX tone: u16 little-endian (radio/tones.h: 0 none, 1-105 DCS normal, 106-210 DCS inverted,
 *       600 and up CTCSS in 0.1 Hz)
 *   14 bits 0-1: 0 High, 1 Low
 *   15 bit 6: narrow (CHIRP's "wide" bit, 1 = NFM); bit 3: busy lock (CHIRP's bcl); bit 2: scan (1 = in the scan)
 *   20-31 the name, ASCII, padded with 0x00 (as store/channels.c CHANNEL_Encode and Codeplug Studio write it)
 * A new record (Save as channel, from the VFO) has every field written and every other byte 0, as CHANNEL_Encode
 * writes one into an empty slot. */
#ifndef WAVEX_CHREC_H
#define WAVEX_CHREC_H

#include <stdbool.h>
#include <stdint.h>

#define CR_SIZE     32u
#define CR_NAME_MAX 12u

typedef struct {
	uint32_t rx, tx;              /* 10 Hz; tx 0: receive only */
	uint16_t rx_tone, tx_tone;    /* radio/tones.h; 0: none */
	bool     low, narrow, scan, bcl;
	char     name[CR_NAME_MAX + 1];
} ChFields;

/* The fields of a record; false if the slot is empty (store/channels.c CHANNEL_Decode's rules). */
bool CR_Read(const uint8_t raw[CR_SIZE], ChFields *f);
/* out = raw with the fields that differ between was and now written (all: every field, for a new record). */
void CR_Write(uint8_t out[CR_SIZE], const uint8_t raw[CR_SIZE], const ChFields *was, const ChFields *now, bool all);
bool CR_Same(const ChFields *a, const ChFields *b);
/* A new channel's record from these fields: zeros, then every field (store/channels.c's CHANNEL_Encode, no old). */
void CR_New(uint8_t out[CR_SIZE], const ChFields *f);

/* ------------------------------------------------------------------------------------------- the limits
 * A channel may hold any frequency the record can (eight BCD digits: up to 999.99999 MHz) that the radio can receive,
 * from 18 MHz; what may be sent is the transmit gate's to say (radio.c), as for every channel. */
#define CR_F_MIN 1800000u               /* 18 MHz */
#define CR_F_MAX 99999999u              /* 999.99999 MHz, the record's eight digits */
bool CR_RxOk(uint32_t f);               /* 18-660 and 840-999.99999 MHz: what the chip receives (as typing on home) */
bool CR_TxOk(uint32_t f);               /* 18-999.99999 MHz: storable (the gate decides what is sent) */
bool CR_NameOk(const char *s);          /* 0-12 printable ASCII characters */
const char *CR_Problem(const ChFields *f);   /* why it can't be saved (0: it can) */

/* ------------------------------------------------------------------------------------------- typing into a row */
/* A frequency typed as on home (0.1.1): the first three digits are MHz; up to six go to the nearer of the 5 and
 * 6.25 kHz grids, seven stay as typed unless a 6.25 kHz point is within 50 Hz. 0 if it isn't one the row takes. */
uint32_t CR_TypedFreq(const char *d, uint8_t n);
/* An offset typed in kHz (1-6 digits: 600 is 0.6 MHz, 5000 is 5 MHz); 10 Hz units, 0 if none. */
uint32_t CR_TypedOffset(const char *d, uint8_t n);
/* A tone typed: a CTCSS tone in tenths or whole Hz (885 = 88.5, 1000 or 100 = 100.0, 67 = 67.0), else a DCS code's
 * three octal digits (023 = D023N), 0 alone is Off. 0xFFFF if it is none of those. */
uint16_t CR_TypedTone(const char *d, uint8_t n);
uint16_t CR_ToneFlip(uint16_t t);       /* a DCS code normal <-> inverted; others as they are */
/* The usual repeater offset where rx is (10 Hz): 600 kHz on 2 m, 1.6 MHz on 1.25 m, 5 MHz on 70 cm and GMRS
 * (2 MHz on 33 cm) */
uint32_t CR_StdOffset(uint32_t rx);
/* The row "Offset": 0 simplex, 1 plus, -1 minus, 2 receive only; and how far */
int8_t   CR_OffsetDir(const ChFields *f, uint32_t *off);
/* Transmit from rx, a direction and an offset (0 if it would leave 18-999.99999 MHz) */
uint32_t CR_TxFrom(uint32_t rx, int8_t dir, uint32_t off);

#endif
