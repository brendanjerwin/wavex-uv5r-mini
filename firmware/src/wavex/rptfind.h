/* WaveX Mini / wavexradio.com: REPEATER FINDER: sweeps the repeater outputs of the US band plan, stops on a carrier,
 * reads its CTCSS/DCS tone and lists it with the standard offset (receive only). This part plans and decides; apps2.c
 * tunes the receiver, reads the levels and the tone scan, and draws. Our own code; no hardware here.
 * Also the tone vote that TONE SCAN shares: a tone counts once it has been read twice. */
#ifndef WAVEX_RPTFIND_H
#define WAVEX_RPTFIND_H

#include <stdbool.h>
#include <stdint.h>

enum { RFB_2M = 0, RFB_70CM, RFB_GMRS, RFB_220, RFB_ALL, RFB_COUNT };
const char *RF_BandName(uint8_t band);

typedef struct {
	uint32_t lo, hi, step;          /* 10 Hz */
	int32_t  offset;                /* the input is output + offset */
	uint8_t  band;
} RfSeg;

typedef struct {
	uint32_t f;                     /* the output (10 Hz) */
	int32_t  offset;
	uint16_t tone;                  /* radio/tones.h encoding; 0: none found (carrier only) */
	int8_t   dbm;                   /* the strongest reading */
	uint8_t  hits;
	uint32_t last;                  /* ms */
} RfFind;

/* the tone vote */
typedef struct {
	uint16_t tone[4];
	uint8_t  count[4];
	uint8_t  n;
} ToneVote;
void     TV_Reset(ToneVote *v);
uint16_t TV_Add(ToneVote *v, uint16_t tone);       /* a reading (0: nothing): the tone once it has two, else 0 */
uint16_t TV_Best(const ToneVote *v);               /* the most read so far (0: none) */

#define RF_MAX      24u
#define RF_HIT_DBM  (-112)          /* a carrier at or over this stops the sweep */
#define RF_LOOK_MS  3000u           /* the longest look at one carrier (tone scan) */
#define RF_GONE_MS  600u            /* a carrier under the line this long has gone */

enum { RFS_SWEEP = 0, RFS_PROBE, RFS_LOOK };
enum { RFR_MOVE = 0, RFR_STAY };    /* RF_Step: tune to RF_Freq again (it changed), or stay and keep reading */

typedef struct {
	uint8_t  band, state;
	uint8_t  seg;                   /* the segment of the band being swept */
	uint32_t f;                     /* the sweep's frequency */
	uint32_t probe_f, best_f;
	int      best_dbm;
	uint8_t  probe_k;
	uint32_t look_t, low_t;
	bool     low;
	ToneVote vote;
	uint32_t last_f;                /* the find just made: a weaker hit right next to it is its skirt */
	int      last_dbm;
	RfFind   finds[RF_MAX];
	uint8_t  n;
	uint16_t sweeps;
} RfScan;

uint8_t  RF_Segments(uint8_t band, const RfSeg **segs);   /* the segments of a band (RFB_ALL: all of them) */
int32_t  RF_PlanOffset(uint32_t f);                      /* (0.2.0) the offset where f is a repeater output; 0: it isn't */
void     RF_Start(RfScan *r, uint8_t band);               /* keeps what was found before */
void     RF_Clear(RfScan *r);
uint32_t RF_Freq(const RfScan *r);                        /* where the receiver should be now */
uint8_t  RF_Step(RfScan *r, int dbm, uint32_t now);       /* a reading at RF_Freq: RFR_MOVE or RFR_STAY */
uint8_t  RF_Tone(RfScan *r, uint16_t tone, uint32_t now); /* a tone-scan reading while looking (0: none) */
bool     RF_Looking(const RfScan *r);
const RfFind *RF_At(const RfScan *r, uint8_t i);          /* newest heard first */

#endif
