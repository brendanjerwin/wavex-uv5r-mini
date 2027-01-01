/* WaveX Mini / wavexradio.com: TIME MACHINE's store (tmring.h). Our own code. */
#include "wavex/tmring.h"
#include "wavex/wx.h"
#include "driver/extflash.h"

#define SEC(n)  (TM_BASE + (uint32_t)(n) * 0x1000u)
#define REC     64u
static const char MARK[20] = { 'W', 'a', 'v', 'e', 'X', ' ', 'T', 'i', 'm', 'e', ' ', 'm', 'a', 'c', 'h', 'i', 'n',
                               'e', ' ', '1' };

static struct {
	bool        rec;
	uint8_t     sec, last, slot;         /* the sector open (0: none yet), the newest before, the next row's slot */
	uint16_t    rec_id, rows;
	uint32_t    seq, t0, base, center, span, clock;
	uint8_t     cols;
	const char *why;
} s;

/* ------------------------------------------------------------------------------------------- the flash, fenced */
static bool inside(uint32_t a, uint32_t n) { return a >= TM_BASE && a < TM_END && n <= TM_END - a; }

static int prog(uint32_t a, const uint8_t *b, uint32_t n)
{
	if (!inside(a, n) || BATT_Empty())
		return -1;
	return EXTFLASH_Program(a, b, n);
}

static int erase(uint8_t sec)
{
	if (sec >= TM_SECTORS || BATT_Empty())
		return -1;
	return EXTFLASH_Erase4K(SEC(sec));
}

static bool blank(uint32_t a, uint32_t n)
{
	uint8_t b[64];
	while (n) {
		uint32_t k = n < sizeof b ? n : sizeof b;
		EXTFLASH_Read(a, b, k);
		for (uint32_t i = 0; i < k; i++)
			if (b[i] != 0xFF)
				return false;
		a += k;
		n -= k;
	}
	return true;
}

static uint32_t get32(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }
static void put32(uint8_t *b, uint32_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24); }

/* ------------------------------------------------------------------------------------------- the space */
uint8_t TM_Space(void)
{
	uint8_t b[20];
	bool mark = true;

	EXTFLASH_Read(TM_BASE, b, sizeof b);
	for (unsigned i = 0; i < sizeof b; i++)
		if (b[i] != (uint8_t)MARK[i])
			mark = false;
	if (mark)
		return TMS_OURS;
	return blank(TM_BASE, TM_END - TM_BASE) ? TMS_BLANK : TMS_FOREIGN;
}

bool TM_Wipe(uint8_t sector) { return erase(sector) == 0; }

bool TM_Claim(void)
{
	if (!blank(SEC(0), 0x1000u))
		return false;
	return prog(SEC(0), (const uint8_t *)MARK, sizeof MARK) == 0;
}

/* ------------------------------------------------------------------------------------------- heads and rows */
/* a sector's head: "WXTM", layout 1, -, the recording (2), its sequence number and that complemented (4 + 4), the
 * centre and the span (10 Hz, 4 + 4), its start (0.5 s from the recording's start), the clock at the recording's start */
static bool head_read(uint8_t sec, TmSec *t)
{
	uint8_t b[32];
	uint32_t seq;

	EXTFLASH_Read(SEC(sec), b, sizeof b);
	seq = get32(b + 8);
	t->ok = b[0] == 'W' && b[1] == 'X' && b[2] == 'T' && b[3] == 'M' && b[4] == 1u && (seq ^ get32(b + 12)) == 0xFFFFFFFFu
	        && seq && seq != 0xFFFFFFFFu;
	t->cols = b[5] && b[5] <= TM_COLS ? b[5] : TM_COLS;
	t->rec = (uint16_t)(b[6] | b[7] << 8);
	t->seq = seq;
	t->center = get32(b + 16);
	t->span = get32(b + 20);
	t->base = get32(b + 24);
	t->clock = get32(b + 28);
	return t->ok;
}

