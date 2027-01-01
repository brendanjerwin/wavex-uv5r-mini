/* WaveX Mini / wavexradio.com: the rules for what the signalling apps send (sigtx.h). Our own code. */
#include "wavex/sigtx.h"
#include "wavex/txp.h"

/* in the order the screen should say them: what stops any transmission now, then where it would go, then the channel */
const char *SIGTX_Common(const SigTxIn *in)
{
	if (!in->armed)
		return "Starting up";
	if (in->cable)
		return "Cable busy: no TX";
	if (in->busy_tx)
		return "Already sending";
	if (in->flat)
		return "Battery low: no TX";
	if (!in->f)
		return "Receive only";
	switch (TXP_Service(in->f)) {
	case SVC_GMRS:
		return "Not on GMRS";
	case SVC_HAM:
		break;
	default:
		return "Ham bands only";
	}
	if (in->gate)
		return in->gate;
	if (in->busy)
		return "Channel busy";
	if (in->ms > in->tot)
		return "Longer than TX time-out";
	return 0;
}

uint32_t SIGTX_DtmfMs(uint8_t n)
{
	return SIGTX_DTMF_LEAD + (uint32_t)n * (SIGTX_DTMF_ON + SIGTX_DTMF_OFF) + SIGTX_DTMF_TAIL;
}
