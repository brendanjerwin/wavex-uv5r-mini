/* WaveX Mini / wavexradio.com: host tests for typing (mtap.c), SCOPE (scope.c), REPEATER FINDER (rptfind.c), RECENT
 * (recent.c) and SNAKE (snake.c). */
#include <stdio.h>
#include <string.h>
#include "wavex/mtap.h"
#include "wavex/scope.h"
#include "wavex/rptfind.h"
#include "wavex/recent.h"
#include "wavex/snake.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void type(Mtap *m, const char *keys, uint32_t *t, uint32_t gap)
{
	for (; *keys; keys++) {
		if (*keys == '_') {           /* a pause */
			*t += 1200u;
			MTAP_Tick(m, *t);
			continue;
		}
		MTAP_Key(m, (uint8_t)(*keys - '0'), *t);
		*t += gap;
		MTAP_Tick(m, *t);
	}
}

static void typing(void)
{
	Mtap m;
	uint32_t t = 0;

	MTAP_Init(&m);
	type(&m, "44_444", &t, 200u);
	CHECK(!strcmp(m.s, "HI"), "44 pause 444 = HI ('%s')", m.s);
	type(&m, "0", &t, 200u);
	type(&m, "23", &t, 200u);
	CHECK(!strcmp(m.s, "HI AD"), "another key ends the letter ('%s')", m.s);
	CHECK(MTAP_Choosing(&m), "the last letter is still being chosen");
	t += 1100u;
	MTAP_Tick(&m, t);
	CHECK(!MTAP_Choosing(&m), "a second's pause ends it");
	type(&m, "2222", &t, 100u);
	CHECK(m.s[m.n - 1] == '2', "four presses of 2: the digit ('%c')", m.s[m.n - 1]);
	type(&m, "_22222", &t, 100u);
	CHECK(m.s[m.n - 1] == 'A' && m.n == 7, "five: back to A ('%s')", m.s);
	MTAP_Del(&m);
	MTAP_Del(&m);
	CHECK(!strcmp(m.s, "HI AD"), "delete twice ('%s')", m.s);
	type(&m, "_1111111", &t, 100u);
	CHECK(m.s[m.n - 1] == '@', "1 seven times: @ ('%s')", m.s);
	MTAP_Mode(&m, MTAP_123);
	type(&m, "146", &t, 100u);
	CHECK(!strcmp(m.s + m.n - 3, "146"), "123 mode types digits ('%s')", m.s);
	MTAP_Clear(&m);
	CHECK(m.n == 0 && !m.s[0], "clear");
	MTAP_Mode(&m, MTAP_ABC);
	for (int i = 0; i < 60; i++) {
		MTAP_Key(&m, 2, t);
		t += 1100u;
		MTAP_Tick(&m, t);
	}
	CHECK(m.n == MTAP_MAX && strlen(m.s) == MTAP_MAX, "50 characters at most");
	MTAP_Set(&m, "ON MY WAY");
	CHECK(!strcmp(m.s, "ON MY WAY") && m.n == 9 && !MTAP_Choosing(&m), "a quick reply into the line");
	CHECK(!strcmp(MTAP_Chars(7), "PQRS7") && !strcmp(MTAP_Chars(0), " 0"), "key sets");
}

