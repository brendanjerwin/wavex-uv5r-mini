/* WaveX Mini / wavexradio.com: host tests for air.c: the names heard, a position in a text, and the relay's rules in a
 * small simulated world: stations that hear each other or not, collisions, lost packets, old radios among them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wavex/air.h"
#include "wavex/aprs.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void names(void)
{
	WhoList l;
	char b[24];

	memset(&l, 0, sizeof l);
	WHO_Add(&l, "ALEX", "N0CALL", 14652000u, 1000u);
	CHECK(!strcmp(WHO_Text(b, &l.it[0]), "ALEX N0CALL"), "%s", b);
	WHO_Add(&l, "", "N0CALL", 14652000u, 2000u);
	CHECK(!strcmp(WHO_Text(b, &l.it[0]), "N0CALL") && l.n == 2, "%s", b);
	WHO_Add(&l, "ALEXANDERXYZ", "KE7ABC/P99", 14652000u, 3000u);
	CHECK(!strcmp(WHO_Text(b, &l.it[0]), "ALEXANDERX KE7ABC/P99") && strlen(b) == 21, "%s", b);
	WHO_Add(&l, "ALEX", "N0CALL", 14652000u, 4000u);
	CHECK(l.n == 3 && l.it[0].t == 4000u && !strcmp(l.it[0].name, "ALEX"), "the same station again: one line, on top");
	for (int i = 0; i < 20; i++) {
		char c[8];
		snprintf(c, sizeof c, "N%dABC", i % 10);
		WHO_Add(&l, "X", c, 14652000u + (uint32_t)i, 5000u + (uint32_t)i * 10000u);
	}
	CHECK(l.n == WHO_N && l.it[0].f == 14652019u, "full: the oldest go");
	CHECK(WHO_Find(&l, 14652019u, 190000u, 194000u) == &l.it[0], "at the end of what was heard there: 195 s, within 2 s of 194");
	CHECK(!WHO_Find(&l, 14652019u, 190000u, 192000u) && !WHO_Find(&l, 14652018u, 190000u, 196000u), "another time, another frequency: no");
}

static void positions(void)
{
	static const struct { const char *t; int32_t la, lo; } Y[] = {
		{ "POS 49.05830,-72.02920", 4905830, -7202920 },
		{ "POS 49.05830,-72.02920 AT THE GATE", 4905830, -7202920 },
		{ "COME HERE POS -33.85680,151.21530", -3385680, 15121530 },
		{ "geo:49.0583,-72.0292", 4905830, -7202920 },
		{ "GEO:49.0583,-72.0292?z=15", 4905830, -7202920 },
		{ "@+049.05830,-072.02920", 4905830, -7202920 },            /* the UV-32's */
		{ "@+045.00000,-100.00000", 4500000, -10000000 },
		{ "POS FN31PR 49.0583N 72.0292W", 4905830, -7202920 },      /* the DM-32's (1.8) */
		{ "POS JO62QM 52.5231N 13.4123E", 5252310, 1341230 },
		{ "ALEX:POS 0.00000,0.00000", 0, 0 },
		{ "https://www.google.com/maps?q=49.0583,-72.0292", 4905830, -7202920 },
	};
	static const char *const N[] = { "", "POS", "POS ", "HELLO", "146.520 446.000", "73", "ON 146.520, OR 446.006", "1.2.3.4",
		"CALL 555.1234", "POS 91.00000,10.00000", "POS 10.00000,181.00000", "POS HELLO", "MEET AT 5.30, 6.15", "POS 49.05830",
		"49.058,", "12345.678,9.123" };
	int32_t la, lo;
	char b[POS_TEXT + 8];

	for (unsigned i = 0; i < sizeof Y / sizeof Y[0]; i++)
		CHECK(POS_Find(Y[i].t, &la, &lo) && la == Y[i].la && lo == Y[i].lo, "\"%s\": %d %d", Y[i].t, la, lo);
	for (unsigned i = 0; i < sizeof N / sizeof N[0]; i++)
		CHECK(!POS_Find(N[i], &la, &lo), "\"%s\" isn't a position (%d %d)", N[i], la, lo);
	CHECK(POS_Find("POS FN31PR", &la, &lo) && la > 4100000 && la < 4180000 && lo < -7260000 && lo > -7280000, "a grid square: %d %d", la, lo);
	CHECK(!strcmp(POS_Put(b, 4905830, -7202920), "POS 49.05830,-72.02920"), "%s", b);
	srand(1);
	for (int i = 0; i < 20000; i++) {
		int32_t a = rand() % 18000001 - 9000000, o = (int32_t)(((int64_t)rand() * 32768 + rand()) % 36000001) - 18000000;
		POS_Put(b, a, o);
		if (strlen(b) > 25 || !POS_Find(b, &la, &lo) || la != a || lo != o) {
			CHECK(0, "%s came back as %d %d (%d %d)", b, la, lo, a, o);
			break;
		}
	}
	checks++;
}

