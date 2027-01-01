/* WaveX Mini / wavexradio.com: AX.25 UI frames (ax25.h). Our own code. */
#include "wavex/ax25.h"

uint16_t AX_Fcs(const uint8_t *p, unsigned n)   /* CRC-16/X.25: reflected 0x1021, from 0xFFFF, inverted */
{
	uint16_t c = 0xFFFFu;

	while (n--) {
		c ^= *p++;
		for (int i = 0; i < 8; i++)
			c = (uint16_t)(c & 1u ? (c >> 1) ^ 0x8408u : c >> 1);
	}
	return (uint16_t)(c ^ 0xFFFFu);
}

/* ------------------------------------------------------------------------------------------- receiving
 * The burst starts right after the chip's sync word, two flags: as if a flag had just ended (the shift register holds
 * one). The first bit after a flag is a 0 whatever comes (another flag, or an address's first bit, which is 0 as the
 * characters are shifted left), so the first tone is a change: that gives NRZI its start. Flags are found in the last
 * eight bits (0x7E, the first bit lowest); seven 1s abort; a 0 after five 1s is dropped (stuffing). Seven of a closing
 * flag's bits were taken as data before it was known to be one: they are exactly the byte being built, so a frame ends
 * on whole bytes with seven bits pending. */
#define AX_NOISE_BITS ((AX_MAX + 4u) * 8u * 6u / 5u)

void AX_RxStart(AxRx *r)
{
	r->n = 0;
	r->byte = 0;
	r->nbits = 0;
	r->sr = 0x7E;                      /* a flag has just ended (the chip's sync) */
	r->prev = 0xFF;
	r->in = true;
	r->since = 0;
}

static uint16_t rx_bit(AxRx *r, uint8_t tone)
{
	uint8_t bit;
	uint16_t len = 0;

	if (r->prev == 0xFF)
		bit = 0;                       /* the first bit after a flag: a 0 (see above) */
	else
		bit = tone == r->prev;         /* NRZI: the same tone a 1, a change a 0 */
	r->prev = tone;
	r->sr = (uint8_t)(r->sr >> 1 | bit << 7);
	if (r->since < 0xFFFFu)
		r->since++;
	if (r->sr == 0x7Eu) {              /* a flag: a frame may end here */
		r->flags++;
		if (r->in && r->nbits == 7u && r->n >= AX_MIN) {
			uint16_t fcs = AX_Fcs(r->buf, r->n - 2u);
			if (fcs == (uint16_t)(r->buf[r->n - 2u] | r->buf[r->n - 1u] << 8)) {
				r->frames++;
				len = (uint16_t)(r->n - 2u);
			} else
				r->bad++;
		}
		r->in = true;
		r->n = 0;
		r->nbits = 0;
		r->since = 0;
		return len;
	}
	if ((r->sr & 0xFEu) == 0xFEu) {    /* seven 1s: abort (or a carrier with nothing on it) */
		r->in = false;
		return 0;
	}
	if (!r->in)
		return 0;
	if ((r->sr & 0xFCu) == 0x7Cu)      /* a 0 after five 1s: stuffed, dropped */
		return 0;
	r->byte = (uint8_t)(r->byte >> 1 | bit << 7);
	if (++r->nbits == 8u) {
		if (r->n < AX_MAX)
			r->buf[r->n++] = r->byte;
		else
			r->in = false;             /* too long for a frame: noise */
		r->nbits = 0;
	}
	if (r->since > AX_NOISE_BITS)
		r->in = false;
	return 0;
}

void AX_RxFree(AxRx *r)
{
	AX_RxStart(r);
	r->sr = 0;
	r->in = false;                     /* waits for a flag */
}

uint16_t AX_RxTone(AxRx *r, uint8_t tone) { return rx_bit(r, tone ? 1u : 0u); }

uint16_t AX_RxByte(AxRx *r, uint8_t tones)
{
	uint16_t got = 0, len;

	for (int i = 7; i >= 0; i--) {
		len = rx_bit(r, (uint8_t)(tones >> i & 1u));
		if (len)
			got = len;
	}
	return got;
}

bool AX_RxIdle(const AxRx *r)
{
	return r->since > 48u && (!r->in || r->n == 0);
}

