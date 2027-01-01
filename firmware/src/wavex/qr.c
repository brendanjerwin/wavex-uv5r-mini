/* WaveX Mini / wavexradio.com: a QR code encoder (qr.h). Our own code, written from the structure ISO/IEC 18004
 * describes: the data in byte mode (mode 0100, an 8-bit count), padded with EC 11; Reed-Solomon over GF(256)
 * (x^8 + x^4 + x^3 + x^2 + 1) per block, the blocks interleaved; finder, timing and alignment patterns, the dark
 * module; the codewords placed in the two-column zigzag from the bottom right; each of the 8 masks tried with the four
 * penalty rules and the lowest kept; the format information (BCH 15,5, generator 0x537, XOR 0x5412) in both places.
 * Versions 1-5 have one alignment pattern, no version information and 0 or 7 remainder bits. */
#include "wavex/qr.h"

/* per version 1-5: all codewords; for L and M: the error-correction codewords per block, and the blocks (equal) */
static const uint8_t TOTAL[QR_MAXV] = { 26, 44, 70, 100, 134 };
static const uint8_t EC_LEN[QR_MAXV][2] = { { 7, 10 }, { 10, 16 }, { 15, 26 }, { 20, 18 }, { 26, 24 } };
static const uint8_t BLOCKS[QR_MAXV][2] = { { 1, 1 }, { 1, 1 }, { 1, 1 }, { 1, 2 }, { 1, 2 } };

static uint8_t data_cw(uint8_t v, uint8_t e) { return (uint8_t)(TOTAL[v - 1] - EC_LEN[v - 1][e] * BLOCKS[v - 1][e]); }

uint8_t QR_Capacity(uint8_t v, uint8_t e)
{
	return v >= 1 && v <= QR_MAXV && e <= QR_ECL_M ? (uint8_t)(data_cw(v, e) - 2u) : 0;   /* 4 + 8 bits of header */
}

/* ------------------------------------------------------------------------------------------- the module grid */
static void set(QrCode *q, int x, int y, bool dark)
{
	unsigned i = (unsigned)(y * q->size + x);
	if (dark)
		q->m[i >> 3] |= (uint8_t)(1u << (i & 7u));
	else
		q->m[i >> 3] &= (uint8_t)~(1u << (i & 7u));
}

bool QR_Dark(const QrCode *q, int x, int y)
{
	unsigned i;
	if (x < 0 || y < 0 || x >= q->size || y >= q->size)
		return false;
	i = (unsigned)(y * q->size + x);
	return (q->m[i >> 3] >> (i & 7u)) & 1u;
}

/* the function patterns, the format areas and the dark module (not data) */
static bool is_func(const QrCode *q, int x, int y)
{
	int n = q->size;
	if (x <= 8 && y <= 8)
		return true;                              /* top left: finder, separator, format */
	if (x >= n - 8 && y <= 8)
		return true;                              /* top right, and the format's row 8 */
	if (x <= 8 && y >= n - 8)
		return true;                              /* bottom left, column 8 and the dark module */
	if (x == 6 || y == 6)
		return true;                              /* timing */
	if (q->ver >= 2) {                            /* the one alignment pattern, centred n - 7, n - 7 */
		int c = n - 7;
		if (x >= c - 2 && x <= c + 2 && y >= c - 2 && y <= c + 2)
			return true;
	}
	return false;
}

static int iabs(int v) { return v < 0 ? -v : v; }

static void finder(QrCode *q, int cx, int cy)
{
	for (int dy = -4; dy <= 4; dy++)
		for (int dx = -4; dx <= 4; dx++) {
			int x = cx + dx, y = cy + dy, d = iabs(dx) > iabs(dy) ? iabs(dx) : iabs(dy);
			if (x >= 0 && y >= 0 && x < q->size && y < q->size)
				set(q, x, y, d != 2 && d != 4);   /* 3 x 3 dark, a light ring, a dark ring, the light separator */
		}
}

static void functions(QrCode *q)
{
	int n = q->size;

	for (int i = 0; i < n; i++) {
		set(q, 6, i, i % 2 == 0);
		set(q, i, 6, i % 2 == 0);
	}
	finder(q, 3, 3);
	finder(q, n - 4, 3);
	finder(q, 3, n - 4);
	if (q->ver >= 2)
		for (int dy = -2; dy <= 2; dy++)
			for (int dx = -2; dx <= 2; dx++)
				set(q, n - 7 + dx, n - 7 + dy, (iabs(dx) > iabs(dy) ? iabs(dx) : iabs(dy)) != 1);
	set(q, 8, n - 8, true);                       /* the dark module */
}

