/* WaveX Mini / wavexradio.com: the rules for data the radio sends, and the Morse call-sign ID (txp.h). Our own code. */
#include "wavex/txp.h"

#define AFTER(a, b) ((int32_t)((uint32_t)(a) - (uint32_t)(b)) >= 0)

/* GMRS and FRS: 462.5375-462.7375 MHz and 467.5375-467.7375 MHz (the channels and the repeater inputs, with half a
 * channel either side). The ham bands this radio could send on: 2 m, 1.25 m, 70 cm. */
uint8_t TXP_Service(uint32_t f)
{
	if ((f >= 46253750u && f <= 46273750u) || (f >= 46753750u && f <= 46773750u))
		return SVC_GMRS;
	if ((f >= 14400000u && f <= 14800000u) || (f >= 22200000u && f <= 22500000u) || (f >= 42000000u && f <= 45000000u))
		return SVC_HAM;
	return SVC_OTHER;
}

/* (0.1.1 review S6) data lands on a GMRS or FRS channel only as GMRS data, under the GMRS rules: within a wide
 * channel (12.5 kHz) of the 462.5375-462.7375 and 467.5375-467.7375 MHz windows, data goes out only on the 462 MHz
 * channels themselves (462.5500-462.7250 every 12.5 kHz), in every TX range, so nothing off their raster there escapes
 * into Full's "any band" */
static bool gmrs_near(uint32_t f) { return (f >= 46252500u && f <= 46275000u) || (f >= 46752500u && f <= 46775000u); }
static bool gmrs_462(uint32_t f) { return f >= 46255000u && f <= 46272500u && (f - 46255000u) % 1250u == 0u; }

bool TXP_CallOk(const char *c)
{
	unsigned n = 0, letters = 0, digits = 0;

	for (; c[n]; n++) {
		char ch = c[n];

		if (ch >= 'A' && ch <= 'Z')
			letters++;
		else if (ch >= '0' && ch <= '9')
			digits++;
		else if (ch != '/')
			return false;
	}
	return n >= 3u && n <= 10u && letters && digits;
}

uint32_t TXP_GmrsWait(uint32_t end, uint32_t now)
{
	return AFTER(now, end + TXP_GMRS_GAP_MS) ? 0u : end + TXP_GMRS_GAP_MS - now;
}

/* "GMRS: wait 23 s": the seconds left, rounded up */
static const char *gmrs_wait_text(uint32_t ms)
{
	static char b[20];
	uint32_t s = (ms + 999u) / 1000u;
	int n = 0;
	const char *a = "GMRS: wait ";

	while (*a)
		b[n++] = *a++;
	if (s >= 10u)
		b[n++] = (char)('0' + s / 10u % 10u);
	b[n++] = (char)('0' + s % 10u);
	b[n++] = ' ';
	b[n++] = 's';
	b[n] = 0;
	return b;
}

const char *TXP_Check(const TxpIn *in)
{
	uint32_t w;

	if (!in->armed)
		return "Starting up";
	if (in->cable)
		return "Cable busy: no TX";
	if (in->busy_tx)
		return "Already sending";
	if (in->flat)
		return "Battery low: no TX";
	if (in->gate)
		return in->gate;
	if (gmrs_near(in->f) && !gmrs_462(in->f))
		return in->f >= 46500000u ? "GMRS 467: no data" : "GMRS: channels only";
	switch (TXP_Service(in->f)) {
	case SVC_GMRS:                                /* Off by default (a text is not addressed to one radio yet): txp.h */
		if (!in->gmrs_on)
			return "GMRS send is off";
		if (in->f >= 46500000u)
			return "GMRS 467: no data";
		if (in->chars > TXP_GMRS_CHARS)
			return "GMRS: 25 characters max";
		/* (0.1.2e) no 30 s spacing between GMRS texts, as the UV-32 / DM-32 and other firmwares;
		 * the 1 s key limit, the 462 channels only and one packet a send stay */
		(void)w; (void)gmrs_wait_text;
		return 0;
	case SVC_HAM:
		return TXP_CallOk(in->call) ? 0 : "Set your call sign";
	default:
		return in->any_band ? 0 : "No data TX here";
	}
}

