/* WaveX Mini / wavexradio.com: APRS on top of AX.25 (ax25.h): what a station sends, read; the stations heard and the
 * messages kept; our position report and messages built; the geography for distances. Our own code, written from the
 * APRS Protocol Reference 1.0.1 and its 1.1 / 1.2 notes (public); no hardware here (host-tested: tests/host/sig_host.c
 * against tests/sig_wire.py).
 *
 * Read: positions with and without a timestamp (! = / @), compressed or not, Mic-E (` ' and the old 0x1C / 0x1D),
 * objects (;) and items ()), messages (:), acks and rejects of ours, status (>), third-party traffic (}: an iGate's
 * relay of the internet, read as the station inside it), and the rest as a station heard (weather, telemetry, ...).
 * Positions are kept in 1/100000 of a degree. */
#ifndef WAVEX_APRS_H
#define WAVEX_APRS_H

#include <stdbool.h>
#include <stdint.h>

#define APRS_CALL 10u                       /* "N0CALL-15" and its end; objects' names are up to 9 */
enum { APRS_K_POS = 0, APRS_K_OBJ, APRS_K_ITEM, APRS_K_STATUS, APRS_K_MSG, APRS_K_ACK, APRS_K_REJ, APRS_K_WX,
       APRS_K_TELEM, APRS_K_OTHER };

typedef struct {
	uint8_t  kind;                          /* APRS_K_* */
	char     call[APRS_CALL];               /* the station, or the object's / item's name */
	char     from[APRS_CALL];               /* who sent it (an object's owner; third-party: the station inside) */
	char     via[APRS_CALL];                /* the digipeater that repeated it last ("": heard direct) */
	char     sym[2];                        /* table and code (0 0: none) */
	bool     pos, killed;                   /* a position; an object or item taken off */
	int32_t  lat, lon;                      /* 1/100000 degree, north and east positive */
	int16_t  course, speed;                 /* degrees and knots, -1 if not sent */
	uint8_t  mice;                          /* Mic-E's message: 1-7 Off duty .. Priority, 8 Emergency, 0 none */
	char     text[44];                      /* the comment, the status, a message's text */
	char     to[APRS_CALL];                 /* a message, ack or reject: whom to */
	char     id[6];                         /* a message's id, or the id acked / rejected */
} AprsRep;

/* src, dst: the AX.25 source and destination as text ("N0CALL-7"); via: the last digipeater that repeated it */
bool APRS_Parse(const char *src, const char *dst, const char *via, const uint8_t *info, uint16_t len, AprsRep *r);
const char *APRS_MicE(uint8_t m);           /* "En route", ...; 0 for none */

/* the symbols: a name for the card, a kind for the list's little tile */
enum { APRS_S_OTHER = 0, APRS_S_HOUSE, APRS_S_CAR, APRS_S_PERSON, APRS_S_DIGI, APRS_S_IGATE, APRS_S_WX, APRS_S_TRUCK,
       APRS_S_BIKE, APRS_S_PLANE, APRS_S_BOAT, APRS_S_EMERG };
const char *APRS_SymName(char table, char code);
uint8_t     APRS_SymKind(char table, char code);
/* ours: the symbols offered in Settings (table, code), as names */
#define APRS_MY_SYMS 8u
extern const char APRS_MY_SYM[APRS_MY_SYMS][2];

/* the geography (an equirectangular approximation: well within the display's 0.1 for what radio reaches) */
uint32_t APRS_Dist(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2);   /* metres */
uint16_t APRS_Bearing(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2);  /* degrees from north, 0-359 */
const char *APRS_Compass(uint16_t deg);    /* "N", "NE", ... */
void APRS_DistText(char *b, uint32_t m, bool km);   /* "0.4 mi", "12 mi", "850 m", "12.3 km" */
void APRS_Grid(char *b, int32_t la, int32_t lo);    /* six characters: FN31pr */
bool APRS_FromGrid(const char *g, int32_t *la, int32_t *lo);   /* 4, 6 or 8 characters: the square's middle */
bool APRS_ParseLatLon(const char *s, int32_t *la, int32_t *lo);   /* "49.0583 -72.0292" or "49.0583N 72.0292W" */
void APRS_LatLonText(char *b, int32_t la, int32_t lo);           /* "49.0583N 72.0292W" */

/* what we send: the information field (the AX.25 frame around it: ax25.h) */
void APRS_PosReport(char *b, int32_t la, int32_t lo, char table, char code, const char *comment);
void APRS_Message(char *b, const char *to, const char *text, const char *id);
void APRS_Ack(char *b, const char *to, const char *id);

/* the stations heard, newest first (the same call again: its line, updated, comes to the top; a report without a
 * position keeps the one known) */
#define APRS_STA_N 12u
typedef struct {
	char     call[APRS_CALL];
	char     via[APRS_CALL];
	char     sym[2];
	bool     pos, mine;                     /* mine: our own beacon heard back (a digipeater repeated it) */
	uint8_t  kind, mice, n;
	int8_t   dbm;
	int32_t  lat, lon;
	uint32_t ms;
	char     text[30];
} AprsSta;
typedef struct {
	AprsSta  s[APRS_STA_N];
	uint8_t  n;
} AprsList;
void APRS_ListAdd(AprsList *l, const AprsRep *r, bool mine, int8_t dbm, uint32_t ms);

/* the messages: to us, and ours */
#define APRS_MSG_N 8u
enum { AM_HEARD = 0, AM_SENT, AM_ACKED, AM_REJECTED, AM_ACK_SENT };
typedef struct {
	char     who[APRS_CALL];                /* heard: from; ours: to */
	char     text[48];
	char     id[6];
	uint8_t  st;                            /* AM_* */
	bool     mine;
	uint32_t ms;
} AprsMsg;
typedef struct {
	AprsMsg  m[APRS_MSG_N];
	uint8_t  n;
} AprsMsgs;
AprsMsg *APRS_MsgAdd(AprsMsgs *l, bool mine, const char *who, const char *text, const char *id, uint32_t ms);
/* an ack or reject heard from `who` for our message `id`: true if it was one of ours */
bool APRS_MsgAcked(AprsMsgs *l, const char *who, const char *id, bool rejected);
/* the same message heard again (its sender didn't get our ack): true, so it isn't listed twice */
bool APRS_MsgSeen(const AprsMsgs *l, const char *who, const char *id);

#endif
