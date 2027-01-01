/* WaveX Mini / wavexradio.com: RELAY. A radio left on a hill passes texts along: it hears a text that may be relayed,
 * waits for a quiet moment and repeats it once; the receipt goes back the same way (the rules: air.c RLY_*, the packets:
 * docs/AIR-020.md). On the ham bands with a call sign only, on the shown side's frequency (simplex), Off at every
 * power-on. txtradio.c hears and sends for it; it never sends while somebody is heard, while the user talks or texts,
 * or while an app has the receiver, and PTT ends a repeat at once. Its Morse ID is TEXT's. Our own code. */
#include "wavex/air.h"
#include "wavex/ext.h"
#include "wavex/txp.h"
#include "driver/bk4819.h"
#include "driver/system.h"

static bool s_on;
static Rly  s_r;

bool RELAY_On(void) { return s_on; }

const char *RELAY_Set(bool on)
{
	const char *why = 0;

	if (on && !s_on) {
		why = TXP_Service(TXR_Freq()) != SVC_HAM ? "Relay: ham bands only" : TXR_CanSend();
		if (!why) {
			RLY_Init(&s_r, SYSTEM_Ms() * 31u + BK4819_GetRSSI() + (uint32_t)gTxr.id * 65537u, SYSTEM_Ms());
			s_on = true;
			DW_Reset();              /* dual watch waits meanwhile: a relay listens to one frequency */
		}
	} else if (!on)
		s_on = false;
	return why;
}

void RELAY_Heard(const uint8_t *wire, uint8_t my_id) { RLY_Heard(&s_r, wire, my_id, SYSTEM_Ms()); }
bool RELAY_Next(uint32_t quiet, uint8_t (*pkt)[32], uint8_t *n) { return RLY_Next(&s_r, quiet, SYSTEM_Ms(), pkt, n); }
void RELAY_Sent(bool went, uint32_t ms) { RLY_Sent(&s_r, went, ms, SYSTEM_Ms()); }
void RELAY_Forget(void) { RLY_Forget(&s_r); }
void RELAY_Tick(void) { }                /* (txtradio.c runs it, with the modem) */

uint16_t RELAY_Count(uint8_t what)
{
	return what == RELAY_TEXTS ? s_r.texts : what == RELAY_RECEIPTS ? s_r.receipts : s_r.left;
}

const char *RELAY_Why(void)
{
	switch (s_r.why) {
	case RLY_WHY_OLD:     return "Last: an older radio's text";
	case RLY_WHY_HOPS:    return "Last: relayed twice already";
	case RLY_WHY_BUSY:    return "Last: channel busy too long";
	case RLY_WHY_LIMIT:   return "Last: sending limit reached";
	case RLY_WHY_REFUSED: return "Last: couldn't send, or PTT";
	default:              return 0;
	}
}

const char *RELAY_Now(void)
{
	if (!s_on)
		return "Off";
	if (TXP_Service(TXR_Freq()) != SVC_HAM)
		return "Not a ham band";
	if (TXR_CanSend())
		return "Can't send";
	return SCAN_On() ? "Scanning" : "Listening";
}