/* ------------------------------------------------------------------------------------------- addresses */
static bool addr_char(char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

bool AX_Parse(const uint8_t *f, uint16_t len, AxAddr *a, uint8_t *n, uint16_t *info)
{
	uint16_t i = 0;
	uint8_t k = 0;

	for (;;) {
		uint8_t m = 0;
		if (i + 7u > len || k >= AX_ADDR_MAX)
			return false;
		for (unsigned j = 0; j < 6u; j++) {
			char c = (char)(f[i + j] >> 1);
			if (f[i + j] & 1u)
				return false;          /* the end bit inside a call: not an address */
			if (c == ' ')
				continue;
			if (!addr_char(c))
				return false;
			a[k].call[m++] = c;
		}
		a[k].call[m] = 0;
		a[k].ssid = (uint8_t)(f[i + 6u] >> 1 & 15u);
		a[k].h = (f[i + 6u] & 0x80u) != 0;
		k++;
		i = (uint16_t)(i + 7u);
		if (!m)
			return false;
		if (f[i - 1u] & 1u)
			break;
	}
	if (k < 2u || i + 2u > len)
		return false;
	*n = k;
	*info = (uint16_t)(i + 2u);
	return f[i] == 0x03u && f[i + 1u] == 0xF0u;
}

void AX_AddrText(char *b, const AxAddr *a)
{
	int n = 0;

	for (const char *c = a->call; *c; c++)
		b[n++] = *c;
	if (a->ssid) {
		b[n++] = '-';
		if (a->ssid >= 10u)
			b[n++] = '1';
		b[n++] = (char)('0' + a->ssid % 10u);
	}
	b[n] = 0;
}

bool AX_ParseCall(const char *s, AxAddr *a)
{
	uint8_t m = 0;

	a->ssid = 0;
	a->h = false;
	while (*s && *s != '-') {
		char c = *s++;
		if (c >= 'a' && c <= 'z')
			c = (char)(c - 'a' + 'A');
		if (!addr_char(c) || m >= 6u)
			return false;
		a->call[m++] = c;
	}
	a->call[m] = 0;
	if (!m)
		return false;
	if (*s == '-') {
		unsigned v = 0, d = 0;
		for (s++; *s; s++, d++) {
			if (*s < '0' || *s > '9' || d >= 2u)
				return false;
			v = v * 10u + (unsigned)(*s - '0');
		}
		if (!d || v > 15u)
			return false;
		a->ssid = (uint8_t)v;
	}
	return true;
}

/* ------------------------------------------------------------------------------------------- transmitting */
uint16_t AX_Build(uint8_t *f, uint16_t max, const AxAddr *a, uint8_t n, const char *info)
{
	uint16_t i = 0, fcs;

	if (n < 2u || n > AX_ADDR_MAX)
		return 0;
	for (uint8_t k = 0; k < n; k++) {
		const char *c = a[k].call;
		if (i + 7u > max)
			return 0;
		for (unsigned j = 0; j < 6u; j++) {
			char ch = *c ? *c++ : ' ';
			f[i++] = (uint8_t)(ch << 1);
		}
		/* the SSID byte: the C bit on the destination (a command), the H bit as given on the path, RR = 11 */
		f[i++] = (uint8_t)(0x60u | (a[k].ssid & 15u) << 1 | (k == 0 || (k >= 2u && a[k].h) ? 0x80u : 0u)
		                   | (k + 1u == n ? 1u : 0u));
	}
	if (i + 2u > max)
		return 0;
	f[i++] = 0x03;
	f[i++] = 0xF0;
	while (*info) {
		if (i + 2u >= max)
			return 0;
		f[i++] = (uint8_t)*info++;
	}
	if (i + 2u > max)
		return 0;
	fcs = AX_Fcs(f, i);
	f[i++] = (uint8_t)fcs;
	f[i++] = (uint8_t)(fcs >> 8);
	return i;
}

void AX_TxStart(AxTx *t, const uint8_t *f, uint16_t n, uint16_t lead_flags, uint16_t tail_flags)
{
	t->f = f;
	t->n = n;
	t->i = 0;
	t->bit = 0;
	t->ones = 0;
	t->phase = 0;
	t->flags = lead_flags;
	t->tail = tail_flags;
	t->tone = 1;
	t->bits = 0;
}

/* the next data bit, unstuffed: flags, then the frame with a 0 after every five 1s, then flags; -1 at the end */
static int tx_data_bit(AxTx *t)
{
	int b;

	for (;;) {
		switch (t->phase) {
		case 0:                         /* leading flags */
		case 2:                         /* closing flags */
			if (!t->flags) {
				if (t->phase == 2) {
					t->phase = 3;
					return -1;
				}
				t->phase = 1;
				t->ones = 0;
				t->bit = 0;
				continue;
			}
			b = 0x7E >> t->bit & 1;
			if (++t->bit == 8u) {
				t->bit = 0;
				t->flags--;
			}
			return b;
		case 1:                         /* the frame */
			if (t->ones == 5u) {        /* five 1s in a row: a stuffed 0 */
				t->ones = 0;
				return 0;
			}
			if (t->i >= t->n) {
				t->phase = 2;
				t->flags = t->tail;
				t->bit = 0;
				continue;
			}
			b = t->f[t->i] >> t->bit & 1;
			if (++t->bit == 8u) {
				t->bit = 0;
				t->i++;
			}
			t->ones = (uint8_t)(b ? t->ones + 1u : 0u);
			return b;
		default:
			return -1;
		}
	}
}

int AX_TxNext(AxTx *t)
{
	int b = tx_data_bit(t);

	if (b < 0)
		return -1;
	if (!b)
		t->tone ^= 1u;                  /* NRZI: a 0 changes the tone */
	t->bits++;
	return t->tone;
}
