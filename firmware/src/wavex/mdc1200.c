/* WaveX Mini / wavexradio.com: MDC-1200 caller IDs (mdc1200.h). Our own code. */
#include "wavex/mdc1200.h"

uint16_t MDC_Crc(const uint8_t *p, unsigned n)   /* CRC-16/CCITT reflected, from 0, inverted at the end */
{
	uint16_t c = 0;

	while (n--) {
		c ^= *p++;
		for (int i = 0; i < 8; i++)
			c = (uint16_t)(c & 1u ? (c >> 1) ^ 0x8408u : c >> 1);
	}
	return (uint16_t)(c ^ 0xFFFFu);
}

bool MDC_TwoBlocks(uint8_t op) { return op == 0x35u || op == 0x55u; }

bool MDC_Block(const uint8_t raw[MDC_RAW_LEN], uint8_t prev, bool inv, MdcBlock *b)
{
	uint8_t t[112], u[56], s[56], d[6];
	uint8_t fixed = 0;

	/* the precoding undone: a 1 from the chip (1200 Hz) is "the same as the bit before" */
	prev &= 1u;
	for (unsigned i = 0; i < 112u; i++) {
		uint8_t r = (uint8_t)(raw[i >> 3] >> (7u - (i & 7u)) & 1u);
		if (inv)
			r ^= 1u;
		prev = (uint8_t)(prev ^ r ^ 1u);
		t[i] = prev;
	}
	/* the interleaving undone: bit n of the block went out at place 16 x (n mod 7) + n / 7; the first 56 bits are the
	 * data, the next 56 the parity */
	for (unsigned n = 0; n < 56u; n++)
		u[n] = t[16u * (n % 7u) + n / 7u];
	for (unsigned k = 0; k < 56u; k++) {
		unsigned n = 56u + k;
		uint8_t p = t[16u * (n % 7u) + n / 7u];
		s[k] = (uint8_t)(p ^ u[k] ^ (k >= 2u ? u[k - 2u] : 0u) ^ (k >= 5u ? u[k - 5u] : 0u) ^ (k >= 6u ? u[k - 6u] : 0u));
	}
	/* majority-logic decoding: data bit k is in the checks k, k+2, k+5 and k+6, and no other bit is in two of them, so
	 * three or four failing checks mean bit k is wrong (up to two errors in a span are put right). Bits 0-47 (op to the
	 * CRC) all have their four checks. */
	for (unsigned k = 0; k + 6u < 56u; k++)
		if (s[k] + s[k + 2u] + s[k + 5u] + s[k + 6u] >= 3) {
			u[k] ^= 1u;
			s[k] ^= 1u;
			s[k + 2u] ^= 1u;
			s[k + 5u] ^= 1u;
			s[k + 6u] ^= 1u;
			fixed++;
		}
	for (unsigned i = 0; i < 6u; i++) {
		d[i] = 0;
		for (unsigned j = 0; j < 8u; j++)
			d[i] |= (uint8_t)(u[i * 8u + j] << j);       /* least significant bit first */
	}
	if (MDC_Crc(d, 4) != (uint16_t)(d[4] | d[5] << 8))
		return false;
	b->op = d[0];
	b->arg = d[1];
	b->unit = (uint16_t)(d[2] << 8 | d[3]);
	for (unsigned i = 0; i < 4u; i++)
		b->ex[i] = d[i];
	b->last = t[111];
	b->fixed = fixed;
	return true;
}

/* the ops and args the public lists give (PTT ID 01, emergency 00, its acknowledgement 20, radio check 63 / 03, remote
 * monitor 11, stun and revive 2B / 0B, status 22 / 06 / 46, message 07 / 47 / 23, calls 35 and 55); anything else is
 * shown as its number */
const char *MDC_What(uint8_t op, uint8_t arg, uint8_t *kind)
{
	*kind = MDC_K_OTHER;
	switch (op) {
	case 0x01: *kind = MDC_K_ID;     return "PTT ID";
	case 0x00: *kind = MDC_K_EMERG;  return "EMERGENCY";
	case 0x20: *kind = MDC_K_ACK;    return "Emergency ack";
	case 0x63:                       return "Radio check";
	case 0x03: *kind = MDC_K_ACK;    return "Check ack";
	case 0x11:                       return "Remote monitor";
	case 0x2B:                       return arg == 0x0Cu ? "Revive" : "Stun";
	case 0x0B: *kind = MDC_K_ACK;    return "Stun ack";
	case 0x22: *kind = MDC_K_STATUS; return "Status request";
	case 0x06:
	case 0x46: *kind = MDC_K_STATUS; return "Status";
	case 0x07:
	case 0x47: *kind = MDC_K_STATUS; return "Message";
	case 0x23: *kind = MDC_K_ACK;    return "Message ack";
	case 0x35:
	case 0x55: *kind = MDC_K_CALL;   return "Call";
	default:                         return 0;
	}
}

void MDC_LogClear(MdcLog *l)
{
	l->n = 0;
}

/* the same unit, op, arg (and caller) again: counted on its line, which comes to the top; else a new line on top (the
 * oldest goes when the list is full) */
void MDC_LogAdd(MdcLog *l, const MdcHeard *h)
{
	MdcHeard e = *h;
	unsigned at = l->n;

	for (unsigned i = 0; i < l->n; i++) {
		const MdcHeard *o = &l->e[i];
		if (o->unit == h->unit && o->op == h->op && o->arg == h->arg && o->two == h->two && o->from == h->from) {
			e.n = (uint8_t)(o->n < 99u ? o->n + 1u : 99u);
			at = i;
			break;
		}
	}
	if (at == l->n) {
		e.n = 1;
		if (l->n < MDC_LOG_N)
			l->n++;
		at = l->n - 1u;              /* the oldest kept line (or the new last one) makes the room */
	}
	for (unsigned i = at; i > 0; i--)
		l->e[i] = l->e[i - 1u];
	l->e[0] = e;
}
