/* WaveX Mini / wavexradio.com: CAN'T TALK?, the comparison (matchl.h). Our own code. */
#include "wavex/matchl.h"
#include "wavex/rptfind.h"
#include "radio/tones.h"

static bool near_(uint32_t a, uint32_t b) { return (a > b ? a - b : b - a) <= MT_NEAR; }

/* a DCS code can be read back as another one of the list: the same 23 bits, turned or upside down */
static uint16_t canon(uint16_t t)
{
	uint32_t w;
	switch (TONE_Kind(t)) {
	case TONE_CTCSS: return t;
	case TONE_DCS_N:
	case TONE_DCS_I:
		w = TONE_Golay(TONE_DcsCode(t));
		return TONE_FromDcsWord(TONE_Kind(t) == TONE_DCS_I ? ~w & 0x7FFFFFu : w);
	default: return 0;
	}
}

bool MT_ToneSame(uint16_t a, uint16_t b) { return a == b || canon(a) == canon(b); }

void MT_Compare(const MatchUs *us, uint32_t f, uint16_t tone, MatchRes *r)
{
	bool split = us->tx && us->tx != us->rx;
	int32_t o = RF_PlanOffset(us->rx);

	r->shift_ok = true;
	r->fix_rx = us->rx;
	r->fix_ofs = 0;
	r->fix_shift = 0;
	r->fix_rx_tone = r->fix_tx_tone = tone;
	r->our_tone = us->rx_tone ? us->rx_tone : us->tx_tone;
	if (near_(f, us->rx))
		r->freq = split ? MF_OUTPUT : MF_SAME;
	else if (split && near_(f, us->tx))
		r->freq = MF_INPUT;
	else if (o && near_(f, (uint32_t)((int32_t)us->rx + o)))
		r->freq = MF_OFFSET;
	else
		r->freq = MF_DIFF;

	switch (r->freq) {
	case MF_DIFF:
		r->tone_ok = us->rx_tone ? MT_ToneSame(us->rx_tone, tone) : !tone || MT_ToneSame(us->tx_tone, tone);
		r->verdict = MV_FREQ;
		r->fix_rx = f;
		return;
	case MF_INPUT:
	case MF_OFFSET:
		/* through a repeater: what counts is the tone both send to open it; what we ask for on its output stays, unless
		 * it was their tone we had wrong there too */
		r->our_tone = us->tx_tone;
		r->tone_ok = !tone || MT_ToneSame(us->tx_tone, tone);
		r->shift_ok = r->freq == MF_INPUT;
		r->fix_rx_tone = us->rx_tone && !MT_ToneSame(us->rx_tone, tone) ? 0 : us->rx_tone;
		if (r->freq == MF_INPUT) {
			r->fix_shift = us->tx > us->rx ? 1 : -1;
			r->fix_ofs = us->tx > us->rx ? us->tx - us->rx : us->rx - us->tx;
			r->verdict = r->tone_ok ? MV_SAME_RPT : MV_RPT_TONE;
			if (!tone)
				r->fix_tx_tone = us->tx_tone;
		} else {
			r->fix_shift = o > 0 ? 1 : -1;
			r->fix_ofs = (uint32_t)(o > 0 ? o : -o);
			r->verdict = split ? MV_OFFSET : MV_INPUT;
		}
		return;
	default:
		break;
	}
	/* the same frequency, heard straight from them */
	if (us->rx_tone) {
		r->our_tone = us->rx_tone;
		r->tone_ok = MT_ToneSame(us->rx_tone, tone);
		r->verdict = r->tone_ok ? MV_SAME : tone ? MV_TONE : MV_NOTONE;
	} else {
		/* no receive tone: we hear them; they may be waiting for the tone they send */
		r->our_tone = us->tx_tone;
		r->tone_ok = !tone || MT_ToneSame(us->tx_tone, tone);
		r->verdict = r->tone_ok ? MV_SAME : MV_TXTONE;
	}
	if (r->tone_ok && us->rx_tone && !MT_ToneSame(us->tx_tone, tone)) {   /* heard, but we answer with another one */
		r->our_tone = us->tx_tone;
		r->tone_ok = false;
		r->verdict = MV_TXTONE;
	}
	if (r->freq == MF_OUTPUT) {       /* they don't use the repeater: whatever the tones, they don't listen where we send */
		r->shift_ok = false;
		r->verdict = MV_DIRECT;
	}
}

const char *MT_Verdict(uint8_t v)
{
	static const char *const V[MV_COUNT] = {
		"Same settings", "Same settings", "Your frequency is different", "On the repeater's input", "Your offset is different",
		"They talk direct", "They send no tone", "Your tone is different", "You send another tone", "Your tone is different",
	};
	return V[v < MV_COUNT ? v : 0];
}

const char *MT_Why(uint8_t v)
{
	static const char *const W[MV_COUNT] = {
		"Squelch? Volume? Too far?", "Both need the repeater: in range?", "You can't hear each other", "You have no offset: add it",
		"You miss the repeater", "You send to a repeater", "You wait for one: no sound", "The speaker stays shut",
		"They may not hear you", "The repeater stays shut",
	};
	return W[v < MV_COUNT ? v : 0];
}
