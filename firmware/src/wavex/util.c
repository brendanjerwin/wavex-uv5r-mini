/* WaveX Mini / wavexradio.com: small text helpers for the screens. Our own code. */
#include "wavex/wx.h"
#include "store/settings.h"

/* v in decimal into b, at least `digits` long (zeros in front); returns b */
char *wx_dec(char *b, uint32_t v, int digits)
{
	char rev[12];
	int n = 0, i = 0;

	do {
		rev[n++] = (char)('0' + v % 10u);
		v /= 10u;
	} while ((v || n < digits) && n < 11);
	while (n)
		b[i++] = rev[--n];
	b[i] = 0;
	return b;
}

/* a frequency in 10 Hz as MHz with five decimals: 14652000 -> "146.52000"; returns b */
char *wx_freq(char *b, uint32_t f10)
{
	int n;

	wx_dec(b, f10 / 100000u, 1);
	n = wx_strlen(b);
	b[n] = '.';
	wx_dec(b + n + 1, f10 % 100000u, 5);
	return b;
}

/* A frequency typed on home (whole kHz, in 10 Hz units) onto the nearest point of the 5 kHz or the 6.25 kHz grid,
 * whichever is nearer; a tie goes to 6.25 kHz. Six digits can't say 462.5625 (GMRS 1), so 462562 becomes it, as
 * 462587 becomes 462.5875 and 446006 446.00625; 146520 and 145230 stay. (0.1.1) */
uint32_t wx_snap_entry(uint32_t f10)
{
	uint32_t a = (f10 + 250u) / 500u * 500u;            /* the nearest 5 kHz */
	uint32_t b = (f10 + 312u) / 625u * 625u;            /* the nearest 6.25 kHz */
	uint32_t da = a > f10 ? a - f10 : f10 - a;
	uint32_t db = b > f10 ? b - f10 : f10 - b;
	uint32_t r = db <= da ? b : a;

	/* (0.1.1, the review's N8) never past the top: 999999 # stays 999.999 MHz, not 1000.000 and "Out of range" */
	return r > WX_FREQ_REC_TOP && f10 <= WX_FREQ_REC_TOP ? f10 : r;
}

/* A frequency typed with seven digits (100 Hz, in 10 Hz units): kept as typed, except put on the 6.25 kHz grid when
 * a point of it is within 50 Hz: 4625625 is 462.5625, 4460062 446.00625, 4460187 446.01875; 1465225 stays 146.5225
 * (a 2.5 kHz point is never moved) and 1234567 123.4567. (0.1.1, as the WaveX DM-32's seven-digit entry) */
uint32_t wx_snap_fine(uint32_t f10)
{
	uint32_t b = (f10 + 312u) / 625u * 625u;            /* the nearest 6.25 kHz */
	uint32_t db = b > f10 ? b - f10 : f10 - b;

	return db <= 5u && (b <= WX_FREQ_REC_TOP || f10 > WX_FREQ_REC_TOP) ? b : f10;   /* (never past the top: N8) */
}

/* A side's stock VFO record from what the side has (app.c's save; 0.1.1, the review's S4). The record keeps eight
 * digits, up to 999.99999 MHz: a frequency above that would come back 1000 MHz lower at the next power-on (1146.520
 * as 146.520, a 2 m transmit frequency; 1000.000 as eight zeros, which loses both VFOs). So such a side is not
 * written: the record keeps what it held, and the side comes back there; with nothing valid in it (had: the record
 * was read or written before), side s's start-up values (as app.c's defaults()). Returns false when the side's own
 * values were not written. */
const uint32_t WX_VFO_START[2] = { 14652000u, 44600625u };   /* 146.520 MHz, 446.00625 MHz */
const uint32_t WX_VFO_START_OFS[2] = { 60000u, 500000u };    /* 600 kHz, 5 MHz */

bool wx_vfo_storable(uint32_t f10)
{
	return f10 >= 1800000u && f10 <= WX_FREQ_REC_TOP;
}

bool wx_vfo_record(StockVfo_t *v, const WxSide *d, bool had, int s)
{
	if (!wx_vfo_storable(d->freq)) {
		if (!had || !wx_vfo_storable(v->freq)) {
			v->freq = WX_VFO_START[s & 1];
			v->offset = WX_VFO_START_OFS[s & 1];
			v->shift = 0;
			v->rx_tone = v->tx_tone = 0;
			v->power = 1;
			v->narrow = s == 1;
			v->step = 4;
			v->squelch = SETTINGS_NO_SQUELCH;
		}
		return false;
	}
	v->freq = d->freq;
	v->offset = d->offset;
	v->shift = d->shift;
	v->rx_tone = d->rx_tone;
	v->tx_tone = d->tx_tone;
	v->power = d->power;
	v->narrow = d->narrow;
	v->step = d->step;
	v->squelch = SETTINGS_NO_SQUELCH;
	return true;
}

/* s into d, at most max - 1 characters, always ended */
void wx_strcpy(char *d, const char *s, int max)
{
	char *end = d + max - 1;

	while (*s && d < end)
		*d++ = *s++;
	*d = 0;
}

int wx_strlen(const char *s)
{
	const char *p = s;

	while (*p)
		p++;
	return (int)(p - s);
}

/* s added to the end of d; returns d */
char *wx_cat(char *d, const char *s)
{
	wx_strcpy(d + wx_strlen(d), s, 64);
	return d;
}