/* the format information: the level's two bits (L 01, M 00) and the mask, BCH-coded, XOR 0x5412 */
static void format(QrCode *q, uint8_t mask)
{
	unsigned d = (unsigned)((q->ecl == QR_ECL_L ? 1u : 0u) << 3 | mask), r = d, bits;
	int n = q->size;

	for (int i = 0; i < 10; i++)
		r = (r << 1) ^ ((r >> 9) * 0x537u);
	bits = (d << 10 | (r & 0x3FFu)) ^ 0x5412u;
	for (int i = 0; i <= 5; i++)
		set(q, 8, i, (bits >> i) & 1u);
	set(q, 8, 7, (bits >> 6) & 1u);
	set(q, 8, 8, (bits >> 7) & 1u);
	set(q, 7, 8, (bits >> 8) & 1u);
	for (int i = 9; i < 15; i++)
		set(q, 14 - i, 8, (bits >> i) & 1u);
	for (int i = 0; i < 8; i++)
		set(q, n - 1 - i, 8, (bits >> i) & 1u);
	for (int i = 8; i < 15; i++)
		set(q, 8, n - 15 + i, (bits >> i) & 1u);
	set(q, 8, n - 8, true);
}

static bool mask_bit(uint8_t m, int x, int y)
{
	switch (m) {
	case 0:  return (x + y) % 2 == 0;
	case 1:  return y % 2 == 0;
	case 2:  return x % 3 == 0;
	case 3:  return (x + y) % 3 == 0;
	case 4:  return (x / 3 + y / 2) % 2 == 0;
	case 5:  return x * y % 2 + x * y % 3 == 0;
	case 6:  return (x * y % 2 + x * y % 3) % 2 == 0;
	default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
	}
}

static void apply_mask(QrCode *q, uint8_t m)
{
	for (int y = 0; y < q->size; y++)
		for (int x = 0; x < q->size; x++)
			if (!is_func(q, x, y) && mask_bit(m, x, y))
				set(q, x, y, !QR_Dark(q, x, y));
}

/* ------------------------------------------------------------------------------------------- the penalty
 * N1: a run of 5 or more in a row or column, 3 + (run - 5); N2: each 2 x 2 block of one colour, 3; N3: 1:1:3:1:1
 * (dark light dark dark dark light dark) with 4 light on either side, the outside counted light, 40; N4: 10 for each
 * full 5 % the dark share is away from 50 %. */
static bool at(const QrCode *q, int x, int y, bool col) { return col ? QR_Dark(q, y, x) : QR_Dark(q, x, y); }

static uint32_t line_penalty(const QrCode *q, int i, bool col)
{
	static const uint8_t PAT[7] = { 1, 0, 1, 1, 1, 0, 1 };
	uint32_t p = 0;
	int n = q->size, run = 0;
	bool prev = false;

	for (int k = 0; k < n; k++) {
		bool d = at(q, k, i, col);
		if (k && d == prev)
			run++;
		else {
			if (run >= 5)
				p += 3u + (uint32_t)(run - 5);
			run = 1;
			prev = d;
		}
	}
	if (run >= 5)
		p += 3u + (uint32_t)(run - 5);
	for (int k = -4; k + 7 <= n + 4; k++) {       /* the finder-like pattern starting at k */
		bool hit = true, before = true, after = true;
		for (int j = 0; j < 7 && hit; j++)
			hit = (k + j >= 0 && k + j < n ? at(q, k + j, i, col) : false) == (PAT[j] != 0);
		if (!hit)
			continue;
		for (int j = 1; j <= 4; j++) {
			if (k - j >= 0 && k - j < n && at(q, k - j, i, col))
				before = false;
			if (k + 6 + j >= 0 && k + 6 + j < n && at(q, k + 6 + j, i, col))
				after = false;
		}
		if (before)
			p += 40u;
		if (after)
			p += 40u;
	}
	return p;
}

static uint32_t penalty(const QrCode *q)
{
	uint32_t p = 0, dark = 0, all = (uint32_t)q->size * q->size, k;
	int n = q->size;

	for (int i = 0; i < n; i++)
		p += line_penalty(q, i, false) + line_penalty(q, i, true);
	for (int y = 0; y < n; y++)
		for (int x = 0; x < n; x++) {
			bool d = QR_Dark(q, x, y);
			dark += d;
			if (x + 1 < n && y + 1 < n && d == QR_Dark(q, x + 1, y) && d == QR_Dark(q, x, y + 1)
			    && d == QR_Dark(q, x + 1, y + 1))
				p += 3u;
		}
	k = (dark * 20u > all * 10u ? dark * 20u - all * 10u : all * 10u - dark * 20u) / all;   /* |dark% - 50| / 5 */
	return p + k * 10u;
}

/* ------------------------------------------------------------------------------------------- Reed-Solomon */
static uint8_t gf_mul(uint8_t a, uint8_t b)
{
	unsigned z = 0;
	for (int i = 7; i >= 0; i--) {
		z = (z << 1) ^ ((z >> 7) * 0x11Du);
		z ^= ((b >> i) & 1u) * a;
	}
	return (uint8_t)z;
}

