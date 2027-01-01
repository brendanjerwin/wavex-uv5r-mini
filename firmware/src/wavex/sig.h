/* WaveX Mini / wavexradio.com: what the signalling apps (sig_*.c) share (sig.c): their settings
 * (kept in the external flash), their working state (the shared scratch block), the radio chip's FSK modem (shared with
 * TEXT), the transmitter (through app.c's data path, so through the transmit gate as PTT), and the screens' parts.
 * Our own code.
 *
 * The modem: an app here that listens with the chip's FSK modem shares it with TEXT. While one of these apps is shown,
 * APPS2_HoldsRadio() is true (SIG_HoldsRadio), so TEXT stops listening in the background (txtradio.c want_listen) and
 * puts its own modem set-up back; only when TEXT says it is idle (TXR_State() == TXR_IDLE: not listening, receiving or
 * sending) does an app here save the modem's registers (TEXT-PROTOCOL.md 2.6: REG_58-5E, 70, 72, and 71 here), set its
 * own up, and on leaving it writes them back (REG_59 with its control bits 15:11 cleared), takes the FSK interrupts out
 * of REG_3F, clears the flags, and the radio's normal receive set-up is done again (APP_Retune). TEXT sets its modem up
 * again when it next listens. */
#ifndef WAVEX_SIG_H
#define WAVEX_SIG_H

#include "wavex/wx.h"
#include "wavex/mdc1200.h"

/* ------------------------------------------------------------------------------------------- an app here */
extern const struct SigApp_s SIG_APP_SIGNALS;   /* sig_signals.c: the DTMF digits and MDC-1200 IDs heard */
extern const struct SigApp_s SIG_APP_DTMF;      /* sig_dtmf.c: the DTMF dialer */
extern const struct SigApp_s SIG_APP_APRS;      /* sig_aprs.c: APRS (0.1.3) */
enum { SIG_OWN_SIGNALS = 1, SIG_OWN_APRS };                   /* the working state's owners (SIG_Mem) */
typedef struct SigApp_s {
	void     (*open)(void);
	void     (*close)(void);
	void     (*tick)(void);                  /* every 10 ms while shown */
	void     (*draw)(void);
	void     (*key)(uint8_t k, bool lng, bool rpt);
	bool     (*hold)(void);                  /* the screen waits now (a packet coming in, a tone being keyed) */
	uint32_t (*where)(void);                 /* for the emulator's tests (ui.c gUiWhere[1]) */
	uint16_t every;                          /* drawn again this often (ms) while shown */
} SigApp;

/* ------------------------------------------------------------------------------------------- the settings
 * Kept in one 4 KB sector of the external flash's apps area, SIG_SECTOR (0x1FC000; TEXT's settings are at 0x1FE000-
 * 0x1FFFFF and the games' scores at 0x1FD000 in the other 0.1.2 branches), as a log of 256-byte records ("WS"): the
 * newest good one counts. Only while every slot there is blank or ours: another firmware's data is never touched, and
 * the settings then last until power-off. Written when an app here is left, never while sending, on an empty battery
 * or without the memory chip. */
#define SIG_SECTOR 0x1FC000u
typedef struct {
	uint8_t mdc_inv;                         /* MDC-1200 decoding: the chip's data inverted (REG_59 bit 10) */
	/* APRS (0.1.3, sig_aprs.c); the call sign is TEXT's (Settings > Text) */
	uint8_t aprs_ssid;                       /* 0-15; 7 by default (a handheld) */
	uint8_t aprs_sym;                        /* APRS_MY_SYM's index */
	uint8_t aprs_pos;                        /* a position set */
	int32_t aprs_lat, aprs_lon;              /* 1/100000 degree */
	char    aprs_cmt[33];                    /* the comment after the position */
	uint8_t aprs_every;                      /* the timed beacon: 0 Off (default), 1 10 min, 2 20 min, 3 30 min */
	uint8_t aprs_band;                       /* 0 144.390 (N. America), 1 144.800 (Europe), 2 145.175 (Australia) */
	uint8_t aprs_path;                       /* 0 WIDE1-1,WIDE2-1  1 WIDE2-1  2 none */
	uint8_t aprs_ack;                        /* acknowledge messages to us by itself: Off by default */
	uint8_t aprs_inv;                        /* the sync word's polarity last found (receive) */
	/* 0.1.4 (0.1.3 test: APRS sent but heard nothing): the chip's modem mode for receive. 0 FFSK 1200/2400 with
	 * its wider filter (default: APRS's 2200 Hz passes it), 1 FFSK 1200/1800 (MDC's, 0.1.3) */
	uint8_t aprs_modem;
	/* 0.1.5 (0.1.4 sheet: "add the ability to change the APRS frequency, regions use different ones; a setting
	 * for how often the beacon goes out"): aprs_band 0-8 a region's frequency, 9 aprs_cfreq (10 Hz units, 2 m only);
	 * aprs_every an index into Off, 2, 5, 10, 15, 20, 30, 60 minutes */
	uint32_t aprs_cfreq;
} SigSet;
extern SigSet gSig;
void SIG_Changed(void);                      /* gSig changed: saved when the app is left */
void SIG_Load(void);                         /* (0.2.0) gSig there without one of these apps open (phlink.c) ... */
void SIG_Keep(void);                         /* ... and saved now */
/* the record (host tests): 0-1 "WS", 2 layout, 3-253 the settings, 254-255 CRC-16/XMODEM of 0-253 */
#define SIG_REC 256u
void SIG_Pack(uint8_t r[SIG_REC], const SigSet *s);
bool SIG_Unpack(const uint8_t r[SIG_REC], SigSet *s);
void SIG_Defaults(SigSet *s);

