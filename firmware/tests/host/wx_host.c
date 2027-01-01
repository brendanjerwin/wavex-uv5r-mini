/* Weather warnings without a radio (wxsame.c): headers as bits, the ways a modem may give them (upside down, bytes
 * swapped, bits turned, off the byte's edge), wrong bits, a bit lost or one too many, two and three copies; what they
 * say; and noise and speech-like bits, which must never make a warning. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wavex/wxsame.h"

static int bad;
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("  FAIL " __VA_ARGS__); printf("\n"); } } while (0)
static uint8_t bits[40000];
static int nb;
static void byte_lsb(int b) { for (int i = 0; i < 8; i++) bits[nb++] = b >> i & 1; }
static void header(const char *t)
{
	for (int i = 0; i < 16; i++) byte_lsb(0xAB);
	while (*t) byte_lsb(*t++);
}

/* the chip: words from after the sync on (some preamble still in them), packed its way */
static bool feed(WxSame *s, int from, int way, uint32_t *now, WxAlert *a)
{
	bool r = false;
	for (int i = from; i + 16 <= nb; i += 16) {
		unsigned w = 0;
		for (int k = 0; k < 16; k++)
			w = w << 1 | (unsigned)(bits[i + k] ^ (way & 1));
		if (way & 2) w = (w << 8 | w >> 8) & 0xFFFF;
		if (way & 4) { unsigned v = 0; for (int k = 0; k < 16; k++) v |= (w >> k & 1) << ((k & 8) | (7 - (k & 7))); w = v; }
		*now += 31;
		if (WXS_Word(s, (uint16_t)w, *now, a)) r = true;
	}
	return r;
}

static const char H[] = "ZCZC-WXR-TOR-020177-020045-020000+0045-3121940-KTOP/NWS-";

static bool run(int way, int shift, int copies, int errs, int slip, WxAlert *a)
{
	static WxSame s;
	uint32_t now = 1000;
	bool r = false;
	memset(&s, 0, sizeof s);
	for (int c = 0; c < copies; c++) {
		nb = 0;
		header(H);
		for (int i = 0; i < 40; i++) bits[nb++] = rand() & 1;
		for (int i = 0; i < errs; i++) bits[128 + 40 + rand() % (nb - 200)] ^= 1;
		if (slip) {
			int at = 128 + 32 + 40 + rand() % 250;
			if (slip > 0) { memmove(bits + at + 1, bits + at, (size_t)(nb - at)); nb++; }
			else { memmove(bits + at, bits + at + 1, (size_t)(nb - at - 1)); nb--; }
		}
		if (feed(&s, 24 + shift, way, &now, a)) return true;
		WXS_Lost(&s, now);
		now += 1000;
		if (WXS_Tick(&s, now, a)) return true;
	}
	now += 4000;
	if (WXS_Tick(&s, now, a)) r = true;
	return r;
}

static bool right(const WxAlert *a)
{
	return !strcmp(a->code, "TOR") && a->n == 3 && a->place[0] == 20177 && a->minutes == 45 && a->day == 312 && a->hh == 19 && a->mm == 40
	       && !strcmp(a->from, "KTOP/NWS");
}

