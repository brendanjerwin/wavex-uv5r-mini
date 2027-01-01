/* WaveX Mini / wavexradio.com: TEXT, short messages between WaveX radios (and the AR-5RM TEXT app).
 *
 * Our own code, written from WaveX's protocol description (research/TEXT-PROTOCOL.md): 32-byte packets sent by the
 * radio chip's FSK modem at 450 bit/s, a receipt for every message, up to eight tries. This part has no hardware in it
 * (packets, the link's rules and its timing), so the host tests run it; txtradio.c drives the chip's modem.
 *
 * 0.2 (the TEXT app redone as the WaveX DM-32 1.7 and UV-32 9.2b have it):
 *   - the send timing of the DM-32: try 1 at once, the next 1.8-2.7 s after the last one ended when no receipt came,
 *     eight tries at most; a send ends within seconds with a result: Delivered, Not confirmed (packets were heard,
 *     none was the receipt) or No reply heard (no packet at all), as the UV-32 9.2b says it; a send never lasts more
 *     than a minute, whatever the channel does (TXT_CAP_MS);
 *   - one-try sends (GMRS: one data transmission, no automatic retries): Sent at once, Delivered if a receipt comes;
 *   - a packet is read in both byte orders and both polarities (the UV-32 9.2b reads one that came the other way up;
 *     the DM-32's software modem tries both orders and polarities until it hears a receipt);
 *   - busy lock: nothing keys while the channel is busy, and a try held by it ends the send as Channel busy at the cap;
 *   - a receipt that comes late still makes the text Delivered.
 *
 * 0.2.0 (docs/AIR-020.md has every byte; older radios ignore all of it):
 *   - three tries, not eight, while nobody's receipt was heard on this frequency in the last half hour (the other radio
 *     most likely has its receipts off, and the text is there after the first try): TXT_Tries;
 *   - a receipt says how strongly the text was heard, on which try, through how many relays, and who sends it;
 *   - a text of ours carries a mark that lets a relay pass it on; a relay's copy says how often it was repeated. Texts
 *     without the mark are from older radios, which would show their own text back as a new one: never relayed;
 *   - our own text heard from a relay: the next try waits for the receipt to come back the same way;
 *   - the name tag (who.c), a kind of packet of its own. */
#ifndef WAVEX_TXT_H
#define WAVEX_TXT_H

#include <stdbool.h>
#include <stdint.h>

#define TXT_LEN        32u     /* every packet, message or reply */
#define TXT_PART_CHARS 25u
#define TXT_MAX_CHARS  50u     /* two parts */
#define TXT_TRIES      8u      /* a send's tries at most (the ham bands; GMRS: 1) */
#define TXT_RETRY_MS   1800u   /* the next try 1.8-2.7 s after the last one ended, when no receipt came (DM-32 1.7) */
#define TXT_RETRY_RND  900u
#define TXT_LAST_MS    1800u   /* after the last try: its receipt has this long (a receipt is over ~1.7 s after) */
#define TXT_TRIES_NEW  3u      /* (0.2.0) ... while no receipt was heard on this frequency lately */
#define TXT_RCPT_MS    1800000u   /* "lately" */
#define TXT_VIA_MS     7000u   /* our text heard from a relay: its receipt needs up to this long to come back that way (two relays) */
#define TXT_LATE_MS    2000u   /* a try the channel keeps busy goes this late anyway (UV-32 9.1; never with busy lock) */
#define TXT_QUIET_MS   150u    /* "quiet": no busy reading for this long */
#define TXT_HOLD_MS    2000u   /* a packet still coming in when the last try's time is up: this much longer */
#define TXT_CAP_MS     60000u  /* a send ends within a minute of the press, whatever the channel does */
#define TXT_JOIN_MS    40000u  /* parts not joined by then are dropped */

/* ------------------------------------------------------------------------------------------- packets */
void    TXT_Whiten(uint8_t *p);                       /* XOR the fixed sequence in place (twice gives it back) */
uint8_t TXT_Sum(const uint8_t *p);                    /* 0x5A + bytes 0-28 */
uint8_t TXT_BuildMsg(uint8_t pkt[2][TXT_LEN], uint8_t id, uint8_t num, const char *text);   /* parts (0: nothing) */
void    TXT_BuildReply(uint8_t pkt[TXT_LEN], uint8_t id, uint8_t to_id, uint8_t to_num);
void    TXT_Words(const uint8_t *p, uint16_t w[16]);  /* the chip's FIFO words: (byte 2k+1 << 8) | byte 2k */
void    TXT_Unwords(const uint16_t w[16], uint8_t *p);