static void scope(void)
{
	static Scope s;
	uint32_t c = 14652000u;

	SCOPE_Plan(&s, c, 100000u);              /* 1 MHz */
	CHECK(s.step == 833u && SCOPE_FreqAt(&s, SCOPE_COLS / 2u) == c, "1 MHz: 8.33 kHz a column, the middle at the centre");
	CHECK(SCOPE_SpanCount() == 7 && SCOPE_SpanAt(0) == 10000u && SCOPE_SpanAt(6) == 1000000u && SCOPE_SpanAt(99) == 1000000u,
	      "spans 100 kHz .. 10 MHz");
	/* two sweeps: noise at -125 dBm, a station at column 80 at -70 dBm */
	for (int sw = 0; sw < 2; sw++) {
		bool end = false;
		for (unsigned k = 0; k < SCOPE_COLS; k++) {
			uint16_t col = SCOPE_Next(&s);
			int dbm = col == 80u ? -70 : -125 + (int)(col % 3u);
			end = SCOPE_Put(&s, (uint16_t)((dbm + 160) * 2));
		}
		CHECK(end, "sweep %d ends after 120 readings", sw);
	}
	CHECK(s.sweeps == 2 && s.peak_col == 80 && s.peak_lvl == 90, "the peak: column 80 at -70 dBm (%u, %u)", s.peak_col,
	      s.peak_lvl);
	CHECK(s.floor >= 34 && s.floor <= 38, "the floor near -125 dBm (%u)", s.floor);
	CHECK(s.hold[80] == 90, "peak hold");
	CHECK(SCOPE_Heat(0, s.floor) == 0, "not measured: black");
	CHECK(SCOPE_Heat(s.floor, s.floor) != SCOPE_Heat(90, s.floor), "the floor and the peak differ");
	CHECK(SCOPE_Heat(200, 35) == SCOPE_Heat(250, 35), "red at the top");
	/* around 660 MHz: the columns above can't be heard and are skipped */
	SCOPE_Plan(&s, 65800000u, 1000000u);
	for (unsigned k = 0; k < SCOPE_COLS; k++) {
		uint16_t col = SCOPE_Next(&s);
		CHECK(SCOPE_Tunable(SCOPE_FreqAt(&s, col)), "column %u at %u is tunable", col, (unsigned)SCOPE_FreqAt(&s, col));
		if (SCOPE_Put(&s, 80u))
			break;
	}
	CHECK(s.sweeps == 1 && s.lvl[SCOPE_COLS - 1] == 0, "past 660 MHz: skipped, the sweep still ends");
	CHECK(!SCOPE_Tunable(70000000u) && SCOPE_Tunable(85000000u) && !SCOPE_Tunable(1700000u), "tunable ranges");
}

/* a band with repeaters on it: the level the receiver would read at f */
static int air(uint32_t f, const uint32_t *rf, const int *lv, int n)
{
	int best = -125;
	for (int i = 0; i < n; i++) {
		uint32_t d = f > rf[i] ? f - rf[i] : rf[i] - f;
		int v = d == 0 ? lv[i] : d <= 500u ? lv[i] - 15 : d <= 1000u ? lv[i] - 30 : -125;
		if (v > best)
			best = v;
	}
	return best;
}

