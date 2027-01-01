/* WaveX Mini / wavexradio.com: the newer tool apps, each in its own file, and what they share. Our own code.
 *   SHARE (share.c, qr.c): the shown side's channel or VFO as a QR code that opens wavexradio.com/c with its values.
 *   CHANNEL CHECK (chcheck.c): how busy each channel of a set is and which tones are heard on it; the quietest one
 *     the radio may transmit on, with a standard tone nobody used, tuned with one key or saved as a channel.
 *   DIRECTION (dfind.c): a guided turn with the radio against the body; a polar plot points to the strongest way.
 *   REPEATER CHECK (rptchk.c): what the output shows: how busy, its tone, the tail, how long calls are.
 *   RFI HUNTER (rfi.c): the noise floor on a frequency, clicks on the MCU's DAC that speed up as it rises.
 *   TIME MACHINE (tmach.c, tmring.c): the Scope's waterfall recorded into the external flash and played back.
 *   SAT (sat.c, satdop.c): the FM satellites, and a pass page following one's Doppler shift; PTT talks on its uplink there.
 * Only SAT transmits, and only when PTT is pressed on its pass page, through the transmit gate as from home (app.c
 * asks UQ_Ptt). apps.c hands them their screens (UQ_*), ui.c puts them on the grid. */
#ifndef WAVEX_UNIQ_H
#define WAVEX_UNIQ_H

#include "wavex/wx.h"
#include "store/channels.h"

/* ------------------------------------------------------------------------------------------- the dispatch (uniq.c) */
enum {
	UQ_RADIO = 1,          /* it moves the receiver: no dual watch, no TEXT listening, no RECENT log (APPS2_HoldsRadio) */
	UQ_NOBAR = 2,          /* no status bar while UqApp.nobar() says so (SHARE's code, drawn on the whole screen) */
};
typedef struct {
	uint8_t  scr;          /* Screen_t */
	uint8_t  flags;
	uint16_t every;        /* ms between redraws while open */
	void (*open)(void);
	void (*close)(void);
	void (*draw)(void);
	void (*key)(uint8_t k, bool lng, bool rpt);
	void (*tick)(void);
	bool (*nobar)(void);   /* UQ_NOBAR: now (0: always) */
	bool (*ptt)(void);     /* PTT talks from this screen now (SAT's pass page), on the shown side (0: never) */
} UqApp;

/* apps.c: true when the screen is one of these apps (and it was handled) */
bool     UQ_Open(Screen_t s);
bool     UQ_Close(Screen_t s);
bool     UQ_Draw(Screen_t s);
bool     UQ_Key(Screen_t s, uint8_t k, bool lng, bool rpt);
bool     UQ_Tick(Screen_t s);
uint16_t UQ_Every(Screen_t s);           /* 0: not one of them */
bool     UQ_HoldsRadio(Screen_t s);      /* apps2.c APPS2_HoldsRadio */
bool     UQ_NoBar(Screen_t s);           /* ui.c: no status bar now */
bool     UQ_Ptt(void);                   /* app.c: PTT talks from the screen shown, on the shown side (SAT) */

/* The apps' working state: the shared scratch block (app/scratch.h gScratch, 16 KB "for one job at a time"), the open
 * app's alone while it is open. UQ_Mem gives it to the app opening; *kept: this app had it last and left it as it was
 * (checked with a sum taken when it closed), so what it found before is still there. */
void    *UQ_Mem(uint8_t owner, uint16_t size, bool *kept);
void     UQ_MemDone(uint8_t owner, uint16_t size);       /* closing: the sum that UQ_Mem checks next time */

/* shared helpers (uniq.c) */
int      UQ_Digit(uint8_t key);                          /* 0-9, or -1 */
char    *UQ_Freq7(char *b, uint32_t f10);                /* "146.520" */
char    *UQ_Mhz(char *b, uint32_t f10);                  /* "146.52", "462.5625", "446": no trailing zeros */
int      UQ_Pill(int x, int y, const char *s, uint16_t bg, uint16_t fg);   /* returns its width */
void     UQ_Bar(int x, int y, int w, int h, uint32_t num, uint32_t den, uint16_t c);   /* a progress bar */
void     UQ_Lines(const WxFont *f, int x, int y, int w, int dy, const char *s, uint16_t c, int max);   /* wrapped */
void     UQ_TuneVfo(uint32_t f, uint32_t tx, uint16_t tone, bool narrow);   /* the shown side's VFO there; home */
const char *UQ_SaveChannel(Channel_t *c, uint16_t *slot);   /* into the first wholly blank slot: 0, or why not */
void     UQ_HoldRadio(void);                             /* an app takes the receiver (as Scope does) */
void     UQ_GiveBack(void);                              /* and gives it back */
bool     UQ_FmLine(int y);              /* the FM screen (apps.c): the RDS clock time and RadioText on a line, if any */

/* the apps */
extern const UqApp UQ_SHARE, UQ_CHCHECK, UQ_DFIND, UQ_RPTCHK, UQ_RFI, UQ_TMACH, UQ_SAT;

/* TIME MACHINE in the Scope (tmach.c; apps2.c calls them): a sweep's row recorded, 5 starts and stops, the REC mark */
void TMACH_ScopeRow(const uint8_t *lvl, uint8_t cols, uint8_t floor, uint32_t center, uint32_t span);
void TMACH_ScopeKey(void);
void TMACH_ScopeBadge(void);

/* CHANNEL CHECK's result (chcheck.c; host-tested): the channel to use and the tone (0xFF: none measured) */
uint8_t CK_Best(const void *ck, uint16_t *tone);
/* DIRECTION's bearing (dfind.c; host-tested): the strongest of n sectors refined with its neighbours, degrees right
 * of sector 0; the weakest sector's degrees and the spread (the levels' units) */
uint16_t DF_Bearing(const uint16_t *lvl, uint8_t n, uint16_t *weak, uint16_t *spread);
uint16_t RC_Median(const uint16_t *a, uint8_t n);       /* REPEATER CHECK: the middle of n values */
uint16_t RFI_Rate(int rise);                            /* RFI HUNTER: clicks a second for a rise (0.5 dB units) */

/* ------------------------------------------------------------------------------------------- SHARE (share.c) */
typedef struct {
	uint32_t rx, tx;       /* 10 Hz; tx 0: receive only */
	uint16_t rx_tone, tx_tone;
	bool     narrow, am;
	char     name[13];
} ShareCh;
#define SHARE_URL_MAX 128
int  SHARE_Url(char *out, const ShareCh *c);             /* the link (README "SHARE"): its length, 0 if too long */
void SHARE_Of(ShareCh *c, uint8_t side);                 /* what side s is set to: its VFO or its channel */

#endif
