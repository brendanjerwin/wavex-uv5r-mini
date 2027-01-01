/* WaveX Mini / wavexradio.com: the rules for data the radio sends (TEXT and what comes after it), on top of the
 * WaveX transmit gate, and the Morse call-sign ID. Our own code; no hardware here (host-tested).
 *
 *   Everything the voice transmit gate refuses (radio.c WR_TxRefusal) is refused.
 *   GMRS (from 0.1.1; 0.1 only received there): only with Settings > Text > GMRS send on, and it is Off by default in
 *     every build. 47 CFR 95.1787(a)(1) allows GMRS text only to another specific GMRS or FRS unit, and a WaveX text is
 *     not addressed to one radio yet: turning it on is the licensee's call (texts addressed to one radio, across the
 *     WaveX radios, come later). When it is on: the 462 MHz channels only (1-7 and 15-22: never the 467 MHz main
 *     channels; the transmit gate refuses 8-14 anyway); a brief text, one packet (25 characters at most) a
 *     transmission; keyed at most 1 s, everything in (txtradio.c sends it at once, without the main loop: a 10 ms
 *     lead-in, the packet, no tail, unkeyed at "sent" and at the latest 0.98 s after the PA came on); at most one data
 *     transmission in any 30 s, receipts counted (a receipt that would come sooner is not sent; a text sent sooner is
 *     refused with the seconds left, never queued) and none in the first 30 s after power-on (a restart can't make
 *     room for a second); (0.2) a text there is one try, started by the user: no automatic retries (Sent, then
 *     Delivered if a receipt comes). No Morse ID inside GMRS data: GMRS stations identify by voice (95.1751). No call
 *     sign is asked for there.
 *   Ham bands: only with a call sign set, and the call sign goes out in Morse (a tone on FM, 20 wpm, "DE <call>"), 47 CFR
 *     97.119(a): at the end of each communication and at least every 10 minutes during one (TXP_IdPlan below).
 *   Nothing while the start-up PTT arming runs, while the cable is busy, while something else is sending, or with a
 *     flat battery. */
#ifndef WAVEX_TXP_H
#define WAVEX_TXP_H

#include <stdbool.h>
#include <stdint.h>

enum { SVC_OTHER = 0, SVC_HAM, SVC_GMRS };
uint8_t TXP_Service(uint32_t f10);              /* what a frequency (10 Hz) belongs to */

typedef struct {
	uint32_t    f;          /* where it would send (10 Hz): simplex, the side's receive frequency */
	const char *gate;       /* WR_TxRefusal for that tune; 0 = the transmit gate lets it through */
	const char *call;       /* the call sign set in TEXT's settings ("" = none) */
	bool        armed;      /* the start-up PTT arming has finished */
	bool        cable;      /* the cable is busy, or was within a second */
	bool        busy_tx;    /* something is sending already */
	bool        flat;       /* the battery is flat, or warning */
	bool        gmrs_on;    /* Settings > Text > GMRS send */
	uint8_t     chars;      /* the text's length (a receipt, or a try after the first: 0) */
	uint32_t    gmrs_end;   /* when the last GMRS data transmission ended (ms; at power-on: 0) */
	uint32_t    now;
	bool        any_band;   /* (0.1.1) TX range Full: data may go wherever the voice gate lets it (outside the ham bands
	                         * and GMRS no call sign is asked for); otherwise only the ham bands and GMRS */
} TxpIn;
const char *TXP_Check(const TxpIn *in);         /* 0 = may send; else why not, for the screen */

/* GMRS data (only with GMRS send on, Off by default): one packet, 1 s, one in 30 s */
#define TXP_GMRS_CHARS  25u
#define TXP_GMRS_GAP_MS 30000u
#define TXP_GMRS_KEY_MS 1000u                    /* keyed at most this long, everything in */
uint32_t TXP_GmrsWait(uint32_t end, uint32_t now);   /* ms until GMRS data may go out again (0: now) */
bool        TXP_CallOk(const char *call);       /* 3-10 characters, A-Z 0-9 and /, with a letter and a digit */

#define TXP_ID_MS 600000u                        /* 10 minutes */
bool TXP_IdDue(uint32_t now, uint32_t last_id, bool ever);

/* (0.2, 0.2.0) The call-sign ID of TEXT on the ham bands. A text's tries, receipts and a relay's repeats go out without
 * it, so a text is as quick as on the WaveX DM-32 and UV-32, and each owes the ID. (0.2.0, asked for by the testers: an
 * ID after every text is too much in a chat) the communication ends with one ID: "DE <call>" goes out on its own, on that
 * frequency, once the chat has been quiet for some minutes (Settings > Text > Morse ID, 2 as built): TXP_IdClose. It is
 * never held past 9 minutes after the first transmission without it, so two IDs are never more than 10 minutes apart
 * while texts go out (before the next text's packets if it couldn't go until then); leaving the frequency, scanning
 * and switching off send it then (txtradio.c). An ID cut short (cable bytes, the time-out) doesn't count. */
typedef struct {
	bool     ever;          /* identified since power-on */
	uint32_t last;          /* when it last did */
	bool     owed;          /* a TEXT transmission since then went out without the ID */
	uint32_t since;         /* when the first of those went out */
} TxpId;
enum { TXP_ID_NONE = 0, TXP_ID_BEFORE, TXP_ID_AFTER, TXP_ID_ONLY };   /* where the ID goes in a transmission */
enum { TXP_TX_MSG = 0, TXP_TX_REPLY, TXP_TX_ID };                     /* a text's try, a receipt, the closing ID */
#define TXP_ID_OWE_MS 540000u                    /* an ID owed this long goes at once, or before the next text's packets */
#define TXP_ID_LOST_MS 1800000u                  /* one that couldn't go for this long is given up */
#define TXP_QUIET_MIN 2u                         /* the chat quiet this long: the closing ID (as built) */
bool    TXP_IdClose(const TxpId *id, uint32_t chat, uint8_t quiet_min, uint32_t now);   /* due now; chat: the last text or receipt sent or heard */
uint8_t TXP_IdPlan(const TxpId *id, uint8_t what, uint32_t now);
/* after a transmission on the ham bands: it carried the ID, or it owes one */
void    TXP_IdDone(TxpId *id, bool id_sent, bool owes, uint32_t now);
bool    TXP_IdOwed(const TxpId *id, uint32_t now);   /* the closing ID is still to go */

/* Morse: "DE " and the call sign as tone on / tone off times (ms), starting and ending with a tone */
#define MORSE_WPM 20u
uint8_t  MORSE_Plan(const char *text, uint8_t wpm, uint16_t *ms, uint8_t max);   /* entries made (0: too long) */
uint32_t MORSE_Ms(const char *text, uint8_t wpm);                               /* the whole time */

#endif
