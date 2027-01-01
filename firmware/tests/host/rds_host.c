/* WaveX Mini / wavexradio.com: the FM radio's RDS clock time and RadioText on the PC, end to end.
 *
 * An FM multiplex signal is made here the way a station sends RDS (IEC 62106): groups of four 26-bit blocks (16 data
 * bits, a 10-bit check word with its offset A, B, C or D), differentially coded, biphase symbols at 1187.5 bit/s
 * (16 pilot cycles a bit) on a 57 kHz carrier locked to the 19 kHz pilot, sampled as the FM block delivers it
 * (599 552 samples a second). It goes through Open UV-5R Mini's decoder (src/open/radio/rds.c: the interrupt half,
 * then the main-loop half, as fmrx.c and fm.c run them), and what it decodes through WaveX's clock (src/wavex/
 * wxtime.c). Checked: the station name (0A), the RadioText (2A, and a new text when its A/B flag flips), the clock
 * time (4A, the local offset applied), the clock counting on, corrected by the next minute's group, not taken twice,
 * a damaged group ignored; and the date arithmetic alone: offsets across midnight, a leap day, the year's end.
 *
 *     ./build/rds_host
 */
#include <stdio.h>
#include <string.h>
#include "radio/rds.h"
#include "wavex/wxtime.h"

static uint32_t now_ms;
uint32_t SYSTEM_Ms(void) { return now_ms; }
const char *FM_Station(void) { return "WAVE FM"; }      /* WXT_Text: a station with RDS playing */

static int fails;
#define CHECK(c, what) do { if (c) printf("ok   %s\n", what); else { printf("FAIL %s\n", what); fails++; } } while (0)

/* ------------------------------------------------------------------------------------------- the groups */
static const uint16_t OFS[5] = { 0x0FC, 0x198, 0x168, 0x350, 0x1B4 };   /* A B C C' D */
static uint8_t bits[400000];
static int nbits;

static uint16_t check_word(uint16_t info)
{
	uint32_t r = (uint32_t)info << 10;
	for (int i = 25; i >= 10; i--)
		if (r & (1u << i))
			r ^= 0x5B9u << (i - 10);
	return (uint16_t)(r & 0x3FFu);
}

static void block(uint16_t info, int ofs, uint32_t flip)
{
	uint32_t w = ((uint32_t)info << 10 | (check_word(info) ^ OFS[ofs])) ^ flip;
	for (int i = 25; i >= 0; i--)
		bits[nbits++] = (w >> i) & 1u;
}

#define PI_CODE 0x54A8u
#define PTY     (10u << 5)
static void group(uint16_t b, uint16_t c, uint16_t d, uint32_t damage)
{
	block(PI_CODE, 0, 0);
	block((uint16_t)(b | PTY), 1, 0);
	block(c, 2, 0);
	block(d, 4, damage);                         /* damage: bits flipped in block D */
}

static void ps(const char *n)                    /* 0A, four segments */
{
	for (unsigned s = 0; s < 4; s++)
		group((uint16_t)(0u << 12 | s), 0xCDCD, (uint16_t)((uint8_t)n[2 * s] << 8 | (uint8_t)n[2 * s + 1]), 0);
}

static void rt(const char *t, unsigned ab)       /* 2A, four characters a segment, ended with 0x0D */
{
	char b[65];
	unsigned n = (unsigned)strlen(t), segs;
	memset(b, ' ', sizeof b);
	memcpy(b, t, n);
	if (n < 64)
		b[n++] = 0x0D;
	segs = (n + 3) / 4;
	for (unsigned s = 0; s < segs; s++)
		group((uint16_t)(2u << 12 | ab << 4 | s), (uint16_t)((uint8_t)b[4 * s] << 8 | (uint8_t)b[4 * s + 1]),
		      (uint16_t)((uint8_t)b[4 * s + 2] << 8 | (uint8_t)b[4 * s + 3]), 0);
}