/* ------------------------------------------------------------------------------------------- the relay */
#define NS 5
typedef struct {
	TxtLink l;
	Rly     r;
	int     relay, old;                 /* old: an earlier version (no mark, plain receipts, no waiting for a relay) */
	uint32_t until, t_on;               /* sending until (0: not) */
	uint8_t what, n, pkt[2][32];
	uint32_t at[2];
	int     bad[2];                     /* a packet spoilt at each listener: a bit per station */
	int     shown, own;                 /* texts shown; our own shown as another's (never) */
	uint8_t hops;
	char    last[52];
	int     sent[3];                    /* tries, receipts, repeats */
	uint32_t air;
} St;
static St s[NS];
static int nst, hears[NS][NS], loss;
static uint32_t now;
static int copies[256][4];                 /* a text's number: how often each mark was on the air (3: receipts) */

static void world(int n)
{
	memset(s, 0, sizeof s);
	memset(hears, 0, sizeof hears);
	memset(copies, 0, sizeof copies);
	nst = n;
	loss = 0;
	now = 1000u;
	for (int i = 0; i < n; i++) {
		TXT_Init(&s[i].l, (uint8_t)(0x21 + 2 * i), 1234u + 99u * (uint32_t)i, 0);
		s[i].l.replies = s[i].l.mark = true;
		TXT_Reset(&s[i].l, now);
		RLY_Init(&s[i].r, 777u + 31u * (uint32_t)i, now);
	}
}

static void link2(int a, int b) { hears[a][b] = hears[b][a] = 1; }
static bool on_air(int i) { return s[i].until && (int32_t)(s[i].until - now) > 0; }

static void go(int i, uint8_t what)
{
	St *e = &s[i];
	uint32_t t = now + 30u;

	e->what = what;
	e->t_on = now;
	for (int k = 0; k < e->n; k++) {
		TxtPkt p;
		t += (k ? 20u : 0u) + 960u;
		e->at[k] = t;
		e->bad[k] = 0;
		for (int j = 0; j < nst; j++)
			if (loss && rand() % 100 < loss)
				e->bad[k] |= 1 << j;
		if (TXT_Parse(e->pkt[k], &p) == TXT_MSG && k == e->n - 1)
			copies[p.num][p.hop == TXT_NO_MARK ? 0 : p.hop]++;
	}
	e->until = t + 100u;
	e->sent[what == TXO_MSG ? 0 : what == TXO_REPLY ? 1 : 2]++;
	e->air += e->until - now;
}

static void tick(void)
{
	for (int i = 0; i < nst; i++)              /* two heard at once: both spoilt there; a sender hears nothing */
		for (int a = 0; a < nst; a++)
			if (hears[i][a] && on_air(a))
				for (int k = 0; k < s[a].n; k++) {
					bool in = (int32_t)(now - (s[a].at[k] - 960u)) >= 0 && (int32_t)(now - s[a].at[k]) <= 0;
					bool clash = on_air(i);
					for (int b = 0; b < nst; b++)
						clash |= b != a && hears[i][b] && on_air(b);
					if (in && clash)
						s[a].bad[k] |= 1 << i;
				}
	for (int i = 0; i < nst; i++) {
		St *e = &s[i];
		bool busy = false;
		for (int a = 0; a < nst; a++)
			if (hears[i][a] && s[a].until)
				for (int k = 0; k < s[a].n; k++)
					if (s[a].at[k] == now && !(s[a].bad[k] >> i & 1)) {
						TxtMsg m;
						TxtPkt p;
						TXT_Sync(&e->l);
						TXT_Parse(s[a].pkt[k], &p);
						if (e->relay)
							RLY_Heard(&e->r, s[a].pkt[k], e->l.my_id, now);
						if (TXT_Heard(&e->l, s[a].pkt[k], -90, now, &m) == TXH_MSG) {
							e->shown++;
							e->own += m.id == e->l.my_id;
							e->hops = m.hops;
							strcpy(e->last, m.text);
						}
					}
		if (e->until && (int32_t)(now - e->until) >= 0) {
			TXT_Sent(&e->l, e->what, now);
			if (e->what == TXO_RELAY)
				RLY_Sent(&e->r, true, now - e->t_on, now);
			e->until = 0;
		}
		for (int a = 0; a < nst; a++)
			busy |= hears[i][a] && on_air(a);
		TXT_Channel(&e->l, busy || e->until, busy, now);
	}
	for (int i = 0; i < nst; i++) {
		St *e = &s[i];
		uint8_t w;
		if (e->until)
			continue;
		w = TXT_Next(&e->l, now, e->pkt, &e->n);
		if (w != TXO_NONE)
			go(i, w);
		else if (e->relay && !TXT_OutOpen(&e->l)
		         && RLY_Next(&e->r, TXT_Quiet(&e->l, now, 300u) ? 300u : TXT_Quiet(&e->l, now, 150u) ? 150u : 0, now, e->pkt, &e->n))
			go(i, TXO_RELAY);
	}
	now += 10u;
}

