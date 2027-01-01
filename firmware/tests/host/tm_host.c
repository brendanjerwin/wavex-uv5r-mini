/* WaveX Mini / wavexradio.com: TIME MACHINE's store (src/wavex/tmring.c) on the PC, against a model of the external
 * flash that behaves as NOR flash does (a program only clears bits and is read back, as the driver does; an erase
 * sets a 4 KB sector to FF), with power cuts: at a chosen flash operation the radio "loses power" in the middle of it
 * (a program cut after some bytes, its last byte half done; an erase that set only some bytes to FF), the store
 * starts again from the flash alone, and these must hold every time:
 *   - nothing outside 0x180000-0x1BFFFF is ever written (the rest of the flash is the same byte for byte);
 *   - a row it reads back is exactly what was written there (a cut row, or one half erased, is never taken);
 *   - every row whose write finished before the cut is still read back (unless its sector has been erased since);
 *   - after the cut it records on, after what was there;
 * and: the space blank, ours, or someone else's (nothing written until wiped), nothing written on an empty battery,
 * the ring going round many times (the oldest rows go, the newest stay), the rows' coding.
 *
 *     ./build/tm_host
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wavex/tmring.h"

static uint8_t F[0x200000];
static jmp_buf cut_at;
static long ops = -1;                    /* flash operations until the cut (-1: none) */
static unsigned seed = 12345;
static int outside, fails;
static bool empty;

bool BATT_Empty(void) { return empty; }
static unsigned rnd(void) { seed = seed * 1103515245u + 12345u; return seed >> 8; }
#define CHECK(c, what) do { if (c) printf("ok   %s\n", what); else { printf("FAIL %s\n", what); fails++; } } while (0)

/* the model: what each row of the ring holds once its commit byte is written, while its sector isn't erased */
static uint8_t want[TM_SECTORS][TM_ROWS + 1][64];
static bool done[TM_SECTORS][TM_ROWS + 1], maybe[TM_SECTORS];   /* maybe: an erase of it was cut (old rows may stay) */

void EXTFLASH_Read(uint32_t a, uint8_t *b, uint32_t n) { memcpy(b, F + a, n); }

/* a sector's head made unreadable (zeros over its magic, before its erase): none of its rows is expected any more */
static void note_kill(uint32_t a, uint32_t n)
{
	if (n == 4 && a >= TM_BASE + 0x1000u && a < TM_END && !(a & 0xFFFu)) {
		unsigned sec = (a - TM_BASE) >> 12;
		memset(done[sec], 0, sizeof done[sec]);
		maybe[sec] = false;
	}
}

/* what a program did to the model: a row's commit byte (1 byte at a slot's start) makes that row whole */
static void note(uint32_t a, const uint8_t *b, uint32_t n)
{
	(void)b;
	note_kill(a, n);
	if (n == 1 && a >= TM_BASE + 0x1000u && a < TM_END && (a & 63u) == 0 && (a & 0xFFFu)) {
		unsigned sec = (a - TM_BASE) >> 12, slot = (a & 0xFFFu) / 64u;
		memcpy(want[sec][slot], F + a, 64);
		done[sec][slot] = true;
	}
}

int EXTFLASH_Program(uint32_t a, const uint8_t *b, uint32_t n)
{
	if (a < TM_BASE || a + n > TM_END)
		outside++;
	if (ops == 0) {                      /* the cut: some bytes, the next one partly */
		uint32_t k = rnd() % (n + 1);
		for (uint32_t i = 0; i < k; i++)
			F[a + i] &= b[i];
		if (k < n)
			F[a + k] &= (uint8_t)(b[k] | (uint8_t)rnd());
		if (n == 1 && F[a] == b[0])
			note(a, b, n);                   /* (a commit byte that got all the way: that row is whole) */
		else
			note_kill(a, n);
		longjmp(cut_at, 1);
	}
	if (ops > 0)
		ops--;
	for (uint32_t i = 0; i < n; i++)
		F[a + i] &= b[i];
	for (uint32_t i = 0; i < n; i++)
		if (F[a + i] != b[i])
			return -1;                   /* read back, as the driver does */
	note(a, b, n);
	return 0;
}

int EXTFLASH_Erase4K(uint32_t a)
{
	unsigned sec = (a - TM_BASE) >> 12;
	if (a < TM_BASE || a >= TM_END || (a & 0xFFFu))
		outside++;
	if (ops == 0) {                      /* the cut: part of the sector erased */
		for (unsigned i = 0; i < 0x1000u; i++)
			if (rnd() % 3u == 0)
				F[a + i] = 0xFF;
		if (sec < TM_SECTORS)
			maybe[sec] = true;
		longjmp(cut_at, 1);
	}
	if (ops > 0)
		ops--;
	memset(F + a, 0xFF, 0x1000u);
	if (sec < TM_SECTORS) {
		memset(done[sec], 0, sizeof done[sec]);
		maybe[sec] = false;
	}
	return 0;
}