static void finder(void)
{
	static RfScan r;
	const RfSeg *segs[8];
	uint32_t rf[2] = { 14694000u, 14728000u };
	int lv[2] = { -80, -100 };
	uint32_t now = 0;
	int guard = 0;

	CHECK(RF_Segments(RFB_2M, segs) == 3 && RF_Segments(RFB_70CM, segs) == 2 && RF_Segments(RFB_ALL, segs) == 7,
	      "the band plan's segments");
	CHECK(RF_Segments(RFB_GMRS, segs) == 1 && segs[0]->offset == 500000, "GMRS: +5 MHz");

	/* tone votes */
	ToneVote v;
	TV_Reset(&v);
	CHECK(TV_Add(&v, 885) == 0 && TV_Add(&v, 1000) == 0 && TV_Add(&v, 1000) == 1000, "a tone counts when read twice");
	CHECK(TV_Best(&v) == 1000 && TV_Add(&v, 0) == 0, "best; nothing read counts nothing");

	memset(&r, 0, sizeof r);
	RF_Start(&r, RFB_2M);
	CHECK(RF_Freq(&r) == 14510000u, "starts at 145.100");
	/* one sweep of 2 m: 146.940 (-80 dBm, tone 100.0 read on the 2nd and 3rd looks) and 147.280 (-100, no tone) */
	while (r.sweeps == 0 && guard++ < 5000) {
		uint32_t f = RF_Freq(&r);
		now += 35u;
		uint8_t res = RF_Step(&r, air(f, rf, lv, 2), now);
		while (res == RFR_STAY && RF_Looking(&r) && guard++ < 5000) {
			now += 100u;
			uint16_t tone = f == 14694000u ? ((now / 100u) % 3u ? 1000 : 0) : 0;
			res = RF_Tone(&r, tone, now);
			if (res == RFR_STAY)
				res = RF_Step(&r, air(RF_Freq(&r), rf, lv, 2), now);
		}
	}
	CHECK(r.sweeps == 1, "one sweep ends");
	CHECK(r.n == 2, "two repeaters found (%u)", r.n);
	{
		const RfFind *a = 0, *b = 0;
		for (uint8_t i = 0; i < r.n; i++) {
			const RfFind *x = RF_At(&r, i);
			if (x->f == 14694000u)
				a = x;
			if (x->f == 14728000u)
				b = x;
		}
		CHECK(a && a->offset == -60000 && a->tone == 1000 && a->dbm == -80, "146.940 -600 T100.0 -80 dBm");
		CHECK(b && b->offset == 60000 && b->tone == 0 && b->dbm == -100, "147.280 +600, no tone, -100 dBm");
		CHECK(RF_At(&r, 0)->f == 14728000u, "newest heard first");
	}
	/* again: the same two, counted twice, nothing new */
	guard = 0;
	while (r.sweeps == 1 && guard++ < 5000) {
		now += 35u;
		uint8_t res = RF_Step(&r, air(RF_Freq(&r), rf, lv, 2), now);
		while (res == RFR_STAY && RF_Looking(&r) && guard++ < 5000) {
			now += 100u;
			res = RF_Step(&r, air(RF_Freq(&r), rf, lv, 2), now);
		}
	}
	CHECK(r.n == 2 && r.finds[0].hits == 2 && r.finds[1].hits == 2, "a second sweep: the same two, twice each");
	CHECK(r.finds[0].tone == 1000 || r.finds[1].tone == 1000, "a tone found before stays");
	/* a carrier that goes away while looking */
	RF_Clear(&r);
	RF_Start(&r, RFB_70CM);
	r.f = 44410000u;
	CHECK(RF_Step(&r, -90, 0) == RFR_MOVE && !RF_Looking(&r), "a carrier: probing the next steps");
	RF_Step(&r, -95, 30);
	RF_Step(&r, -95, 60);
	CHECK(RF_Looking(&r) && RF_Freq(&r) == 44410000u, "looking at the strongest");
	uint8_t res = RFR_STAY;
	for (uint32_t t = 100; t < 2000 && res == RFR_STAY; t += 100)
		res = RF_Step(&r, -125, t);
	CHECK(res == RFR_MOVE && r.n == 1 && r.finds[0].offset == 500000 && r.finds[0].f == 44410000u, "gone: kept, 444.100 +5 MHz");
	CHECK(RF_Freq(&r) == 44412500u, "the sweep goes on past its neighbours (%u)", (unsigned)RF_Freq(&r));
}

static void recent(void)
{
	static Recent r;
	char b[16];

	RECENT_Init(&r);
	RECENT_Open(&r, 0, 14652000u, 1000);
	RECENT_Level(&r, -80, 0, 1500);
	RECENT_Level(&r, -70, 1000, 2000);
	RECENT_Close(&r, 3000);
	CHECK(RECENT_Count(&r) == 1 && RECENT_At(&r, 0)->peak == -70 && RECENT_At(&r, 0)->tone == 1000, "one item, peak, tone");
	RECENT_Open(&r, 0, 14652000u, 5000);
	RECENT_Close(&r, 6000);
	CHECK(RECENT_Count(&r) == 1 && RECENT_At(&r, 0)->count == 2 && RECENT_At(&r, 0)->t1 == 6000, "again within 5 s: merged");
	RECENT_Open(&r, 1, 44600000u, 20000);
	RECENT_Close(&r, 22000);
	CHECK(RECENT_Count(&r) == 2 && RECENT_At(&r, 0)->f == 44600000u && RECENT_At(&r, 0)->side == 1, "a new one: newest first");
	RECENT_Open(&r, 0, 16255000u, 30000);
	RECENT_Close(&r, 30100);
	CHECK(RECENT_Count(&r) == 2, "a 100 ms blip is forgotten");
	for (uint32_t i = 0; i < 40; i++) {
		RECENT_Open(&r, 0, 14000000u + i * 1000u, 40000 + i * 10000u);
		RECENT_Close(&r, 41000 + i * 10000u);
	}
	CHECK(RECENT_Count(&r) == RECENT_N && RECENT_At(&r, 0)->f == 14039000u && RECENT_At(&r, RECENT_N - 1)->f == 14016000u,
	      "24 kept, the oldest dropped");
	CHECK(!strcmp(RECENT_Ago(b, 10000, 7000), "now"), "now");
	CHECK(!strcmp(RECENT_Ago(b, 20000, 8000), "12 s"), "12 s ('%s')", b);
	CHECK(!strcmp(RECENT_Ago(b, 300000, 60000), "4 min"), "4 min ('%s')", b);
	CHECK(!strcmp(RECENT_Ago(b, 7300000, 100000), "2 h"), "2 h ('%s')", b);
	CHECK(!strcmp(RECENT_Ago(b, 200000000, 0), "2 d"), "2 d ('%s')", b);
}

