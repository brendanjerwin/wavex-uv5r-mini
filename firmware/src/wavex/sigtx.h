/* WaveX Mini / wavexradio.com: the rules for what the signalling apps send, on top of the transmit gate. Our own code;
 * no hardware here (host-tested: tests/host/sig_host.c).
 *
 * Everything goes out through app.c's data path (APP_DataTxBegin: the transmit gate, WR_TxRefusal, and PTT's own
 * refusals: the start-up arming, the cable, a flat battery, nothing else sending), on the side's own tune or the app's
 * frequency. On top of that, for every app here:
 *   ham bands only (2 m, 1.25 m, 70 cm as txp.c has them), never GMRS ("Not on GMRS"), never elsewhere in TX range
 *   Full ("Ham bands only"); busy lock as PTT has it (on: nothing while the channel is busy); never longer than the TX
 *   time-out. Each app adds its own on top. */
#ifndef WAVEX_SIGTX_H
#define WAVEX_SIGTX_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	uint32_t    f;          /* where it would send (10 Hz); 0: a receive-only side */
	const char *gate;       /* WR_TxRefusal for that tune; 0 = the transmit gate lets it through */
	bool        armed;      /* the start-up PTT arming has finished */
	bool        cable;      /* the cable is busy, or was within a second */
	bool        busy_tx;    /* something is sending already */
	bool        flat;       /* the battery reads empty */
	bool        busy;       /* busy lock on and the channel busy */
	uint32_t    ms;         /* how long it would be keyed */
	uint32_t    tot;        /* the TX time-out (ms) */
} SigTxIn;

const char *SIGTX_Common(const SigTxIn *in);     /* 0 = may send; else why not, for the screen */

/* DTMF (sig_dtmf.c): the carrier before the first digit, each digit's tone pair, the gap after it, the carrier after
 * the last (ms); at most SIGTX_DTMF_MAX digits a transmission. 16 digits: 3.7 s */
#define SIGTX_DTMF_LEAD 300u
#define SIGTX_DTMF_ON   120u
#define SIGTX_DTMF_OFF  80u
#define SIGTX_DTMF_TAIL 200u
#define SIGTX_DTMF_MAX  16u
uint32_t SIGTX_DtmfMs(uint8_t n);                /* the transmission's length for n digits (ticks on time) */

#endif