static int32_t days_of(int32_t y, int32_t m, int32_t d)   /* days since 1970-01-01 */
{
	int32_t era, yoe, doy, doe;
	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

/* 4A: the Modified Julian Day (17 bits over blocks B and C), UTC hour and minute, the local offset in half hours */
static void ct(int y, int mo, int d, int h, int mi, int off, uint32_t damage)
{
	uint32_t mjd = (uint32_t)(days_of(y, mo, d) + 40587);
	unsigned o = (unsigned)(off < 0 ? -off : off) | (off < 0 ? 32u : 0u);
	group((uint16_t)(4u << 12 | (mjd >> 15 & 3u)), (uint16_t)((mjd & 0x7FFFu) << 1 | (unsigned)h >> 4),
	      (uint16_t)(((unsigned)h & 15u) << 12 | (unsigned)mi << 6 | o), damage);
}

/* ------------------------------------------------------------------------------------------- the signal */
#define FS 599552.0
static int32_t buf[512];
static double ph;                                /* the pilot's phase, in cycles */
static uint8_t prev_e;
static int bit_at;
static unsigned seed = 1;

/* the bits as the samples the FM block gives, in whole blocks of 512, through the decoder (the main loop's half every
 * ~10 ms), until bit t has gone out; the signal never stops: when the queue runs low, a 0A group follows */
static unsigned filler;
static void play_until(int t)
{
	double step = 19000.0 / FS;
	int blocks = 0;

	while (bit_at < t) {
		for (int i = 0; i < 512; i++) {
			int k = (int)(ph / 16.0);            /* the bit (16 pilot cycles) */
			int half = (int)(ph / 8.0) & 1;
			double s1 = __builtin_sin(2 * 3.14159265358979 * ph), s3 = __builtin_sin(2 * 3.14159265358979 * 3 * ph + 0.6);
			double sym;
			if (k != bit_at) {                   /* a new bit: differential coding */
				bit_at = k;
				if (bit_at + 2 >= nbits) {
					const char *n = "WAVE FM ";
					unsigned sg = filler++ % 4u;
					group((uint16_t)(0u << 12 | sg), 0xCDCD, (uint16_t)((uint8_t)n[2 * sg] << 8 | (uint8_t)n[2 * sg + 1]), 0);
				}
				prev_e ^= bits[bit_at];
			}
			sym = (prev_e ? 1.0 : -1.0) * (half ? -1.0 : 1.0);
			seed = seed * 1103515245u + 12345u;
			buf[i] = (int32_t)(20000.0 * s1 + 7000.0 * sym * s3 + (double)((int)(seed >> 16 & 1023u) - 512));
			ph += step;
		}
		RDS_FeBlock(buf, 512);
		if (++blocks % 12 == 0) {                /* 512 samples are 0.85 ms: the main loop every ~10 ms */
			now_ms += 10;
			RDS_Poll();
			WXT_Rds();
		}
	}
	RDS_Poll();
	WXT_Rds();
}

static void send(void)                           /* what was queued, played, and one more group (its end through) */
{
	play_until(nbits + 104);
}

/* ------------------------------------------------------------------------------------------- the checks */
static void date_is(uint16_t y, uint8_t m, uint8_t d, uint32_t sec, const char *what)
{
	uint16_t yy;
	uint8_t mm, dd;
	WXT_Date(&yy, &mm, &dd);
	if (yy == y && mm == m && dd == d && WXT_Seconds() == sec)
		printf("ok   %s: %04u-%02u-%02u %02u:%02u:%02u\n", what, yy, mm, dd, sec / 3600, sec / 60 % 60, sec % 60);
	else {
		printf("FAIL %s: %04u-%02u-%02u %u s, expected %04u-%02u-%02u %u s\n", what, yy, mm, dd, WXT_Seconds(), y, m, d, sec);
		fails++;
	}
}

int main(void)
{
	char b[80];
	const RdsInfo_t *r;

	/* the date arithmetic alone */
	CHECK(!WXT_TimeValid() && WXT_Seconds() == 0 && !WXT_Format(b)[0], "no clock time heard: no time, nothing shown");
	now_ms = 5000;
	CHECK(WXT_Set(2026, 12, 19, 2, 30, -16, now_ms), "a clock time taken");
	date_is(2026, 12, 18, 18 * 3600 + 30 * 60, "02:30 UTC, offset -8 h: the evening before");
	CHECK(!strcmp(WXT_Format(b), "6:30 PM"), "shown as 6:30 PM");
	now_ms += 6 * 3600 * 1000u;
	date_is(2026, 12, 19, 30 * 60, "six hours later: past midnight");
	CHECK(!strcmp(WXT_Format(b), "12:30 AM"), "shown as 12:30 AM");
	WXT_Set(2028, 2, 28, 23, 59, 2, now_ms);
	date_is(2028, 2, 29, 59 * 60, "23:59 UTC +1 h in a leap year: 29 February");
	WXT_Set(2026, 12, 31, 23, 30, 2, now_ms);
	date_is(2027, 1, 1, 30 * 60, "the year's end, +1 h: New Year's Day");
	WXT_Set(2026, 6, 1, 12, 5, 0, now_ms);
	CHECK(!strcmp(WXT_Format(b), "12:05 PM"), "noon five: 12:05 PM");
	CHECK(!WXT_Set(2026, 2, 29, 1, 1, 0, now_ms) && !WXT_Set(2019, 5, 5, 1, 1, 0, now_ms) && !WXT_Set(2026, 5, 5, 24, 0, 0, now_ms)
	      && !WXT_Set(2026, 5, 5, 1, 60, 0, now_ms) && !WXT_Set(2026, 13, 1, 1, 1, 0, now_ms)
	      && !WXT_Set(2026, 5, 5, 1, 1, 30, now_ms), "no 29 February 2026, 2019, hour 24, minute 60, month 13, offset 15 h");
	date_is(2026, 6, 1, 12 * 3600 + 5 * 60, "a bad one leaves the time as it was");

	/* end to end: a station's RDS through Open UV-5R Mini's decoder */
	RDS_Reset(0);
	bit_at = -1;
	for (int i = 0; i < 6; i++)                  /* the pilot loop and the block sync find their feet */
		ps("WAVE FM ");
	send();
	r = RDS_Info();
	CHECK(r->pilot && r->sync && r->pi == PI_CODE, "the decoder: pilot locked, blocks in sync, PI 54A8");
	CHECK(!memcmp(r->ps, "WAVE FM ", 8), "0A: the station's name WAVE FM");
	for (int i = 0; i < 2; i++)
		rt("NOW PLAYING: SONG TITLE BY THE ARTIST", 0);
	send();
	WXT_Text(b, sizeof b);
	CHECK(!strcmp(b, "NOW PLAYING: SONG TITLE BY THE ARTIST"), "2A: the RadioText, its end mark and the blanks after it trimmed");
	printf("     (\"%s\")\n", b);
	rt("NEXT: NEWS", 1);
	send();
	WXT_Text(b, sizeof b);
	CHECK(!strcmp(b, "NEXT: NEWS"), "2A: the A/B flag flipped: the new text alone");
	printf("     (\"%s\", groups %u ok %u bad %u)\n", b, RDS_Info()->groups, RDS_Info()->blocks_ok, RDS_Info()->blocks_bad);
	/* the clock time: 19 December 2026 23:58 UTC, Pacific (-8 h) */
	now_ms += 100000;
	{
		uint32_t before = now_ms;
		ct(2026, 12, 19, 23, 58, -16, 0);
		send();
		printf("     (ct %d %u-%u-%u %u:%u off %d)\n", r->ct, r->ct_year, r->ct_month, r->ct_day, r->ct_hour, r->ct_min, r->ct_offset);
		CHECK(r->ct && r->ct_year == 2026 && r->ct_month == 12 && r->ct_day == 19 && r->ct_hour == 23 && r->ct_min == 58
		      && r->ct_offset == -16, "4A: 2026-12-19 23:58 UTC, offset -16 half hours, as decoded");
		date_is(2026, 12, 19, 15 * 3600 + 58 * 60 + (now_ms - before) / 1000, "the radio's local time from it: 15:58 PST");
	}
	now_ms += 125000;                            /* two minutes on, the same group again: counted on, not taken again */
	ct(2026, 12, 19, 23, 58, -16, 0);
	send();
	CHECK(WXT_Seconds() >= 15 * 3600 + 60 * 60 + 5 && WXT_Seconds() <= 16 * 3600 + 1 * 60, "the same minute's group again isn't taken twice: the clock went on");
	{
		uint32_t at = now_ms;
		ct(2026, 12, 20, 0, 1, -16, 0);         /* the next one: 16:01 */
		send();
		date_is(2026, 12, 19, 16 * 3600 + 60 + (now_ms - at) / 1000, "the next minute's group corrects it: 16:01");
	}
	ct(2026, 12, 20, 9, 9, -16, 0x00031u);       /* block D damaged (three bits): no clock time from it */
	send();
	CHECK(WXT_Seconds() < 16 * 3600 + 3 * 60, "a group with a damaged block is not taken (4A only from blocks needing no correction)");
	ct(2026, 12, 20, 9, 9, -16, 0x0001u);        /* one bit: corrected, but 4A wants blocks that needed none */
	send();
	CHECK(WXT_Seconds() < 16 * 3600 + 3 * 60, "a corrected block isn't trusted for the clock either");
	printf(fails ? "FAILED %d\n" : "RDS clock time and RadioText: all passed\n", fails);
	return fails != 0;
}