/* ------------------------------------------------------------------------------------------- working state
 * The shared scratch block (app/scratch.h gScratch, 16 KB "for one job at a time"), from SIG_MEM_OFF: only one app is
 * shown at a time. An app finds what it left there only if no other app used the block since (a checksum taken when
 * it was left); otherwise it starts from zeros. */
#define SIG_MEM_OFF 0x3000u
#define SIG_MEM_LEN 0x0C00u
void *SIG_Mem(uint8_t owner, uint16_t size);  /* at open: the app's block (zeros if it isn't the one it left) */

/* ------------------------------------------------------------------------------------------- the FSK modem */
typedef struct {
	uint16_t r58, r5a, r5b, r5c, r5d, r5e, r70, r71, r72;
	uint16_t r59;                            /* the receive set-up's REG_59 (sync length, preamble); bit 12 added */
} SigModem;
bool SIG_ModemOn(const SigModem *m);         /* every tick while it is wanted: false while TEXT still has it */
void SIG_ModemOff(void);                     /* the registers put back (TEXT-PROTOCOL.md 2.6) */
void SIG_ModemRestart(void);                 /* the FIFO cleared, the flags taken, receiving again */
uint16_t SIG_ModemFlags(void);               /* the FSK flags since the last look (BK4819_INT_FSK_*) */
uint16_t SIG_ModemWord(void);                /* a word of the FIFO (REG_5F): the first byte heard in the high half */
bool SIG_ModemReady(void);

/* ------------------------------------------------------------------------------------------- the transmitter
 * Every transmission of these apps: SIG_TxBegin (app.c's APP_DataTxBegin: the transmit gate, WR_TxRefusal, and PTT's
 * own refusals: the start-up arming, the cable, a flat battery, nothing else sending; then the microphone muted), tone 1
 * on and off with SIG_TxTone, SIG_TxEnd. SIG_TxWatch every tick while keyed says when it must end now: cable bytes, the
 * TX time-out, or app.c ended it itself (the power switch, an empty battery). The rules on top (ham bands only, busy
 * lock, the length) are sigtx.c's; SIG_TxIn fills their inputs from the radio as it is now. */
#include "wavex/sigtx.h"
void        SIG_TxIn(SigTxIn *in, const WxTune *t, uint32_t ms);
const char *SIG_TxBegin(const WxTune *t);   /* 0: keyed on t */
void        SIG_TxTone(uint16_t hz);        /* tone 1 at hz (the first: the tone path on, REG_30 C3FA); 0: silent */
void        SIG_TxEnd(void);
bool        SIG_TxOn(void);
uint32_t    SIG_TxMs(void);                 /* how long it has been keyed */
const char *SIG_TxWatch(void);              /* 0: go on; else why it must end now (the caller ends it, says it) */

/* ------------------------------------------------------------------------------------------- the screens' parts */
#define SIG_LIST_X 3
#define SIG_LIST_Y 31
void SIG_Head(const char *left, const char *state, uint16_t col);   /* the line under the status bar, a hairline */
void SIG_Freq(char *b, uint32_t f10);        /* "146.520" (or "446.00625" off the 5 kHz raster) */
void SIG_Age(char *b, uint32_t ms);          /* "12s", "4m", "2h" */
void SIG_Hex4(char *b, uint16_t v);
void SIG_Empty(uint8_t icon, uint16_t col, const char *l1, const char *l2, const char *l3);
int  SIG_Digit(uint8_t k);                   /* 0-9 for a digit key, else -1 */

/* the line editor of these apps (Mtap, mtap.h): while it is open, it has the app's keys and screen (the app's tick
 * goes on); MENU saves into buf and calls done, EXIT leaves buf as it was */
enum { SED_TEXT = 0, SED_CALL, SED_NUM };	/* SED_NUM (0.1.5): starts on digits */
void SIG_EdOpen(const char *title, char *buf, uint8_t max, uint8_t kind, const char *note, void (*done)(void));
bool SIG_EdOn(void);

#endif