static uint32_t outside_sum(void)
{
	uint32_t h = 2166136261u;
	for (uint32_t i = 0; i < sizeof F; i++)
		if (i < TM_BASE || i >= TM_END)
			h = (h ^ F[i]) * 16777619u;
	return h;
}

/* the invariants, from the flash alone */
static int verify(const char *when)
{
	static TmSec t[TM_SECTORS];
	int bad = 0;
	TM_ReadSectors(t);
	for (unsigned s = 1; s < TM_SECTORS; s++) {
		for (unsigned slot = 1; slot <= TM_ROWS; slot++) {
			uint8_t lvl[TM_COLS], tt, fl;
			bool ok = t[s].ok && TM_ReadRow((uint8_t)s, (uint8_t)slot, lvl, &tt, &fl);
			if (ok && (!done[s][slot] || memcmp(F + TM_BASE + s * 0x1000u + slot * 64u, want[s][slot], 64))) {
				if (!bad++)
					printf("FAIL %s: sector %u row %u read back but not what was written\n", when, s, slot);
			}
			if (!ok && done[s][slot] && !maybe[s] && t[s].ok && slot <= t[s].rows) {
				if (!bad++)
					printf("FAIL %s: sector %u row %u was written whole and is lost\n", when, s, slot);
			}
			if (!t[s].ok && done[s][slot] && !maybe[s]) {
				if (!bad++)
					printf("FAIL %s: sector %u lost its head with whole rows in it\n", when, s);
			}
		}
	}
	return bad;
}

static void row_of(uint8_t *lvl, unsigned n)
{
	for (unsigned i = 0; i < TM_COLS; i++)
		lvl[i] = (uint8_t)(i % 17u == 3u ? 0 : 38 + (rnd() % 7u) + ((i + n) % 23u == 0 ? 30 : 0));
}