/* (0.2.0) what a receipt says besides that the text came (docs/AIR-020.md) */
#define TXT_NAME 10u
typedef struct {
	int16_t dbm;                /* how strongly the text was heard; 0: not said */
	uint8_t seen;               /* which of its tries it was, as counted there (1-8); 0: not said */
	uint8_t hops;               /* the relays the text came through (0: heard directly) */
	char    call[TXT_NAME + 1]; /* who sends the receipt ("": not said) */
} TxtRpt;
void    TXT_BuildReport(uint8_t pkt[TXT_LEN], uint8_t id, uint8_t to_id, uint8_t to_num, const TxtRpt *r);
void    TXT_BuildTag(uint8_t pkt[TXT_LEN], uint8_t id, const char *name, const char *call);
/* the relay mark, in a text's last packet or in a receipt: 0 a text that may be relayed, 1-2 a relay's copy */
#define TXT_HOPS_MAX 2u
#define TXT_NO_MARK  0xFFu      /* none: an older radio's text */
void    TXT_Mark(uint8_t *pkt, uint8_t hop);          /* on a packet ready to send (whitened) */

typedef enum { TXT_BAD = 0, TXT_REPLY, TXT_MSG, TXT_TAG } TxtKind_t;
enum { TXT_HOW_INV = 1, TXT_HOW_SWAP = 2 };          /* how a packet came: every bit inverted, the byte pairs swapped */
typedef struct {
	uint8_t kind;               /* TxtKind_t */
	uint8_t id, num;            /* the sender (of a reply: the radio replying) and the message number */
	uint8_t part, parts;        /* a message's part */
	uint8_t to_id, to_num;      /* a reply: the message it confirms */
	uint8_t how;                /* TXT_HOW_*: 0 = as the chip sends it */
	uint8_t hop;                /* (0.2.0) the relay mark, or TXT_NO_MARK */
	bool    said;               /* a receipt with a report (rpt); older radios send none */
	TxtRpt  rpt;                /* a receipt's report; a name tag's call sign (rpt.call) */
	char    text[TXT_PART_CHARS + 1];   /* printable; anything else became '?'. A name tag: the name */
} TxtPkt;
uint8_t TXT_Parse(const uint8_t *p, TxtPkt *out);    /* p: the 32 bytes as heard (whitened); returns the kind */

/* ------------------------------------------------------------------------------------------- the link */
/* the message out. Open: SENDING (a try due now), WAITING (for its receipt, or the next try). The rest are results:
 * SENT is a one-try send that went out (GMRS) with no receipt yet; DELIVERED can still follow every result */
enum { TXS_NONE = 0, TXS_SENDING, TXS_WAITING, TXS_DELIVERED, TXS_SENT, TXS_NOREPLY, TXS_NOTCONF, TXS_STOPPED,
       TXS_REFUSED, TXS_BUSY };
enum { TXO_NONE = 0, TXO_MSG, TXO_REPLY, TXO_ID, TXO_RELAY };                 /* what to send now (TXO_ID, TXO_RELAY: txtradio.c) */
enum { TXH_NONE = 0, TXH_BAD, TXH_MSG, TXH_REPEAT, TXH_DELIVERED, TXH_PART, TXH_OTHER, TXH_TAG };   /* what was heard */

typedef struct {
	uint8_t id, num, how;
	char    text[TXT_MAX_CHARS + 1];
	int16_t dbm;                /* the level of the packet that completed it */
	uint8_t hops;               /* (0.2.0) the relays it came through */
} TxtMsg;