bool TXP_IdDue(uint32_t now, uint32_t last_id, bool ever)
{
	return !ever || AFTER(now, last_id + TXP_ID_MS);
}

uint8_t TXP_IdPlan(const TxpId *id, uint8_t what, uint32_t now)
{
	bool late = id->owed && AFTER(now, id->since + TXP_ID_OWE_MS);   /* it couldn't go for 9 minutes: with this one */

	switch (what) {
	case TXP_TX_MSG:   return late ? TXP_ID_BEFORE : TXP_ID_NONE;
	case TXP_TX_REPLY: return late ? TXP_ID_AFTER : TXP_ID_NONE;      /* (after it, so the receipt is in time) */
	default:           return TXP_ID_ONLY;
	}
}

bool TXP_IdClose(const TxpId *id, uint32_t chat, uint8_t quiet_min, uint32_t now)
{
	if (!quiet_min || quiet_min > 9u)
		quiet_min = TXP_QUIET_MIN;
	return TXP_IdOwed(id, now) && (AFTER(now, chat + quiet_min * 60000u) || AFTER(now, id->since + TXP_ID_OWE_MS));
}

void TXP_IdDone(TxpId *id, bool id_sent, bool owes, uint32_t now)
{
	if (id_sent) {                                /* the transmission carried the ID: nothing owed */
		id->ever = true;
		id->last = now;
		id->owed = false;
	} else if (owes && !id->owed) {
		id->owed = true;
		id->since = now;
	}
}

bool TXP_IdOwed(const TxpId *id, uint32_t now) { return id->owed && now - id->since < TXP_ID_LOST_MS; }

/* ------------------------------------------------------------------------------------------- Morse
 * One string per character, dots and dashes; the international code. */
static const char *code(char c)
{
	static const char *const AZ[26] = {
		".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--",
		"-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--.."
	};
	static const char *const D[10] = {
		"-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----."
	};

	if (c >= 'a' && c <= 'z')
		c = (char)(c - 'a' + 'A');
	if (c >= 'A' && c <= 'Z')
		return AZ[c - 'A'];
	if (c >= '0' && c <= '9')
		return D[c - '0'];
	if (c == '/')
		return "-..-.";
	return 0;
}

/* dot = 1200 / wpm ms; dash 3 dots; 1 dot between the elements of a letter, 3 between letters, 7 between words */
uint8_t MORSE_Plan(const char *text, uint8_t wpm, uint16_t *ms, uint8_t max)
{
	uint16_t dot = (uint16_t)(1200u / (wpm ? wpm : MORSE_WPM));
	uint8_t n = 0;
	uint16_t gap = 0;            /* the silence before the next tone */

	for (const char *t = text; *t; t++) {
		const char *c = code(*t);

		if (!c) {                /* a space (or anything without a code): a word gap */
			if (n)
				gap = (uint16_t)(7u * dot);
			continue;
		}
		for (; *c; c++) {
			if (n) {
				if (n + 2u > max)
					return 0;
				ms[n++] = gap ? gap : dot;
			} else if (max < 1u)
				return 0;
			ms[n++] = (uint16_t)(*c == '-' ? 3u * dot : dot);
			gap = 0;
		}
		gap = (uint16_t)(3u * dot);
	}
	return n;
}

uint32_t MORSE_Ms(const char *text, uint8_t wpm)
{
	uint16_t ms[160];
	uint8_t n = MORSE_Plan(text, wpm, ms, 160u);
	uint32_t sum = 0;

	for (uint8_t i = 0; i < n; i++)
		sum += ms[i];
	return sum;
}