int main(void)
{
	WxAlert a;
	char b[40];
	int ok = 0, n = 0;

	srand(3);
	for (int way = 0; way < 8; way++)
		for (int sh = 0; sh < 16; sh += 3) {
			memset(&a, 0, sizeof a);
			CHECK(run(way, sh, 3, 0, 0, &a) && right(&a) && a.copies == 2, "way %d shift %d: %s, %d copies", way, sh, a.code, a.copies);
			memset(&a, 0, sizeof a);
			CHECK(run(way, sh, 1, 0, 0, &a) && right(&a) && a.copies == 1, "one copy, way %d shift %d", way, sh);
		}
	for (int i = 0; i < 400; i++) {          /* a few wrong bits in each copy: the vote puts them right */
		memset(&a, 0, sizeof a);
		n++;
		ok += run(i & 7, i % 16, 3, 3, 0, &a) && right(&a);
	}
	CHECK(ok > n * 85 / 100, "3 wrong bits a copy: %d of %d", ok, n);
	printf("wx: 3 wrong bits in every copy: %d of %d read right\n", ok, n);
	for (int sl = -1; sl <= 1; sl += 2) {
		int got = 0, wrong = 0;
		for (int i = 0; i < 300; i++) {
			memset(&a, 0, sizeof a);
			if (run(i & 7, i % 16, 3, 0, sl, &a)) { got++; wrong += strcmp(a.code, "TOR") != 0; }
		}
		printf("wx: a bit %s in every copy: %d of 300 read, %d as another event\n", sl > 0 ? "too many" : "lost", got, wrong);
		CHECK(!wrong && got > 100, "slips");
	}
	{                                        /* an hour of noise and of all kinds of repeating bits: no warning */
		static WxSame s;
		uint32_t now = 0;
		int false_ = 0;
		memset(&s, 0, sizeof s);
		for (int i = 0; i < 520 * 3600 / 16; i++) {
			unsigned w = i % 7 < 5 ? (unsigned)rand() : 0xAAAA5555u >> (i % 16);
			now += 31;
			false_ += WXS_Word(&s, (uint16_t)w, now, &a);
			false_ += WXS_Tick(&s, now, &a);
		}
		CHECK(!false_, "%d warnings out of noise", false_);
		printf("wx: an hour of noise: %d headers begun, no warning\n", s.headers);
	}
	/* what is said */
	{
		static const struct { const char *t, *name, *p0; int kind, min; } T[] = {
			{ "ZCZC-WXR-SVR-048201+0100-1231200-KHGX/NWS-", "Severe Thunderstorm Warning", "Texas 201", WXS_K_WARNING, 60 },
			{ "ZCZC-WXR-FFA-006000+0600-0011200-KLOX/NWS-", "Flash Flood Watch", "All of California", WXS_K_WATCH, 360 },
			{ "ZCZC-WXR-RWT-000000+0030-3650000-KTOP/NWS-", "Weekly Test", "All of the US", WXS_K_TEST, 30 },
			{ "ZCZC-CIV-XYW-075610+0015-2002359-ABC     -", "XYW Warning", "Atlantic S 610", WXS_K_WARNING, 15 },
			{ "ZCZC-EAS-CAE-920177+0015-2002359-KXYZ FM -", "Child Abduction (AMBER)", "Kansas 177", WXS_K_WARNING, 15 },
			{ "ZCZC-WXR-SPS-099001+0015-2002359-KXYZ FM -", "Special Weather Update", "State 99 001", WXS_K_STATEMENT, 15 },
		};
		for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) {
			CHECK(WXS_Parse(T[i].t, &a), "not read: %s", T[i].t);
			a.copies = 1;
			WXS_Name(&a, b, sizeof b);
			CHECK(!strcmp(b, T[i].name), "%s is \"%s\"", T[i].name, b);
			WXS_Place(a.place[0], b, sizeof b);
			CHECK(!strcmp(b, T[i].p0), "%s is \"%s\"", T[i].p0, b);
			CHECK(WXS_Kind(&a) == T[i].kind && a.minutes == T[i].min, "%s: kind %d, %d min", T[i].name, WXS_Kind(&a), a.minutes);
		}
		CHECK(!WXS_Parse("ZCZC-WXR-TOR-02017-020045+0045-3121940-KTOP/NWS-", &a), "five digits");
		CHECK(!WXS_Parse("ZCZC-WXR-TOR-020177+0099-3121940-KTOP/NWS-", &a), "99 minutes");
		CHECK(!WXS_Parse("ZCZC-WXR-TOR-020177+0045-3672500-KTOP/NWS-", &a), "day 367");
		CHECK(!WXS_Parse("ZCZC-WXR-TOR-020177+0045-3121940-KTOP/NWS", &a), "no end");
	}
	printf("wx: %d FAIL\n", bad);
	return bad != 0;
}