/* the check byte: a blank row, or a body half erased, doesn't pass */
static uint8_t check(const uint8_t *r)
{
	uint8_t c = 0x5Au;
	for (unsigned i = 1; i < REC; i++)
		if (i != 3u)
			c = (uint8_t)((c << 1 | c >> 7) ^ r[i]);
	return c;
}

void TM_Pack(uint8_t *r, const uint8_t *lvl, uint8_t floor, uint8_t t)
{
	r[0] = 0x00;                                   /* the commit byte (programmed last) */
	r[1] = t;
	r[2] = floor;
	for (unsigned i = 0; i < TM_COLS; i += 2) {
		uint8_t c[2];
		for (unsigned k = 0; k < 2; k++) {
			uint8_t v = lvl[i + k];
			unsigned d = v > floor ? (unsigned)(v - floor) / 3u : 0u;
			c[k] = v ? (uint8_t)(1u + (d > 14u ? 14u : d)) : 0u;
		}
		r[4 + i / 2] = (uint8_t)(c[0] << 4 | c[1]);
	}
	r[3] = check(r);
}

bool TM_Unpack(const uint8_t *r, uint8_t *lvl, uint8_t *t, uint8_t *floor)
{
	if (r[0] != 0x00 || r[3] != check(r))
		return false;
	if (floor)
		*floor = r[2];
	for (unsigned i = 0; i < TM_COLS; i++) {
		uint8_t c = i & 1u ? r[4 + i / 2] & 15u : r[4 + i / 2] >> 4;
		unsigned v = r[2] + (c - 1u) * 3u + 1u;
		lvl[i] = c ? (uint8_t)(v > 255u ? 255u : v) : 0u;
	}
	*t = r[1];
	return true;
}

/* rows committed in a sector: they are written in order, so the first slot without its commit byte ends them */
static uint8_t rows_of(uint8_t sec)
{
	uint8_t lo = 0, hi = TM_ROWS;
	while (lo < hi) {
		uint8_t mid = (uint8_t)((lo + hi + 1u) / 2u), c;
		EXTFLASH_Read(SEC(sec) + (uint32_t)mid * REC, &c, 1);
		if (c == 0x00)
			lo = mid;
		else
			hi = (uint8_t)(mid - 1u);
	}
	return lo;
}

void TM_ReadSectors(TmSec *t)
{
	t[0].ok = false;
	for (uint8_t i = 1; i < TM_SECTORS; i++)
		t[i].rows = head_read(i, &t[i]) ? rows_of(i) : 0;
}

bool TM_ReadRow(uint8_t sec, uint8_t slot, uint8_t *lvl, uint8_t *t, uint8_t *floor)
{
	uint8_t r[REC];
	if (!sec || sec >= TM_SECTORS || !slot || slot > TM_ROWS)
		return false;
	EXTFLASH_Read(SEC(sec) + (uint32_t)slot * REC, r, REC);
	return TM_Unpack(r, lvl, t, floor);
}

/* ------------------------------------------------------------------------------------------- recording */
static uint8_t next_of(uint8_t sec) { return (uint8_t)(sec % TM_ROWS + 1u); }   /* 1 .. 63, round */

/* erased, erasing it if it isn't; its head made unreadable first (zeros programmed over the magic), so an erase cut
 * short by a power cut never leaves half-erased rows to be read */
static bool fresh(uint8_t sec)
{
	static const uint8_t ZERO[4] = { 0, 0, 0, 0 };
	if (blank(SEC(sec), 0x1000u))
		return true;
	(void)prog(SEC(sec), ZERO, sizeof ZERO);
	return erase(sec) == 0;
}