static void snake(void)
{
	static Snake g;
	int steps = 0, food_steps;
	uint8_t st;

	memset(&g, 0, sizeof g);
	SNAKE_Start(&g, 12345u);
	CHECK(g.len == 3 && g.state == SN_RUN && g.dir == SN_RIGHT && g.step_ms == 160, "a new game: 3 long, going right");
	CHECK(!SNAKE_At(&g, g.fx, g.fy), "the food is on a free cell");
	SNAKE_Turn(&g, SN_LEFT);
	CHECK(g.next == SN_RIGHT, "never straight back");
	SNAKE_Turn(&g, SN_UP);
	SNAKE_Step(&g);
	CHECK(g.x[g.head] == SN_W / 2 && g.y[g.head] == SN_H / 2 - 1 && g.len == 3, "a turn up: one cell up, still 3 long");
	/* steer to the food: up or down to its row, then along it */
	g.fx = (uint8_t)(g.x[g.head] + 3); g.fy = g.y[g.head];
	SNAKE_Turn(&g, SN_RIGHT);
	for (food_steps = 0; food_steps < 3; food_steps++)
		SNAKE_Step(&g);
	CHECK(g.len == 4 && g.score == 1 && g.step_ms == 156 && !SNAKE_At(&g, g.fx, g.fy), "food: one longer, a point, faster, new food");
	/* on into the right wall */
	g.fx = 0; g.fy = 0;
	while ((st = SNAKE_Step(&g)) == SN_RUN && steps < 100)
		steps++;
	CHECK(st == SN_OVER && g.x[g.head] == SN_W - 1 && g.best == 1, "the wall ends it (%d steps), the best kept", steps);
	CHECK(SNAKE_Step(&g) == SN_OVER, "over stays over");
	/* itself: a snake of 5 turning round on itself */
	SNAKE_Start(&g, 99u);
	CHECK(g.best == 1 && g.score == 0, "a new game keeps the best");
	g.fx = (uint8_t)(g.x[g.head] + 1); g.fy = g.y[g.head];
	SNAKE_Step(&g);
	g.fx = (uint8_t)(g.x[g.head] + 1); g.fy = g.y[g.head];
	SNAKE_Step(&g);
	CHECK(g.len == 5, "5 long (%u)", g.len);
	g.fx = 0; g.fy = 0;
	SNAKE_Turn(&g, SN_DOWN); SNAKE_Step(&g);
	SNAKE_Turn(&g, SN_LEFT); SNAKE_Step(&g);
	SNAKE_Turn(&g, SN_UP);
	CHECK(SNAKE_Step(&g) == SN_OVER, "down, left, up: into itself");
	/* the tail's cell is free when it moves on: a 4-long snake can chase its tail round a square */
	SNAKE_Start(&g, 7u);
	g.fx = (uint8_t)(g.x[g.head] + 1); g.fy = g.y[g.head];
	SNAKE_Step(&g);
	g.fx = 0; g.fy = 0;
	SNAKE_Turn(&g, SN_DOWN); SNAKE_Step(&g);
	SNAKE_Turn(&g, SN_LEFT); SNAKE_Step(&g);
	SNAKE_Turn(&g, SN_UP);
	CHECK(SNAKE_Step(&g) == SN_RUN && g.len == 4, "4 long round a square: onto where the tail was");
}

int main(void)
{
	typing();
	scope();
	finder();
	recent();
	snake();
	printf("typing, scope, repeater finder, recent, snake: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