/* the remainder of data x^n divided by the generator (x - 1)(x - 2)(x - 4)...(x - 2^(n-1)) */
static void rs(const uint8_t *data, uint8_t len, uint8_t n, uint8_t *ec)
{
	uint8_t gen[32], root = 1;

	for (unsigned i = 0; i < n; i++)
		gen[i] = 0;
	gen[n - 1] = 1;
	for (unsigned i = 0; i < n; i++) {
		for (unsigned j = 0; j < n; j++) {
			gen[j] = gf_mul(gen[j], root);
			if (j + 1u < n)
				gen[j] ^= gen[j + 1];
		}
		root = gf_mul(root, 2);
	}
	for (unsigned i = 0; i < n; i++)
		ec[i] = 0;
	for (unsigned i = 0; i < len; i++) {
		uint8_t f = data[i] ^ ec[0];
		for (unsigned j = 0; j + 1u < n; j++)
			ec[j] = ec[j + 1];
		ec[n - 1] = 0;
		for (unsigned j = 0; j < n; j++)
			ec[j] ^= gf_mul(gen[j], f);
	}
}

/* ------------------------------------------------------------------------------------------- the encoder */
static void put_bits(uint8_t *b, unsigned *pos, uint32_t v, unsigned n)
{
	for (int i = (int)n - 1; i >= 0; i--, (*pos)++)
		if ((v >> i) & 1u)
			b[*pos >> 3] |= (uint8_t)(0x80u >> (*pos & 7u));
}

bool QR_Encode(QrCode *q, const uint8_t *data, uint16_t len, int force, uint8_t ecl_max)
{
	uint8_t cw[134], all[134], v, e = QR_ECL_L, nd, ne, nb, per;
	unsigned pos = 0, k = 0, bit = 0;
	uint32_t best_p = 0xFFFFFFFFu;
	int best = 0;

	for (v = 1; v <= QR_MAXV; v++) {
		if (ecl_max >= QR_ECL_M && len <= QR_Capacity(v, QR_ECL_M)) {
			e = QR_ECL_M;
			break;
		}
		if (len <= QR_Capacity(v, QR_ECL_L)) {
			e = QR_ECL_L;
			break;
		}
	}
	if (v > QR_MAXV)
		return false;
	q->ver = v;
	q->ecl = e;
	q->size = (uint8_t)(17u + 4u * v);
	nd = data_cw(v, e);
	ne = EC_LEN[v - 1][e];
	nb = BLOCKS[v - 1][e];
	per = (uint8_t)(nd / nb);
	/* the data: mode, count, bytes, terminator, then whole bytes and the pad codewords */
	for (unsigned i = 0; i < sizeof cw; i++)
		cw[i] = 0;
	put_bits(cw, &pos, 4u, 4);
	put_bits(cw, &pos, len, 8);
	for (unsigned i = 0; i < len; i++)
		put_bits(cw, &pos, data[i], 8);
	pos += (unsigned)nd * 8u - pos < 4u ? (unsigned)nd * 8u - pos : 4u;
	pos = (pos + 7u) & ~7u;
	for (unsigned i = pos / 8u, pad = 0; i < nd; i++, pad ^= 1u)
		cw[i] = pad ? 0x11u : 0xECu;
	/* the blocks' error correction, then everything interleaved: data a codeword from each block in turn, then EC */
	for (unsigned i = 0; i < per; i++)
		for (unsigned b = 0; b < nb; b++)
			all[k++] = cw[b * per + i];
	for (unsigned b = 0; b < nb; b++) {
		uint8_t ec[32];
		rs(cw + b * per, per, ne, ec);
		for (unsigned i = 0; i < ne; i++)
			all[nd + i * nb + b] = ec[i];
	}
	k = TOTAL[v - 1];
	/* the grid: functions, then the codewords in the zigzag (upwards in the first pair of columns, from the right) */
	for (unsigned i = 0; i < sizeof q->m; i++)
		q->m[i] = 0;
	functions(q);
	for (int right = q->size - 1; right >= 1; right -= 2) {
		if (right == 6)
			right = 5;
		for (int vert = 0; vert < q->size; vert++)
			for (int j = 0; j < 2; j++) {
				int x = right - j, y = ((right + 1) & 2) == 0 ? q->size - 1 - vert : vert;
				if (is_func(q, x, y))
					continue;
				set(q, x, y, bit < k * 8u && ((all[bit >> 3] >> (7u - (bit & 7u))) & 1u));
				bit++;                            /* (the remainder bits stay light) */
			}
	}
	/* the mask: the one asked for, or the lowest penalty */
	if (force >= 0 && force <= 7)
		best = force;
	else
		for (int m = 0; m < 8; m++) {
			uint32_t p;
			apply_mask(q, (uint8_t)m);
			format(q, (uint8_t)m);
			p = penalty(q);
			apply_mask(q, (uint8_t)m);            /* (the mask undone: it is its own inverse) */
			if (p < best_p) {
				best_p = p;
				best = m;
			}
		}
	apply_mask(q, (uint8_t)best);
	format(q, (uint8_t)best);
	q->mask = (uint8_t)best;
	return true;
}