int main(int argc, char **argv)
{
	uint8_t lvl[TM_COLS], back[TM_COLS], rec[64], tt, fl;
	static uint32_t now = 1000, before;           /* (static: kept across the cut's longjmp) */
	static int cuts, sessions, bad, rows;

	if (argc > 1)
		seed = (unsigned)strtoul(argv[1], 0, 10);    /* another run of cuts */
	/* the rows' coding: 3 dB steps over the floor, 0 stays "not heard" */
	{
		int worst = 0;
		for (unsigned k = 0; k < 200; k++) {
			row_of(lvl, k);
			TM_Pack(rec, lvl, 40, (uint8_t)k);
			if (!TM_Unpack(rec, back, &tt, &fl) || tt != (uint8_t)k || fl != 40)
				worst = 99;
			for (unsigned i = 0; i < TM_COLS; i++) {
				int d = (int)lvl[i] - (int)back[i];
				if ((lvl[i] == 0) != (back[i] == 0))
					worst = 99;                  /* "not heard" stays so */
				else if (lvl[i] && lvl[i] <= 40 && back[i] != 41)
					worst = 99;                  /* at or under the floor: the floor */
				else if (lvl[i] > 40 && lvl[i] < 40 + 42 && (d < -1 || d > 1))
					worst = 99;                  /* over it: within 1 dB */
			}
			rec[10] ^= 0x10;                 /* one bit wrong in the body: refused */
			if (TM_Unpack(rec, back, &tt, &fl))
				worst = 99;
		}
		CHECK(worst == 0, "a row's coding: within 1 dB over the floor (42 dB of it), the floor under it, \"not heard\" kept, a wrong bit refused");
	}

	/* the space: blank, then someone else's, then wiped and ours */
	memset(F, 0xFF, sizeof F);
	for (uint32_t i = 0; i < 0x10000u; i++)      /* the stock data and channels, and TEXT's sector, made up */
		F[i] = (uint8_t)rnd();
	for (uint32_t i = 0x1FF000u; i < 0x1FF100u; i++)
		F[i] = (uint8_t)rnd();
	for (uint32_t i = 0x120000u; i < 0x130000u; i++)   /* another firmware's apps below the space */
		F[i] = (uint8_t)rnd();
	before = outside_sum();
	CHECK(TM_Space() == TMS_BLANK, "the space blank: blank");
	F[0x1A3456] = 0x00;                          /* one byte of someone else's in it */
	CHECK(TM_Space() == TMS_FOREIGN, "one byte of other data in it: someone else's");
	{
		uint32_t h = outside_sum();
		uint8_t keep[TM_END - TM_BASE];
		memcpy(keep, F + TM_BASE, sizeof keep);
		CHECK(!TM_Start(now, 0xFFFFFFFFu) && TM_Why() && !memcmp(keep, F + TM_BASE, sizeof keep) && h == outside_sum(),
		      "someone else's: no recording, nothing written anywhere");
	}
	for (uint8_t s = 0; s < TM_SECTORS; s++)
		TM_Wipe(s);
	CHECK(TM_Space() == TMS_BLANK && TM_Claim() && TM_Space() == TMS_OURS, "wiped (the user's MENU): blank, then the mark: ours");

	/* sessions with plan changes, the ring round many times, a power cut in most of them */
	for (int k = 0; k < 600 && !bad; k++) {
		static int n;
		static uint32_t center, span;
		static uint8_t cols;
		n = 1 + (int)(rnd() % 260u);
		center = 14652000u + (rnd() % 3u) * 100000u;
		span = (rnd() % 2u) ? 200000u : 1000000u;
		cols = (rnd() % 4u) ? 120u : (uint8_t)(128u - (rnd() % 112u));
		ops = rnd() % 5u ? (long)(rnd() % 700u) : -1;
		if (setjmp(cut_at)) {
			cuts++;
			ops = -1;
			TM_Stop();                       /* the power back: nothing but the flash is left */
			bad += verify("after a cut");
			continue;
		}
		if (!TM_Start(now, 3600u * 15u)) {
			printf("FAIL session %d: no start (%s)\n", k, TM_Why() ? TM_Why() : "?");
			bad++;
			break;
		}
		sessions++;
		for (int r = 0; r < n; r++) {
			now += 1200;
			row_of(lvl, (unsigned)r);
			if (r == n / 2 && rnd() % 2u)
				center += 50000u;            /* the Scope moved: a new sector, the same recording */
			if (!TM_Row(lvl, cols, 40, center, span, now)) {
				printf("FAIL session %d row %d: %s\n", k, r, TM_Why() ? TM_Why() : "?");
				bad++;
				break;
			}
			rows++;
		}
		ops = -1;
		TM_Stop();
		bad += verify("after a session");
	}
	printf("     (%d sessions, %d rows, %d power cuts)\n", sessions, rows, cuts);
	CHECK(!bad, "no row read back that wasn't written whole, no whole row lost, recording on after every cut");
	CHECK(!outside && outside_sum() == before, "nothing written outside 0x180000-0x1BFFFF, the rest of the flash as it was");
	/* the newest rows are there and in order: the last session read back from its newest sector */
	{
		static TmSec t[TM_SECTORS];
		uint32_t top = 0;
		int newest = 0, n = 0;
		TM_ReadSectors(t);
		for (int s = 1; s < (int)TM_SECTORS; s++)
			if (t[s].ok && t[s].seq > top) {
				top = t[s].seq;
				newest = s;
			}
		for (int s = 1; s < (int)TM_SECTORS; s++)
			n += t[s].ok;
		CHECK(newest && n >= 55, "the ring went round: the sectors hold the newest recordings");
	}

	/* an empty battery: nothing written */
	{
		static uint8_t keep[sizeof F];
		memcpy(keep, F, sizeof F);
		empty = true;
		CHECK(!TM_Start(now, 0) || (TM_Row(lvl, 120, 40, 14652000u, 200000u, now + 1200) == false && TM_Why()),
		      "an empty battery: the recording stops");
		TM_Stop();
		CHECK(!memcmp(keep, F, sizeof F), "an empty battery: the flash not touched");
		CHECK(!TM_Wipe(5) && !memcmp(keep, F, sizeof F), "an empty battery: no erase either");
		empty = false;
	}

	/* a cut while the mark is written: the next look calls it someone else's (the user is asked again), and a wipe
	 * makes it right */
	memset(F + TM_BASE, 0xFF, TM_END - TM_BASE);
	ops = 0;
	if (!setjmp(cut_at))
		TM_Claim();
	ops = -1;
	CHECK((TM_Space() == TMS_OURS) == !memcmp(F + TM_BASE, "WaveX Time machine 1", 20),
	      "a cut while the mark is written: ours only if the whole mark got there");
	for (uint8_t s = 0; s < TM_SECTORS; s++)
		TM_Wipe(s);
	CHECK(TM_Claim() && TM_Space() == TMS_OURS, "wiped again: ours");

	printf(fails ? "FAILED %d\n" : "TIME MACHINE's store: all passed\n", fails);
	return fails != 0;
}
