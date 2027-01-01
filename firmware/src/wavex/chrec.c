/* WaveX Mini / wavexradio.com: a channel record as the editor sees it (chrec.h). Our own code. */
#include "wavex/chrec.h"
#include "wavex/wx.h"
#include "radio/tones.h"
#include "store/channels.h"

bool CR_Read(const uint8_t raw[CR_SIZE], ChFields *f)
{
	Channel_t c;

	if (!CHANNEL_Decode(raw, &c))
		return false;
	f->rx = c.rx;
	f->tx = c.tx;
	f->rx_tone = c.rx_tone;
	f->tx_tone = c.tx_tone;
	f->low = c.low_power;
	f->narrow = c.narrow;
	f->scan = c.scan;
	f->bcl = (raw[15] & 0x08u) != 0;
	wx_strcpy(f->name, c.name, sizeof f->name);
	return true;
}

static void put_bcd(uint8_t *p, uint32_t v)        /* little-endian BCD, eight digits */
{
	for (int i = 0; i < 4; i++) {
		uint32_t two = v % 100u;
		p[i] = (uint8_t)((two / 10u) << 4 | two % 10u);
		v /= 100u;
	}
}

static bool same_name(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

bool CR_Same(const ChFields *a, const ChFields *b)
{
	return a->rx == b->rx && a->tx == b->tx && a->rx_tone == b->rx_tone && a->tx_tone == b->tx_tone
	       && a->low == b->low && a->narrow == b->narrow && a->scan == b->scan && a->bcl == b->bcl
	       && same_name(a->name, b->name);
}

static uint8_t bit(uint8_t v, uint8_t m, bool on)
{
	return (uint8_t)(on ? v | m : v & (uint8_t)~m);
}

void CR_Write(uint8_t out[CR_SIZE], const uint8_t raw[CR_SIZE], const ChFields *was, const ChFields *now, bool all)
{
	unsigned i;

	for (i = 0; i < CR_SIZE; i++)
		out[i] = raw[i];
	if (all || now->rx != was->rx)
		put_bcd(out, now->rx);
	/* TX: when edited, and when RX is and the record says TX "as RX" (00 00 00 00, CHIRP's simplex): from then on it
	 * holds what it means */
	if (all || now->tx != was->tx || (now->rx != was->rx && !(raw[4] | raw[5] | raw[6] | raw[7]))) {
		if (now->tx)
			put_bcd(out + 4, now->tx);
		else
			out[4] = out[5] = out[6] = out[7] = 0xFF;          /* receive only, as stock and CHIRP */
	}
	if (all || now->rx_tone != was->rx_tone) {
		out[8] = (uint8_t)now->rx_tone;
		out[9] = (uint8_t)(now->rx_tone >> 8);
	}
	if (all || now->tx_tone != was->tx_tone) {
		out[10] = (uint8_t)now->tx_tone;
		out[11] = (uint8_t)(now->tx_tone >> 8);
	}
	if (all || now->low != was->low)
		out[14] = (uint8_t)((out[14] & ~3u) | (now->low ? 1u : 0u));
	if (all || now->narrow != was->narrow)
		out[15] = bit(out[15], 0x40u, now->narrow);
	if (all || now->bcl != was->bcl)
		out[15] = bit(out[15], 0x08u, now->bcl);
	if (all || now->scan != was->scan)
		out[15] = bit(out[15], 0x04u, now->scan);
	if (all || !same_name(now->name, was->name)) {
		bool end = false;
		for (i = 0; i < CR_NAME_MAX; i++) {
			char c = end ? 0 : now->name[i];
			if (!c)
				end = true;
			out[20 + i] = (uint8_t)c;
		}
	}
}

void CR_New(uint8_t out[CR_SIZE], const ChFields *f)
{
	uint8_t zero[CR_SIZE];

	for (unsigned i = 0; i < CR_SIZE; i++)
		zero[i] = 0;
	CR_Write(out, zero, f, f, true);
}

/* ------------------------------------------------------------------------------------------- the limits */
bool CR_TxOk(uint32_t f)
{
	return f >= CR_F_MIN && f <= CR_F_MAX;
}

bool CR_RxOk(uint32_t f)
{
	return CR_TxOk(f) && !(f > 66000000u && f < 84000000u);
}

bool CR_NameOk(const char *s)
{
	int n = 0;

	for (; s[n]; n++)
		if ((uint8_t)s[n] < 0x20u || (uint8_t)s[n] > 0x7Eu || n >= (int)CR_NAME_MAX)
			return false;
	return true;
}

static bool tone_ok(uint16_t t)
{
	return !t || TONE_Kind(t) != TONE_NONE;
}

const char *CR_Problem(const ChFields *f)
{
	if (!CR_RxOk(f->rx))
		return "Receive: out of range";
	if (f->tx && !CR_TxOk(f->tx))
		return "Transmit: out of range";
	if (!tone_ok(f->rx_tone) || !tone_ok(f->tx_tone))
		return "Not a tone";
	if (!CR_NameOk(f->name))
		return "Name: 12 letters";
	return 0;
}

/* ------------------------------------------------------------------------------------------- typing */
static uint32_t value(const char *d, uint8_t n)
{
	uint32_t v = 0;

	for (uint8_t i = 0; i < n; i++)
		v = v * 10u + (uint32_t)(d[i] - '0');
	return v;
}

uint32_t CR_TypedFreq(const char *d, uint8_t n)
{
	uint32_t v;

	if (!n || n > 7)
		return 0;
	v = value(d, n);
	if (n == 7)                                         /* 100 Hz: as typed, or 6.25 kHz within 50 Hz (util.c) */
		return wx_snap_fine(v * 10u);
	for (uint8_t i = n; i < 6; i++)                     /* kHz, the first three digits MHz */
		v *= 10u;
	return wx_snap_entry(v * 100u);
}

uint32_t CR_TypedOffset(const char *d, uint8_t n)
{
	return n && n <= 6 ? value(d, n) * 100u : 0;
}

uint16_t CR_TypedTone(const char *d, uint8_t n)
{
	uint32_t v;

	if (!n || n > 4)
		return 0xFFFFu;
	v = value(d, n);
	if (!v)
		return 0;                                       /* 0: Off */
	for (unsigned i = 0; i < TONE_CTCSS_COUNT; i++)
		if (TONE_Ctcss[i] == v || TONE_Ctcss[i] == v * 10u)   /* 885 is 88.5; 100 and 1000 are 100.0 */
			return TONE_Ctcss[i];
	if (n == 3 && d[0] <= '7' && d[1] <= '7' && d[2] <= '7') {
		uint16_t code = (uint16_t)((d[0] - '0') * 64 + (d[1] - '0') * 8 + (d[2] - '0'));
		for (unsigned i = 0; i < TONE_DCS_COUNT; i++)
			if (TONE_DcsCodes[i] == code)
				return (uint16_t)(i + 1u);              /* normal; * turns it over */
	}
	return 0xFFFFu;
}

uint16_t CR_ToneFlip(uint16_t t)
{
	switch (TONE_Kind(t)) {
	case TONE_DCS_N: return (uint16_t)(t + TONE_DCS_COUNT);
	case TONE_DCS_I: return (uint16_t)(t - TONE_DCS_COUNT);
	default:         return t;
	}
}

uint32_t CR_StdOffset(uint32_t rx)
{
	if (rx >= 22000000u && rx < 22500000u)
		return 160000u;                                 /* 1.25 m: 1.6 MHz */
	if (rx >= 90200000u && rx < 92800000u)
		return 1200000u;                                /* 33 cm: 12 MHz */
	return rx < 30000000u ? 60000u : 500000u;           /* 2 m and below 600 kHz; 70 cm, GMRS 5 MHz */
}

int8_t CR_OffsetDir(const ChFields *f, uint32_t *off)
{
	*off = 0;
	if (!f->tx)
		return 2;
	if (f->tx == f->rx)
		return 0;
	*off = f->tx > f->rx ? f->tx - f->rx : f->rx - f->tx;
	return f->tx > f->rx ? 1 : -1;
}

uint32_t CR_TxFrom(uint32_t rx, int8_t dir, uint32_t off)
{
	if (dir == 0)
		return rx;
	if (dir == 1)
		return rx + off <= CR_F_MAX && rx + off >= rx ? rx + off : 0;
	if (dir == -1)
		return rx > off && rx - off >= CR_F_MIN ? rx - off : 0;
	return 0;
}