typedef struct {
	uint8_t  my_id;
	bool     replies;           /* receipts may go out (Settings > Text > Receipts) */
	bool     bcl;               /* busy lock: nothing keys while the channel is busy, nothing goes "anyway" */
	/* (0.2.0) set by the caller before each tick */
	bool     mark;              /* our texts may be relayed: they carry the mark (the ham bands) */
	const char *call;           /* the call sign our receipts say, or 0 */
	uint32_t f;                 /* the frequency listened on */
	/* a receipt heard, from anyone to anyone: where and when */
	bool     rcpt;
	uint32_t rcpt_f, rcpt_t;
	/* the message out (one at a time) */
	uint8_t  out_st, out_num, out_try, out_max, out_parts;
	uint8_t  out_pkt[2][TXT_LEN];
	uint32_t out_due, out_t0;
	uint16_t out_sync0;         /* the syncs heard when it was sent (none since: "No reply heard") */
	bool     held;              /* a try that was due is held by busy lock */
	uint8_t  out_via;           /* (0.2.0) a relay passed it on: the most repeats heard */
	bool     out_said;          /* its receipt had a report: out_rpt */
	TxtRpt   out_rpt;
	uint8_t  out_by;            /* the radio whose receipt it was */
	uint8_t  sent_num[4], sent_n;   /* our recent numbers: our own packets heard back are dropped */
	/* a reply due */
	bool     rep;
	uint8_t  rep_id, rep_num, rep_seen, rep_hops;
	int16_t  rep_dbm;
	uint32_t rep_t;
	/* parts being joined */
	bool     col;
	uint8_t  col_id, col_num, col_parts, col_got, col_how, col_hop;
	uint32_t col_t;
	char     col_text[TXT_MAX_CHARS + 1];
	/* the last four messages completed (a repeat gets a reply again, nothing new shown) */
	uint8_t  done_id[4], done_num[4], done_n;
	/* the channel */
	uint32_t quiet_t;           /* busy until this time (the last busy reading, or the end of our own sending) */
	bool     sq, busy;          /* the squelch is open now; busy now */
	uint32_t rnd;
	/* the receive offset search (Hz, added to the receive frequency) */
	int16_t  learned, offset;
	/* counters for the screens */
	uint16_t syncs, heard, good, bad, odd, tx, replied;
	bool     clash;             /* a message came with our own ID from another radio: take a new ID when idle */
} TxtLink;

#define TXT_DEFAULT_OFFSET (-550)   /* Hz, before anything was learned (one radio pair's value: TEXT-PROTOCOL.md 9.3) */

void    TXT_Init(TxtLink *l, uint8_t my_id, uint32_t seed, int16_t learned);
uint8_t TXT_NewId(TxtLink *l);                        /* a new random odd ID (kept by the caller in the settings) */
/* a new message: tries 1-8 (GMRS 1: one data transmission, no automatic retries). false: one is still out, or
 * nothing to send */
bool    TXT_Send(TxtLink *l, const char *text, uint32_t now, uint8_t tries);
uint8_t TXT_Tries(const TxtLink *l, uint32_t now);   /* (0.2.0) how many a new text gets: 8, or 3 (above) */
void    TXT_Stop(TxtLink *l);                         /* EXIT or leaving: a message still being tried stops */
void    TXT_Reset(TxtLink *l, uint32_t now);         /* listening starts: the channel counts as heard busy now */
void    TXT_Channel(TxtLink *l, bool busy, bool sq_open, uint32_t now);   /* every tick */
void    TXT_Sync(TxtLink *l);                         /* the receiver found a packet's sync */
uint8_t TXT_Heard(TxtLink *l, const uint8_t *p, int16_t dbm, uint32_t now, TxtMsg *done);   /* TXH_*; MSG fills done */
uint8_t TXT_Next(TxtLink *l, uint32_t now, uint8_t pkt[2][TXT_LEN], uint8_t *n);   /* TXO_*: whitened packets */
void    TXT_Sent(TxtLink *l, uint8_t what, uint32_t now);        /* the transmission of TXT_Next's packets ended now */
void    TXT_Refused(TxtLink *l, uint8_t what);       /* it could not go out (the transmit rules): reply dropped, message ends */
bool    TXT_Quiet(const TxtLink *l, uint32_t now, uint32_t ms);   /* the channel quiet this long */
uint8_t TXT_OutState(const TxtLink *l);
uint8_t TXT_OutTry(const TxtLink *l);
uint8_t TXT_OutMax(const TxtLink *l);
bool    TXT_OutOpen(const TxtLink *l);               /* a message is still being tried */
int16_t TXT_RxOffset(const TxtLink *l);
uint32_t TXT_Due(const TxtLink *l, uint32_t now);    /* ms until something may go out (0: now; 0xFFFFFFFF: nothing) */

#endif