static void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10u) tick(); }

static int most(int hop)                          /* the most copies of one text with this mark */
{
	int m = 0;
	for (int i = 0; i < 256; i++)
		if (copies[i][hop] > m)
			m = copies[i][hop];
	return m;
}

static void relays(void)
{
	const char *longt = "MEET AT THE NORTH TRAILHEAD AT 5:30, BRING WATER..";

	/* A - R - B: A and B don't hear each other; every length of text */
	for (int len = 1; len <= 50; len += 7) {
		char t[51];
		world(3);
		link2(0, 1);
		link2(1, 2);
		s[1].relay = 1;
		s[1].l.replies = false;           /* a relay doesn't confirm by itself (txtradio.c) */
		memcpy(t, longt, 50);
		t[len] = 0;
		TXT_Send(&s[0].l, t, now, TXT_Tries(&s[0].l, now));
		run(30000u);
		CHECK(s[2].shown == 1 && !strcmp(s[2].last, t) && s[2].hops == 1, "%d characters over the hill: \"%s\"", len, s[2].last);
		CHECK(TXT_OutState(&s[0].l) == TXS_DELIVERED && s[0].l.out_rpt.hops == 1, "Delivered, its receipt back the same way (state %u)",
		      TXT_OutState(&s[0].l));
		CHECK(s[0].sent[0] == 1 && s[1].sent[2] == 2 && s[2].sent[1] == 1 && !s[0].shown && !s[0].own,
		      "one try, one repeat, one receipt and its repeat (%d %d %d)", s[0].sent[0], s[1].sent[2], s[2].sent[1]);
		CHECK(s[1].r.texts == 1 && s[1].r.receipts == 1 && !s[1].r.left, "counted");
	}
	/* the same with B's receipts off: "Sent, no receipt", and A knows a relay passed it on */
	world(3);
	link2(0, 1);
	link2(1, 2);
	s[1].relay = 1;
	s[1].l.replies = s[2].l.replies = false;
	TXT_Send(&s[0].l, "HI", now, 3);
	run(60000u);
	CHECK(s[2].shown == 1 && TXT_OutState(&s[0].l) >= TXS_NOREPLY && s[0].l.out_via == 1 && s[1].sent[2] == 1, "one repeat for all its tries");

	/* everybody hears everybody: no storm, nobody shown twice, A not shown its own */
	world(4);
	for (int i = 0; i < 4; i++)
		for (int j = i + 1; j < 4; j++)
			link2(i, j);
	s[1].relay = s[2].relay = 1;
	s[1].l.replies = s[2].l.replies = false;
	TXT_Send(&s[0].l, "ALL HERE", now, 3);
	run(60000u);
	CHECK(s[3].shown == 1 && !s[0].shown && s[1].sent[2] <= 2 && s[2].sent[2] <= 2 && most(1) + most(2) <= 2,
	      "two relays in one place: each repeats it once (%d %d)", s[1].sent[2], s[2].sent[2]);
	CHECK(TXT_OutState(&s[0].l) == TXS_DELIVERED && s[0].l.out_rpt.hops == 0 && s[0].l.out_rpt.dbm == -90, "Delivered directly, with the level");

	/* a line of two relays, then of three: two repeats at most, so the last station gets it only with two */
	for (int extra = 0; extra < 2; extra++) {
		int last = 3 + extra;
		world(4 + extra);
		for (int i = 0; i < last; i++)
			link2(i, i + 1);
		for (int i = 1; i < last; i++) {
			s[i].relay = 1;
			s[i].l.replies = false;
		}
		TXT_Send(&s[0].l, "FAR AWAY", now, 8);
		run(90000u);
		CHECK(s[last].shown == !extra, "%d relays in a line: %s", 2 + extra, extra ? "not further than two repeats" : "it arrives");
		if (!extra)
			CHECK(TXT_OutState(&s[0].l) == TXS_DELIVERED && s[0].l.out_rpt.hops == 2 && s[last].hops == 2, "and is confirmed, through 2 relays");
		CHECK(most(1) <= 2 && most(2) <= 2, "no text repeated more than once by a station (%d %d)", most(1), most(2));
	}

	/* an old radio's text (no mark) is not repeated: it would show it as a new one and confirm it to itself */
	world(3);
	link2(0, 1);
	link2(1, 2);
	s[0].l.mark = false;
	s[1].relay = 1;
	s[1].l.replies = false;
	TXT_Send(&s[0].l, "FROM AN OLD ONE", now, 8);
	run(60000u);
	CHECK(!s[1].sent[2] && s[1].r.left == 1 && s[1].r.why == RLY_WHY_OLD, "an old radio's text: left out once, said why");
	/* the relay's user texts too; a relay's own text isn't repeated by itself */
	s[0].l.replies = false;               /* (two receipts at once would spoil each other: the protocol is for two) */
	TXT_Send(&s[1].l, "MINE", now, 3);
	run(20000u);
	CHECK(s[0].shown == 1 && s[2].shown == 1 && !s[1].sent[2] && TXT_OutState(&s[1].l) == TXS_DELIVERED, "the relay's own text");

	/* the limits: a text every 6 s: six sends a minute, a tenth of the time after the first minute's worth */
	{
		uint32_t t0;
		int inmin = 0, worst = 0;
		uint32_t starts[400];
		int ns = 0, was = 0;
		world(2);
		link2(0, 1);
		s[1].relay = 1;
		s[1].l.replies = false;
		t0 = now;
		for (int i = 0; i < 300; i++) {
			TXT_Send(&s[0].l, longt, now, 1);
			for (int k = 0; k < 600; k++) {
				tick();
				if (s[1].sent[2] != was) {
					was = s[1].sent[2];
					starts[ns++] = now;
				}
			}
		}
		for (int i = 0; i < ns; i++) {
			inmin = 0;
			for (int j = i; j < ns && starts[j] - starts[i] < 59900u; j++)
				inmin++;
			if (inmin > worst)
				worst = inmin;
		}
		CHECK(worst <= 6, "at most six a minute (%d)", worst);
		CHECK(s[1].air <= RLY_AIR_MS + (now - t0) / 10u + 2200u && s[1].r.why == RLY_WHY_LIMIT && s[1].r.left > 100,
		      "half an hour of texts: %u s on the air of %u", (unsigned)(s[1].air / 1000u), (unsigned)((now - t0) / 1000u));
		printf("     relay, a long text every 6 s for %u min: %d repeats, %u s on the air, %u left out\n",
		       (unsigned)((now - t0) / 60000u), s[1].sent[2], (unsigned)(s[1].air / 1000u), s[1].r.left);
	}
	/* a channel that never gets quiet: dropped, not sent into it */
	{
		Rly r;
		uint8_t pk[2][32], n;
		RLY_Init(&r, 5, 0);
		TXT_BuildMsg(pk, 0x2B, 1, "BUSY");
		TXT_Mark(pk[0], 0);
		RLY_Heard(&r, pk[0], 0x41, 1000u);
		for (now = 1000u; now < 20000u; now += 10u)
			CHECK(!RLY_Next(&r, 0, now, pk, &n), "sent on a busy channel");
		CHECK(!r.q[0].on && r.left == 1 && r.why == RLY_WHY_BUSY, "never quiet: dropped");
	}

	/* a chat over the hill with losses, both ways, 400 texts: nothing twice, nothing of one's own, no storm */
	srand(7);
	for (int l = 0; l <= 20; l += 10) {
		int sentn = 0, got = 0, delivered = 0;
		world(3);
		loss = l;
		link2(0, 1);
		link2(1, 2);
		s[1].relay = 1;
		s[1].l.replies = false;
		for (int i = 0; i < 200; i++) {
			int a = i & 1 ? 2 : 0;
			int before = s[2 - a].shown;
			char t[24];
			snprintf(t, sizeof t, "TEXT %d", i);
			TXT_Send(&s[a].l, t, now, 8);
			sentn++;
			run(61000u);
			CHECK(!TXT_OutOpen(&s[a].l), "a result within a minute");
			got += s[2 - a].shown == before + 1 && !strcmp(s[2 - a].last, t);
			CHECK(s[2 - a].shown <= before + 1, "shown twice");
			delivered += TXT_OutState(&s[a].l) == TXS_DELIVERED;
			if (TXT_OutState(&s[a].l) == TXS_DELIVERED)
				CHECK(s[2 - a].shown == before + 1, "Delivered means it was shown");
		}
		CHECK(!s[0].own && !s[2].own, "nobody was shown a text of his own");
		CHECK(got >= sentn * (l == 0 ? 100 : l == 10 ? 85 : 70) / 100, "%d %% lost: %d of %d arrived", l, got, sentn);
		printf("     over one relay, %d %% of the packets lost on each path: %d of %d texts arrived, %d confirmed\n", l, got, sentn, delivered);
	}
}

int main(void)
{
	names();
	positions();
	relays();
	printf("names, positions, relay: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