static bool open_sector(uint32_t center, uint32_t span, uint8_t cols, uint32_t now)
{
	uint8_t n = next_of(s.sec ? s.sec : s.last), h[32];

	if (!fresh(n))
		return false;
	(void)fresh(next_of(n));                       /* erase-ahead: the one after is ready when this one is full */
	for (unsigned i = 0; i < sizeof h; i++)
		h[i] = 0xFF;
	h[0] = 'W';
	h[1] = 'X';
	h[2] = 'T';
	h[3] = 'M';
	h[4] = 1u;
	h[5] = cols;
	h[6] = (uint8_t)s.rec_id;
	h[7] = (uint8_t)(s.rec_id >> 8);
	s.seq++;
	put32(h + 8, s.seq);
	put32(h + 12, ~s.seq);
	put32(h + 16, center);
	put32(h + 20, span);
	s.base = (now - s.t0) / 500u;
	put32(h + 24, s.base);
	put32(h + 28, s.clock);
	if (prog(SEC(n), h, sizeof h))
		return false;
	s.sec = n;
	s.slot = 1;
	s.center = center;
	s.span = span;
	s.cols = cols;
	return true;
}

static void stop_why(const char *why)
{
	s.rec = false;
	s.why = why;
}

bool TM_Start(uint32_t now, uint32_t clock)
{
	TmSec t;
	uint32_t top = 0;
	uint16_t rec = 0;

	if (s.rec)
		return true;
	s.why = 0;
	switch (TM_Space()) {
	case TMS_BLANK:
		if (!TM_Claim()) {
			s.why = BATT_Empty() ? "Battery low" : "Flash write failed";
			return false;
		}
		break;
	case TMS_FOREIGN:
		s.why = "Other data there";
		return false;
	default:
		break;
	}
	s.last = TM_ROWS;                              /* (none yet: the first sector is 1) */
	for (uint8_t i = 1; i < TM_SECTORS; i++)
		if (head_read(i, &t) && t.seq >= top) {
			top = t.seq;
			rec = t.rec;
			s.last = i;
		}
	s.seq = top;
	s.rec_id = (uint16_t)(rec + 1u);
	s.sec = 0;
	s.t0 = now;
	s.clock = clock;
	s.rows = 0;
	(void)fresh(next_of(s.last));                  /* the first sector ready before the first row */
	s.rec = true;
	return true;
}

bool TM_Row(const uint8_t *lvl, uint8_t cols, uint8_t floor, uint32_t center, uint32_t span, uint32_t now)
{
	uint8_t r[REC], row[TM_COLS];
	uint32_t t;

	if (!s.rec)
		return false;
	if (BATT_Empty()) {
		stop_why("Battery low: stopped");
		return false;
	}
	/* more columns than a row holds: 120, each the strongest of those it covers */
	for (unsigned i = 0; i < TM_COLS; i++)
		row[i] = 0;
	if (cols > TM_COLS) {
		for (unsigned i = 0; i < cols; i++) {
			unsigned k = i * TM_COLS / cols;
			if (lvl[i] > row[k])
				row[k] = lvl[i];
		}
		cols = TM_COLS;
	} else
		for (unsigned i = 0; i < cols; i++)
			row[i] = lvl[i];
	t = (now - s.t0) / 500u;
	if (!s.sec || s.slot > TM_ROWS || center != s.center || span != s.span || cols != s.cols || t - s.base > 255u)
		if (!open_sector(center, span, cols, now)) {
			stop_why("Flash write failed");
			return false;
		}
	TM_Pack(r, row, floor == 255u ? 40u : floor, (uint8_t)(t - s.base));
	if (prog(SEC(s.sec) + (uint32_t)s.slot * REC + 1u, r + 1, REC - 1u) || prog(SEC(s.sec) + (uint32_t)s.slot * REC, r, 1)) {
		s.slot++;                                  /* (that slot is spoilt: the next one, or the next sector) */
		stop_why("Flash write failed");
		return false;
	}
	s.slot++;
	s.rows++;
	return true;
}

void        TM_Stop(void) { s.rec = false; }
bool        TM_Recording(void) { return s.rec; }
uint32_t    TM_RecMs(uint32_t now) { return s.rec ? now - s.t0 : 0; }
uint16_t    TM_Rows(void) { return s.rows; }
const char *TM_Why(void) { return s.why; }
