/* WaveX Mini / wavexradio.com: the phone link (0.2.0): Bluetooth on and off (phone.c), and what a phone and the radio say
 * to each other on it (phlink.c, docs/PHONE-LINK.md). Our own code, on Open UV-5R Mini's Bluetooth layer (src/open/bt). */
#ifndef WAVEX_PHONE_H
#define WAVEX_PHONE_H

#include "wavex/ext.h"

/* ------------------------------------------------------------------------------------------- phlink.c: the frames
 * A5 type seq len payload crc(2): the CRC-16/XMODEM of type to payload. phone.c feeds the bytes in and sends what comes out;
 * no hardware here, so the PC tests run the same code (tests/host/phone_host.c). */
#define PHL_START   0xA5u
#define PHL_MAX     240u                 /* the longest payload the radio sends */
#define PHL_IN      96u                  /* and the longest it takes */
enum { PHL_HELLO = 1, PHL_STATUS, PHL_TEXTS, PHL_SEND, PHL_STOP, PHL_QUICK, PHL_QUICKSET, PHL_CALL, PHL_POS, PHL_CLOCK, PHL_TUNE,
       PHL_BEACON, PHL_APRSMSG, PHL_SEEN, PHL_BYE };
#define PHL_ANS     0x80u                /* an answer: the request's type and this */
enum { PHL_EV_STATUS = 0xC2, PHL_EV_TEXT = 0xC3, PHL_EV_APRS = 0xCD };
enum { PHR_OK = 0, PHR_NO, PHR_UNKNOWN, PHR_BAD };

void PHL_Reset(void);                    /* a phone just connected */
bool PHL_Byte(uint8_t c, uint32_t now);  /* a byte from it; true: the programming hello is complete */
void PHL_Tick(uint32_t now);             /* tells it what changed */
const char *PHL_Last(void);              /* what the phone did last, for the screen ("" nothing yet) */
/* given by phone.c (and the host test) */
bool PHONE_Out(const uint8_t *p, uint32_t n);    /* queued, whole or not at all */
uint32_t PHONE_Room(void);

/* ------------------------------------------------------------------------------------------- in others' files */
const char *UI_PhoneTune(uint8_t op, uint32_t v);        /* ui.c. op: PHT_*. 0: done, else why not */
enum { PHT_UP = 0, PHT_DOWN, PHT_FREQ /* 10 Hz */, PHT_SIDE, PHT_CHANNEL /* from 1 */, PHT_MODE };
const char *APRS_Phone(const char *to, const char *text);    /* sig_aprs.c, its screen open: a message, or (to 0) the beacon */
#include "wavex/aprs.h"
const AprsMsg *APRS_PhoneMsg(uint8_t i);                 /* the i-th message kept (0: the oldest), 0: none or not open */
void TXR_Phone(bool on);                 /* txtradio.c: a phone is connected: TEXT listens in the background */
const char *TXR_PhoneSend(const char *text);             /* as from the TEXT app, with all its rules */

#endif
