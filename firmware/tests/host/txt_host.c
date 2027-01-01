/* WaveX Mini / wavexradio.com: host tests for TEXT (txt.c), the data transmit rules and the Morse ID (txp.c).
 * Every test vector of research/TEXT-PROTOCOL.md section 8, then two links talking through a simulated channel. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "wavex/txt.h"
#include "wavex/txp.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int hexbytes(const char *s, uint8_t *out, int max)
{
	int n = 0;
	while (*s && n < max) {
		while (*s == ' ')
			s++;
		if (!*s)
			break;
		out[n++] = (uint8_t)strtoul(s, (char **)&s, 16);
	}
	return n;
}

static int hexwords(const char *s, uint16_t *out)
{
	int n = 0;
	while (*s && n < 16) {
		while (*s == ' ')
			s++;
		if (!*s)
			break;
		out[n++] = (uint16_t)strtoul(s, (char **)&s, 16);
	}
	return n;
}

static void raw_of(const uint8_t *wire, uint8_t *raw) { memcpy(raw, wire, 32); TXT_Whiten(raw); }

static void vec_msg(const char *name, uint8_t id, uint8_t num, const char *text, uint8_t part,
                    const char *pkt, const char *wh, const char *words)
{
	uint8_t built[2][32], want[32], raw[32];
	uint16_t w[16], ww[16];
	uint8_t parts = TXT_BuildMsg(built, id, num, text);

	CHECK(parts > part, "%s: parts %u", name, parts);
	hexbytes(pkt, want, 32);
	raw_of(built[part], raw);
	CHECK(memcmp(raw, want, 32) == 0, "%s: packet differs", name);
	if (*wh) {
		hexbytes(wh, want, 32);
		CHECK(memcmp(built[part], want, 32) == 0, "%s: whitened differs", name);
	}
	TXT_Words(built[part], w);
	hexwords(words, ww);
	CHECK(memcmp(w, ww, sizeof w) == 0, "%s: words differ", name);
}

static void vectors(void)
{
	uint8_t seq[32] = { 0 }, want[32], p[32], back[32];
	uint16_t w[16];
	TxtPkt pk;

	TXT_Whiten(seq);
	hexbytes("A5 57 AE 41 82 19 32 64 C8 8D 07 0E 1C 38 70 E0 DD A7 53 A6 51 A2 59 B2 79 F2 F9 EF C3 9B 2B 56", want, 32);
	CHECK(memcmp(seq, want, 32) == 0, "whitening sequence (3.3)");

	vec_msg("8.1 HELLO", 0x2B, 0x07, "HELLO", 0,
		"B5 2B 07 01 48 45 4C 4C 4F 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 B6 55 55",
		"10 7C A9 40 CA 5C 7E 28 87 8D 07 0E 1C 38 70 E0 DD A7 53 A6 51 A2 59 B2 79 F2 F9 EF C3 2D 7E 03",
		"7C10 40A9 5CCA 287E 8D87 0E07 381C E070 A7DD A653 A251 B259 F279 EFF9 2DC3 037E");
	const char *meet = "MEET AT THE NORTH TRAILHEAD AT 5:30, BRING WATER";
	CHECK(strlen(meet) == 48, "8.2 text is 48 characters");
	vec_msg("8.2 part 0", 0x2B, 0x08, meet, 0,
		"B5 2B 08 02 4D 45 45 54 20 41 54 20 54 48 45 20 4E 4F 52 54 48 20 54 52 41 49 4C 48 45 F9 55 55",
		"10 7C A6 43 CF 5C 77 30 E8 CC 53 2E 48 70 35 C0 93 E8 01 F2 19 82 0D E0 38 BB B5 A7 86 62 7E 03",
		"7C10 43A6 5CCF 3077 CCE8 2E53 7048 C035 E893 F201 8219 E00D BB38 A7B5 6286 037E");
	vec_msg("8.2 part 1", 0x2B, 0x08, meet, 1,
		"B5 2B 08 12 41 44 20 41 54 20 35 3A 33 30 2C 20 42 52 49 4E 47 20 57 41 54 45 52 00 00 E1 55 55",
		"10 7C A6 53 C3 5D 12 25 9C AD 32 34 2F 08 5C C0 9F F5 1A E8 16 82 0E F3 2D B7 AB EF C3 7A 7E 03",
		"7C10 53A6 5DC3 2512 AD9C 3432 082F C05C F59F E81A 8216 F30E B72D EFAB 7AC3 037E");
	vec_msg("8.4 PING 001", 0x2B, 0x09, "PING 001", 0,
		"B5 2B 09 01 50 49 4E 47 20 30 30 31 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 23 55 55",
		"", "7C10 40A7 50D2 237C BDE8 3F37 381C E070 A7DD A653 A251 B259 F279 EFF9 B8C3 037E");

	/* 8.3: the reply, and Open's form of it (byte 2 = the number): both are replies to 0x2B / 0x07 */
	TXT_BuildReply(p, 0x4D, 0x2B, 0x07);
	raw_of(p, back);
	hexbytes("B5 4D 00 00 2B 07 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 8E 55 55", want, 32);
	CHECK(memcmp(back, want, 32) == 0, "8.3 reply packet");
	hexbytes("10 1A AE 41 A9 1E 32 64 C8 8D 07 0E 1C 38 70 E0 DD A7 53 A6 51 A2 59 B2 79 F2 F9 EF C3 15 7E 03", want, 32);
	CHECK(memcmp(p, want, 32) == 0, "8.3 reply whitened");
	{
		const char *forms[2] = {
			"1A10 41AE 1EA9 6432 8DC8 0E07 381C E070 A7DD A653 A251 B259 F279 EFF9 15C3 037E",
			"1A10 41A9 1EA9 6432 8DC8 0E07 381C E070 A7DD A653 A251 B259 F279 EFF9 0EC3 037E" };
		for (int i = 0; i < 2; i++) {
			hexwords(forms[i], w);
			TXT_Unwords(w, p);
			CHECK(TXT_Parse(p, &pk) == TXT_REPLY && pk.id == 0x4D && pk.to_id == 0x2B && pk.to_num == 0x07,
			      "8.3 reply form %d parses as a reply to 2B/07", i);
		}
	}
	/* parse the messages back */
	hexwords("7C10 40A9 5CCA 287E 8D87 0E07 381C E070 A7DD A653 A251 B259 F279 EFF9 2DC3 037E", w);
	TXT_Unwords(w, p);
	CHECK(TXT_Parse(p, &pk) == TXT_MSG && pk.id == 0x2B && pk.num == 7 && pk.parts == 1 && pk.part == 0
	      && strcmp(pk.text, "HELLO") == 0, "8.1 parses to HELLO");

	/* 8.5: what a receiver must drop */
	w[0] = 0x7C11;
	TXT_Unwords(w, p);
	CHECK(TXT_Parse(p, &pk) == TXT_BAD, "8.5 bad magic dropped");
	hexwords("7C10 40A9 5CCB 287E 8D87 0E07 381C E070 A7DD A653 A251 B259 F279 EFF9 2DC3 037E", w);
	TXT_Unwords(w, p);
	CHECK(TXT_Parse(p, &pk) == TXT_BAD, "8.5 changed byte 4: checksum dropped");
	for (int k = 0; k < 2; k++) {
		uint8_t r[32] = { 0xB5, 0x2B, 0x07, k ? 0x22 : 0x03, 'A' };
		r[29] = TXT_Sum(r);
		r[30] = r[31] = 0x55;
		TXT_Whiten(r);
		CHECK(TXT_Parse(r, &pk) == TXT_BAD, "8.5 invalid parts byte %02X dropped", k ? 0x22 : 0x03);
	}
	/* the filler isn't required; unprintable bytes become '?' */
	{
		uint8_t r[32] = { 0xB5, 0x11, 0x01, 0x01, 'H', 0x07, 'Y' };
		r[29] = TXT_Sum(r);
		r[30] = 0x00;
		r[31] = 0xFF;
		TXT_Whiten(r);
		CHECK(TXT_Parse(r, &pk) == TXT_MSG && strcmp(pk.text, "H?Y") == 0, "filler not checked; 0x07 shown as ?");
	}
	/* 50 characters at most; 26 makes two parts */
	{
		uint8_t b[2][32];
		char t[80];
		memset(t, 'X', 79);
		t[79] = 0;
		CHECK(TXT_BuildMsg(b, 1, 1, t) == 2, "long text: two parts");
		raw_of(b[1], p);
		CHECK(p[3] == 0x12 && p[28] == 'X', "the second part holds characters 26-50");
		t[26] = 0;
		CHECK(TXT_BuildMsg(b, 1, 1, t) == 2, "26 characters: two parts");
		t[25] = 0;
		CHECK(TXT_BuildMsg(b, 1, 1, t) == 1, "25 characters: one part");
		CHECK(TXT_BuildMsg(b, 1, 1, "") == 0, "empty: nothing");
	}
}

/* ------------------------------------------------------------------------------------------- two radios */
/* Two links talking through a simulated channel, 10 ms a step: a transmission is a 30 ms lead-in, 960 ms a packet
 * (20 ms between two), a 30 ms tail (txtradio.c); each packet reaches the other radio at its end (its sync counted
 * then). A radio can send the way the WaveX DM-32 1.7 does before it has heard a WaveX radio (its software modem steps
 * the byte order and the polarity from try to try: wxtext.c tx_pick), and a third station can keep the channel busy. */
#define LOG_N 64
typedef struct {
	TxtLink l;
	uint32_t tx_until;          /* sending until (0: not) */
	uint8_t what, n, pkt[2][32];
	uint32_t pkt_at[2];
	int heard_msgs, repeats;
	char last[64];
	uint8_t last_how;
	int dm32;                   /* sends as the DM-32 does before it has learned: try k: byte order and polarity k */
	int tries_sent;
	struct { uint32_t on, off; uint8_t what; } log[LOG_N];
	int nlog;
} Radio;

static uint32_t g_now, g_t0;     /* g_t0: when the radios start listening */
static int g_drop_from;          /* drop packets sent by this radio ... */
static int g_drop_count;         /* ... this many of them (then deliver again) */
static int g_drop_part = -1;     /* only this part (-1: any) */
static int g_third_busy;         /* a third station: 1 carrier with the squelch open, 2 noise (busy, squelch shut) */
static uint32_t g_third_until;
static uint8_t g_third_pkt[32];  /* ... and a packet of its own heard at g_third_pkt_at (0: none) */
static uint32_t g_third_pkt_at;

static void dm32_variant(uint8_t *p, int k)      /* the bytes as a chip receiver hands them over (k: 0-3) */
{
	uint8_t c[32];
	memcpy(c, p, 32);
	for (int i = 0; i < 32; i++)
		p[i] = (uint8_t)(c[k & 2 ? i ^ 1 : i] ^ (k & 1 ? 0xFF : 0));
}

static void air_start(Radio *r, uint32_t now)
{
	uint32_t t = now + 30u;      /* lead-in */
	for (unsigned k = 0; k < r->n; k++) {
		if (k)
			t += 20u;
		t += 960u;
		r->pkt_at[k] = t;
	}
	r->tx_until = t + 30u;       /* tail */
	if (r->what == TXO_MSG && r->dm32)
		for (unsigned k = 0; k < r->n; k++)
			dm32_variant(r->pkt[k], r->tries_sent & 3);
	if (r->what == TXO_MSG)
		r->tries_sent++;
	if (r->nlog < LOG_N) {
		r->log[r->nlog].on = now;
		r->log[r->nlog].off = r->tx_until;
		r->log[r->nlog].what = r->what;
		r->nlog++;
	}
}

static void hear(Radio *me, const uint8_t *pkt, uint32_t now)
{
	TxtMsg m;
	uint8_t h;
	TXT_Sync(&me->l);
	h = TXT_Heard(&me->l, pkt, -90, now, &m);
	if (h == TXH_MSG) {
		me->heard_msgs++;
		strcpy(me->last, m.text);
		me->last_how = m.how;
	} else if (h == TXH_REPEAT)
		me->repeats++;
}

static void step(Radio *rs, int self, uint32_t now)
{
	Radio *me = &rs[self], *other = &rs[1 - self];
	bool other_on = other->tx_until && (int32_t)(other->tx_until - now) > 0;
	bool third = g_third_busy && (int32_t)(g_third_until - now) > 0;

	/* packets of the other radio arrive at their ends */
	if (other->tx_until)
		for (unsigned k = 0; k < other->n; k++)
			if (other->pkt_at[k] == now) {
				bool drop = g_drop_from == 1 - self && g_drop_count > 0 && (g_drop_part < 0 || g_drop_part == (int)k);
				if (drop) {
					g_drop_count--;
					continue;
				}
				hear(me, other->pkt[k], now);
			}
	if (g_third_pkt_at && g_third_pkt_at == now)
		hear(me, g_third_pkt, now);
	if (me->tx_until && (int32_t)(now - me->tx_until) >= 0) {
		TXT_Sent(&me->l, me->what, me->tx_until);
		me->tx_until = 0;
	}
	TXT_Channel(&me->l, other_on || third || me->tx_until, other_on || (third && g_third_busy == 1), now);
	if (!me->tx_until) {
		me->what = TXT_Next(&me->l, now, me->pkt, &me->n);
		if (me->what != TXO_NONE)
			air_start(me, now);
	}
}

static void run(Radio *rs, uint32_t from, uint32_t ms)
{
	for (g_now = from; g_now != from + ms; g_now += 10u) {
		step(rs, 0, g_now);
		step(rs, 1, g_now);
	}
}

/* runs until A's text has a result (or `ms` passed): when it got it */
static uint32_t run_until_result(Radio *rs, uint32_t from, uint32_t ms)
{
	for (g_now = from; g_now != from + ms; g_now += 10u) {
		step(rs, 0, g_now);
		step(rs, 1, g_now);
		if (!TXT_OutOpen(&rs[0].l))
			return g_now;
	}
	return 0;
}

static void pair(Radio *rs, bool b_replies)
{
	memset(rs, 0, 2 * sizeof *rs);
	TXT_Init(&rs[0].l, 0x2B, 12345, TXT_DEFAULT_OFFSET);
	TXT_Init(&rs[1].l, 0x4D, 777, TXT_DEFAULT_OFFSET);
	rs[0].l.replies = true;
	rs[1].l.replies = b_replies;
	TXT_Reset(&rs[0].l, g_t0);
	TXT_Reset(&rs[1].l, g_t0);
	g_drop_from = -1;
	g_drop_count = 0;
	g_drop_part = -1;
	g_third_busy = 0;
	g_third_pkt_at = 0;
}

/* A's tries: each one 1.8-2.7 s after the last one ended (the DM-32's timing), and none longer than one transmission */
static bool tries_spaced(const Radio *a, int *bad_gap)
{
	uint32_t prev_off = 0;
	*bad_gap = 0;
	for (int i = 0; i < a->nlog; i++) {
		if (a->log[i].what != TXO_MSG)
			continue;
		if (prev_off) {
			uint32_t gap = a->log[i].on - prev_off;
			if (gap < TXT_RETRY_MS || gap > TXT_RETRY_MS + TXT_RETRY_RND + 10u) {
				*bad_gap = (int)gap;
				return false;
			}
		}
		prev_off = a->log[i].off;
	}
	return true;
}

static int msg_tx(const Radio *r)
{
	int n = 0;
	for (int i = 0; i < r->nlog; i++)
		n += r->log[i].what == TXO_MSG;
	return n;
}

static void links(void)
{
	Radio r[2];
	uint32_t t0, done;
	int gap;
	const char *meet = "MEET AT THE NORTH TRAILHEAD AT 5:30, BRING WATER";

	/* 1: a one-part message, confirmed at the first try, in about 1.5 s */
	for (int wrap = 0; wrap < 2; wrap++) {
		g_t0 = t0 = wrap ? 0xFFFFF000u : 1000u;     /* also across the millisecond counter's wrap */
		pair(r, true);
		CHECK(TXT_Send(&r[0].l, "HELLO", t0, TXT_TRIES), "send accepted");
		CHECK(!TXT_Send(&r[0].l, "AGAIN", t0, TXT_TRIES), "one message at a time");
		done = run_until_result(r, t0, 4000u);
		CHECK(r[1].heard_msgs == 1 && strcmp(r[1].last, "HELLO") == 0, "B shows HELLO once (wrap %d)", wrap);
		CHECK(TXT_OutState(&r[0].l) == TXS_DELIVERED && TXT_OutTry(&r[0].l) == 1, "A: delivered at try 1 (wrap %d)", wrap);
		CHECK(done && done - t0 <= 2500u, "A: Delivered %u ms after the press (wrap %d)", (unsigned)(done - t0), wrap);
		run(r, done, 3000u);
		CHECK(r[1].l.replied == 1 && msg_tx(&r[0]) == 1, "B sent one reply, A one try");
	}

	g_t0 = 0;
	/* 2: B doesn't confirm (its receipts are off) and nothing else is heard: eight tries 1.8-2.7 s apart, then "No
	 * reply heard"; B shows it once. The longest a one-part text waits for its result on a quiet channel: 8 tries of
	 * 1.02 s, 7 gaps of 2.7 s at most and the last try's 1.8 s: under 30 s */
	pair(r, false);
	TXT_Send(&r[0].l, "NOBODY HOME", 1000u, TXT_TRIES);
	done = run_until_result(r, 1000u, 120000u);
	CHECK(TXT_OutState(&r[0].l) == TXS_NOREPLY && TXT_OutTry(&r[0].l) == 8, "A: No reply heard after 8 tries (%u, %u tries)",
	      TXT_OutState(&r[0].l), TXT_OutTry(&r[0].l));
	CHECK(r[1].heard_msgs == 1 && r[1].repeats == 7 && r[1].l.replied == 0, "B: shown once, 7 repeats, no reply");
	CHECK(tries_spaced(&r[0], &gap), "A: each try 1.8-2.7 s after the last one ended (a gap of %d ms)", gap);
	CHECK(done && done - 1000u <= 30000u && done - 1000u >= 8u * 1020u + 7u * TXT_RETRY_MS + TXT_LAST_MS - 10u,
	      "the longest wait, one part, quiet channel: %u ms (at most 30 s)", (unsigned)(done - 1000u));
	printf("     longest wait for a result, ham, one part, no receipt: %.1f s\n", (done - 1000u) / 1000.0);

	/* 2b: the same with two parts: under 38 s */
	pair(r, false);
	TXT_Send(&r[0].l, meet, 1000u, TXT_TRIES);
	done = run_until_result(r, 1000u, 120000u);
	CHECK(TXT_OutState(&r[0].l) == TXS_NOREPLY && done && done - 1000u <= 38000u,
	      "the longest wait, two parts, quiet channel: %u ms (at most 38 s)", (unsigned)(done - 1000u));
	printf("     longest wait for a result, ham, two parts, no receipt: %.1f s\n", (done - 1000u) / 1000.0);

	/* 2c: packets heard while the text was tried, none the receipt: "Not confirmed" (UV-32 9.2b) */
	pair(r, false);
	TXT_BuildReply(g_third_pkt, 0x77, 0x11, 0x22);   /* a receipt for another radio's text */
	g_third_pkt_at = 9000u;
	TXT_Send(&r[0].l, "ANYONE", 1000u, TXT_TRIES);
	run_until_result(r, 1000u, 120000u);
	CHECK(TXT_OutState(&r[0].l) == TXS_NOTCONF, "A: Not confirmed when packets were heard (%u)", TXT_OutState(&r[0].l));

	/* 3: B's first reply is lost: A tries again, B replies to the repeat, shows nothing new */
	pair(r, true);
	g_drop_from = 1;
	g_drop_count = 1;
	TXT_Send(&r[0].l, "ARE YOU THERE", 1000u, TXT_TRIES);
	run(r, 1000u, 8000u);
	CHECK(TXT_OutState(&r[0].l) == TXS_DELIVERED && TXT_OutTry(&r[0].l) == 2, "lost reply: delivered at try 2");
	CHECK(r[1].heard_msgs == 1 && r[1].repeats == 1 && r[1].l.replied == 2, "B: once, one repeat, two replies");

	/* 4: two parts, part 0 lost on the first try: joined on the second; the reply waits 1.25 s after part 0 */
	pair(r, true);
	g_drop_from = 0;
	g_drop_count = 1;
	g_drop_part = 0;
	TXT_Send(&r[0].l, meet, 1000u, TXT_TRIES);
	run(r, 1000u, 12000u);
	CHECK(r[1].heard_msgs == 1 && strcmp(r[1].last, meet) == 0, "two parts joined across tries: '%s'", r[1].last);
	CHECK(TXT_OutState(&r[0].l) == TXS_DELIVERED && TXT_OutTry(&r[0].l) == 2, "two parts: delivered at try 2");

	/* 4b: B sends as the DM-32 does before it has heard a WaveX radio: try 1 byte-swapped and inverted ways too; A reads
	 * every way at once (both byte orders and polarities), so B's text is shown and confirmed at its first try */
	for (int k = 0; k < 4; k++) {
		pair(r, true);
		r[1].dm32 = 1;
		r[1].tries_sent = k;             /* its first try goes out the k-th way */
		TXT_Send(&r[1].l, "FROM A DM32", 1000u, TXT_TRIES);
		run(r, 1000u, 6000u);
		CHECK(r[0].heard_msgs == 1 && !strcmp(r[0].last, "FROM A DM32") && r[0].last_how == k
		      && TXT_OutState(&r[1].l) == TXS_DELIVERED && TXT_OutTry(&r[1].l) == 1,
		      "DM-32-style sender, way %d (%s): shown, delivered at try 1 (how %u)", k,
		      k == 0 ? "as the chip" : k == 1 ? "inverted" : k == 2 ? "swapped" : "both", r[0].last_how);
	}

	/* 5: a reply due while a third station talks (squelch open): it waits and gives up 3 s late */
	{
		TxtLink b;
		TxtMsg m;
		uint8_t pk[2][32], n;
		TXT_Init(&b, 0x4D, 5, TXT_DEFAULT_OFFSET);
		b.replies = true;
		TXT_BuildMsg(pk, 0x2B, 0x40, "HI");
		CHECK(TXT_Heard(&b, pk[0], -80, 10000u, &m) == TXH_MSG, "heard HI");
		uint32_t t, sent = 0;
		for (t = 10000u; t < 14000u; t += 10u) {
			TXT_Channel(&b, true, true, t);
			if (TXT_Next(&b, t, pk, &n) == TXO_REPLY)
				sent = t;
		}
		CHECK(!sent && !b.rep, "squelch open the whole time: the reply is dropped after 3 s");
		/* noise only (busy reading, squelch shut): sent 500 ms after it was due */
		TXT_BuildMsg(pk, 0x2B, 0x41, "HO");
		TXT_Heard(&b, pk[0], -80, 20000u, &m);
		sent = 0;
		for (t = 20000u; t < 22000u && !sent; t += 10u) {
			TXT_Channel(&b, true, false, t);
			if (TXT_Next(&b, t, pk, &n) == TXO_REPLY)
				sent = t;
		}
		CHECK(sent == 20750u, "noise only: the reply goes at due + 500 ms (%u)", (unsigned)sent);
		/* busy lock: noise only holds it too, and it is dropped 3 s late */
		b.bcl = true;
		TXT_BuildMsg(pk, 0x2B, 0x42, "HU");
		TXT_Heard(&b, pk[0], -80, 30000u, &m);
		sent = 0;
		for (t = 30000u; t < 34000u; t += 10u) {
			TXT_Channel(&b, true, false, t);
			if (TXT_Next(&b, t, pk, &n) == TXO_REPLY)
				sent = t;
		}
		CHECK(!sent && !b.rep, "busy lock, noise only: no reply goes, dropped after 3 s");
	}

	/* 6: a retry when the channel stays busy goes 2 s after it was due; the wait after a try is 1.8-2.7 s */
	{
		TxtLink a;
		uint8_t pk[2][32], n;
		uint32_t t, first = 0, second = 0;
		TXT_Init(&a, 0x2B, 99, TXT_DEFAULT_OFFSET);
		TXT_Send(&a, "BUSY TEST", 0, TXT_TRIES);
		CHECK(TXT_Next(&a, 0, pk, &n) == TXO_MSG && n == 1, "try 1 at once");
		TXT_Sent(&a, TXO_MSG, 1000u);
		first = a.out_due;
		for (t = 1000u; t < 8000u && !second; t += 10u) {
			TXT_Channel(&a, true, true, t);
			if (TXT_Next(&a, t, pk, &n) == TXO_MSG)
				second = t;
		}
		CHECK(second == ((first + TXT_LATE_MS + 9u) / 10u) * 10u, "busy: try 2 at due + 2 s (%u, due %u)",
		      (unsigned)second, (unsigned)first);
		CHECK(first >= 1000u + TXT_RETRY_MS && first < 1000u + TXT_RETRY_MS + TXT_RETRY_RND, "retry wait 1.8-2.7 s (%u)",
		      (unsigned)first);
	}

	/* 6b: busy lock on a channel that never gets quiet: nothing more goes out, and at a minute after the press the text
	 * ends as Channel busy (never longer); try 1 itself held on a busy channel the same way */
	for (int at_first = 0; at_first < 2; at_first++) {
		TxtLink a;
		uint8_t pk[2][32], n;
		uint32_t t, extra = 0;
		TXT_Init(&a, 0x2B, 99, TXT_DEFAULT_OFFSET);
		a.bcl = true;
		TXT_Send(&a, "HELD", 0, TXT_TRIES);
		if (!at_first) {
			TXT_Next(&a, 0, pk, &n);
			TXT_Sent(&a, TXO_MSG, 1000u);
		}
		for (t = 1000u; t < 70000u && TXT_OutOpen(&a); t += 10u) {
			TXT_Channel(&a, true, false, t);
			if (TXT_Next(&a, t, pk, &n) == TXO_MSG)
				extra++;
		}
		CHECK(!extra && TXT_OutState(&a) == TXS_BUSY && t == TXT_CAP_MS + 10u,
		      "busy lock, busy for good (%s): nothing more sent, Channel busy at %u ms", at_first ? "try 1" : "try 2",
		      (unsigned)t - 10u);
	}

	/* 6c: busy lock, busy for 6 s while waiting: the retries are held, then go on once it is quiet */
	{
		TxtLink a;
		uint8_t pk[2][32], n;
		uint32_t t, held_sent = 0, after = 0;
		TXT_Init(&a, 0x2B, 98, TXT_DEFAULT_OFFSET);
		a.bcl = true;
		TXT_Send(&a, "HOLD ON", 0, TXT_TRIES);
		TXT_Next(&a, 0, pk, &n);
		TXT_Sent(&a, TXO_MSG, 1000u);
		for (t = 1000u; t < 14000u; t += 10u) {
			bool busy = t < 7000u;
			TXT_Channel(&a, busy, false, t);
			if (TXT_Next(&a, t, pk, &n) == TXO_MSG) {
				if (busy)
					held_sent++;
				else if (!after)
					after = t;
				TXT_Sent(&a, TXO_MSG, t + 1000u);
			}
		}
		CHECK(!held_sent && after == 6990u + TXT_QUIET_MS, "busy lock: held while busy, the next try 150 ms after the "
		      "last busy reading (%u)", (unsigned)after);
	}

	/* 6d: no busy lock, a channel busy the whole time (noise): every retry 2 s late; even two parts end in under a
	 * minute (the longest wait the user can see on the ham bands) */
	{
		uint32_t worst = 0;
		for (int parts = 1; parts <= 2; parts++) {
			TxtLink a;
			uint8_t pk[2][32], n;
			uint32_t t, until = 0;
			TXT_Init(&a, 0x2B, 97, TXT_DEFAULT_OFFSET);
			TXT_Send(&a, parts == 2 ? meet : "NOISY", 0, TXT_TRIES);
			for (t = 0; t < 120000u && TXT_OutOpen(&a); t += 10u) {
				uint8_t w;
				TXT_Channel(&a, true, false, t);
				if (until && t == until) {
					TXT_Sent(&a, TXO_MSG, t);
					until = 0;
				}
				if (!until && (w = TXT_Next(&a, t, pk, &n)) == TXO_MSG)
					until = t + 30u + n * 960u + (n - 1u) * 20u + 30u;
			}
			if (t > worst)
				worst = t;
			CHECK(TXT_OutState(&a) == TXS_NOREPLY && TXT_OutTry(&a) == 8 && t < TXT_CAP_MS,
			      "no busy lock, noise the whole time, %d part(s): 8 tries, a result at %u ms", parts, (unsigned)t);
		}
		printf("     longest wait for a result, ham, busy channel, no busy lock: %.1f s (busy lock: %u s at most)\n",
		       worst / 1000.0, TXT_CAP_MS / 1000u);
	}

	/* 7: our own packet heard back is dropped; another radio with our ID is taken, and we change ID */
	{
		TxtLink a;
		TxtMsg m;
		uint8_t pk[2][32], n;
		TXT_Init(&a, 0x2B, 3, TXT_DEFAULT_OFFSET);
		TXT_Send(&a, "ECHO", 0, TXT_TRIES);
		TXT_Next(&a, 0, pk, &n);
		CHECK(TXT_Heard(&a, pk[0], -60, 100u, &m) == TXH_OTHER, "own packet heard back: dropped");
		TXT_BuildMsg(pk, 0x2B, (uint8_t)(a.out_num + 77u), "SAME ID");
		CHECK(TXT_Heard(&a, pk[0], -60, 200u, &m) == TXH_MSG && a.clash, "another radio with our ID: shown, clash");
		TXT_Stop(&a);
		CHECK(TXT_OutState(&a) == TXS_STOPPED, "EXIT: the message being tried stops");
		CHECK(TXT_Send(&a, "NEXT", 300u, TXT_TRIES) && a.my_id != 0x2B && (a.my_id & 1u), "a new odd ID before sending");
	}

	/* 8: parts not joined within 40 s are dropped */
	{
		TxtLink b;
		TxtMsg m;
		uint8_t pk[2][32];
		TXT_Init(&b, 0x4D, 8, TXT_DEFAULT_OFFSET);
		TXT_BuildMsg(pk, 0x2B, 0x50, meet);
		CHECK(TXT_Heard(&b, pk[1], -80, 0, &m) == TXH_PART, "part 1 alone: waiting");
		TXT_Channel(&b, false, false, 41000u);
		CHECK(TXT_Heard(&b, pk[0], -80, 41000u, &m) == TXH_PART, "part 0 after 41 s: the old part was dropped");
		CHECK(TXT_Heard(&b, pk[1], -80, 42000u, &m) == TXH_MSG, "both parts again: joined");
	}

	/* 9: the receive offset: -550 Hz to start, the search while waiting, learned from a good packet */
	{
		TxtLink a;
		TxtMsg m;
		uint8_t pk[2][32], n;
		static const int16_t want[8] = { -550, -950, -150, -1200, 250, -750, -350, -1150 };
		TXT_Init(&a, 0x2B, 4, TXT_DEFAULT_OFFSET);
		CHECK(TXT_RxOffset(&a) == -550, "start: -550 Hz");
		TXT_Send(&a, "OFFSET", 0, TXT_TRIES);
		uint32_t t = 0;
		for (int k = 0; k < 8; k++) {
			while (TXT_Next(&a, t, pk, &n) != TXO_MSG)
				t += 10u;
			TXT_Sent(&a, TXO_MSG, t + 1000u);
			t += 1000u;
			CHECK(TXT_RxOffset(&a) == want[k], "after try %d: %d Hz (want %d)", k + 1, TXT_RxOffset(&a), want[k]);
		}
		/* heard a reply for someone else at the try-8 offset: still a good packet, learned */
		TXT_BuildReply(pk[0], 0x77, 0x11, 0x22);
		TXT_Sync(&a);
		TXT_Heard(&a, pk[0], -90, t + 100u, &m);
		CHECK(a.learned == -1150, "a good packet: its offset is learned (%d)", a.learned);
		TXT_Channel(&a, false, false, t + 5000u);
		CHECK(TXT_OutState(&a) == TXS_NOTCONF && TXT_RxOffset(&a) == -1150, "Not confirmed: back to the learned offset");
	}

	/* 10: refused by the rules: a reply is dropped, a message ends */
	{
		TxtLink a;
		uint8_t pk[2][32], n;
		TXT_Init(&a, 0x2B, 6, TXT_DEFAULT_OFFSET);
		TXT_Send(&a, "GMRS", 0, TXT_TRIES);
		CHECK(TXT_Next(&a, 0, pk, &n) == TXO_MSG, "due");
		TXT_Refused(&a, TXO_MSG);
		CHECK(TXT_OutState(&a) == TXS_REFUSED, "refused: ended, nothing sent");
		CHECK(TXT_Next(&a, 100u, pk, &n) == TXO_NONE, "and nothing more to send");
	}

	/* 11: a one-try send (GMRS): try 1 at once, Sent as it ends, nothing more is ever sent by itself; its receipt still
	 * makes it Delivered; B's receipt confirms it in the simulated channel */
	{
		TxtLink a;
		TxtMsg m;
		uint8_t pk[2][32], n, rp[32];
		uint32_t t, more = 0;
		TXT_Init(&a, 0x2B, 7, TXT_DEFAULT_OFFSET);
		CHECK(TXT_Send(&a, "GMRS ONCE", 0, 1), "one-try send accepted");
		CHECK(TXT_Next(&a, 0, pk, &n) == TXO_MSG && n == 1, "its one try at once");
		TXT_Sent(&a, TXO_MSG, 990u);
		CHECK(TXT_OutState(&a) == TXS_SENT && !TXT_OutOpen(&a), "Sent the moment it ended (990 ms)");
		for (t = 1000u; t < 120000u; t += 10u) {
			TXT_Channel(&a, false, false, t);
			if (TXT_Next(&a, t, pk, &n) != TXO_NONE)
				more++;
		}
		CHECK(!more && TXT_OutTry(&a) == 1, "no automatic retry in two minutes");
		TXT_BuildReply(rp, 0x4D, a.my_id, a.out_num);
		CHECK(TXT_Heard(&a, rp, -80, 121000u, &m) == TXH_DELIVERED && TXT_OutState(&a) == TXS_DELIVERED,
		      "its receipt: Delivered");
		pair(r, true);
		TXT_Send(&r[0].l, "HI ON GMRS", 1000u, 1);
		run(r, 1000u, 5000u);
		CHECK(TXT_OutState(&r[0].l) == TXS_DELIVERED && msg_tx(&r[0]) == 1 && r[1].heard_msgs == 1,
		      "two radios, one try: Delivered by B's receipt, one transmission");
	}

	/* 12: a receipt that comes after the result (No reply heard, Stopped) still makes it Delivered; one for an older
	 * message doesn't */
	{
		TxtLink a;
		TxtMsg m;
		uint8_t pk[2][32], n, rp[32];
		uint32_t t;
		TXT_Init(&a, 0x2B, 9, TXT_DEFAULT_OFFSET);
		TXT_Send(&a, "LATE", 0, TXT_TRIES);
		for (t = 0; t < 60000u && TXT_OutOpen(&a); t += 10u) {
			TXT_Channel(&a, false, false, t);
			if (TXT_Next(&a, t, pk, &n) == TXO_MSG)
				TXT_Sent(&a, TXO_MSG, t + 1000u);
		}
		CHECK(TXT_OutState(&a) == TXS_NOREPLY, "no receipt: No reply heard");
		TXT_BuildReply(rp, 0x4D, a.my_id, (uint8_t)(a.out_num - 1u));
		CHECK(TXT_Heard(&a, rp, -80, t, &m) == TXH_OTHER && TXT_OutState(&a) == TXS_NOREPLY, "an older one's: nothing");
		TXT_BuildReply(rp, 0x4D, a.my_id, a.out_num);
		CHECK(TXT_Heard(&a, rp, -80, t + 10u, &m) == TXH_DELIVERED && TXT_OutState(&a) == TXS_DELIVERED,
		      "its own, late: Delivered");
		TXT_Send(&a, "STOP ME", t + 20u, TXT_TRIES);
		TXT_Stop(&a);
		TXT_BuildReply(rp, 0x4D, a.my_id, a.out_num);
		CHECK(TXT_Heard(&a, rp, -80, t + 30u, &m) == TXH_DELIVERED, "stopped, then its receipt: Delivered");
	}
}

/* (0.2) the bytes the WaveX DM-32 1.7 and UV-32 9.2b put on the air, taken by running their own code
 * (tests/interop/run.sh: the DM-32's wxtext.c, the UV-32's t_take and t_transmit's packet lines), as the Mini's chip
 * hands them over: each read, the way it came said */
static void theirs(void)
{
	static const struct {
		const char *what, *bytes;
		uint8_t kind, id, num, to_id, to_num, how;
		const char *text;
	} V[] = {
		{ "DM-32 message, try 1 (as a chip sends it)",
		  "10 16 AF 40 C4 4B 7D 29 E8 CC 27 4A 51 0B 42 E0 DD A7 53 A6 51 A2 59 B2 79 F2 F9 EF C3 66 7E 03",
		  TXT_MSG, 0x41, 0x01, 0, 0, 0, "FROM A DM32" },
		{ "DM-32 message, try 2 (inverted)",
		  "EF E9 50 BF 3B B4 82 D6 17 33 D8 B5 AE F4 BD 1F 22 58 AC 59 AE 5D A6 4D 86 0D 06 10 3C 99 81 FC",
		  TXT_MSG, 0x41, 0x01, 0, 0, TXT_HOW_INV, "FROM A DM32" },
		{ "DM-32 message, try 3 (byte pairs swapped)",
		  "16 10 40 AF 4B C4 29 7D CC E8 4A 27 0B 51 E0 42 A7 DD A6 53 A2 51 B2 59 F2 79 EF F9 66 C3 03 7E",
		  TXT_MSG, 0x41, 0x01, 0, 0, TXT_HOW_SWAP, "FROM A DM32" },
		{ "DM-32 receipt for 2B/07 (it answers inverted until a text of its own is confirmed)",
		  "EF E9 51 BE 56 E1 CD 9B 37 72 F8 F1 E3 C7 8F 1F 22 58 AC 59 AE 5D A6 4D 86 0D 06 10 3C E6 81 FC",
		  TXT_REPLY, 0x41, 0x00, 0x2B, 0x07, TXT_HOW_INV, "" },
		{ "UV-32 receipt for 2B/11",
		  "10 3A AE 41 A9 08 32 64 C8 8D 07 0E 1C 38 70 E0 DD A7 53 A6 51 A2 59 B2 79 F2 F9 EF C3 23 7E 03",
		  TXT_REPLY, 0x6D, 0x00, 0x2B, 0x11, 0, "" },
		{ "UV-32 message 6D/33",
		  "10 3A 9D 40 CA 5C 7E 28 87 AD 52 58 2F 0A 70 E0 DD A7 53 A6 51 A2 59 B2 79 F2 F9 EF C3 CF 7E 03",
		  TXT_MSG, 0x6D, 0x33, 0, 0, 0, "HELLO UV32" },
	};
	for (unsigned i = 0; i < sizeof V / sizeof V[0]; i++) {
		uint8_t p[32];
		TxtPkt k;
		hexbytes(V[i].bytes, p, 32);
		CHECK(TXT_Parse(p, &k) == V[i].kind && k.id == V[i].id && k.how == V[i].how
		      && (V[i].kind == TXT_MSG ? k.num == V[i].num && !strcmp(k.text, V[i].text)
		                               : k.to_id == V[i].to_id && k.to_num == V[i].to_num),
		      "%s: read (how %u)", V[i].what, k.how);
	}
	/* our packets are byte for byte the UV-32's: its message 6D/33 built here */
	{
		uint8_t b[2][32], want[32];
		TXT_BuildMsg(b, 0x6D, 0x33, "HELLO UV32");
		hexbytes(V[5].bytes, want, 32);
		CHECK(!memcmp(b[0], want, 32), "our packet for 6D/33 HELLO UV32 is the UV-32's, byte for byte");
		TXT_BuildReply(b[0], 0x6D, 0x2B, 0x11);
		hexbytes(V[4].bytes, want, 32);
		CHECK(!memcmp(b[0], want, 32), "our receipt for 2B/11 from 6D is the UV-32's, byte for byte");
		TXT_BuildMsg(b, 0x41, 0x01, "FROM A DM32");
		hexbytes(V[0].bytes, want, 32);
		CHECK(!memcmp(b[0], want, 32), "the DM-32's try 1 is our packet for 41/01, byte for byte");
	}
}

/* every packet of the protocol description's section 8, the other three ways it may come (inverted, byte-swapped,
 * both): read the same, and how it came said */
static void variants(void)
{
	static const char *const words[] = {
		"7C10 40A9 5CCA 287E 8D87 0E07 381C E070 A7DD A653 A251 B259 F279 EFF9 2DC3 037E",   /* 8.1 HELLO */
		"7C10 43A6 5CCF 3077 CCE8 2E53 7048 C035 E893 F201 8219 E00D BB38 A7B5 6286 037E",   /* 8.2 part 0 */
		"1A10 41AE 1EA9 6432 8DC8 0E07 381C E070 A7DD A653 A251 B259 F279 EFF9 15C3 037E",   /* 8.3 reply */
	};
	for (unsigned v = 0; v < 3; v++) {
		uint16_t w[16];
		uint8_t p[32], q[32];
		TxtPkt a, b;
		hexwords(words[v], w);
		TXT_Unwords(w, p);
		CHECK(TXT_Parse(p, &a) != TXT_BAD && a.how == 0, "vector %u as the chip sends it", v);
		for (int k = 1; k < 4; k++) {
			memcpy(q, p, 32);
			dm32_variant(q, k);
			CHECK(TXT_Parse(q, &b) == a.kind && b.how == k && b.id == a.id && b.num == a.num && b.to_id == a.to_id
			      && b.to_num == a.to_num && !strcmp(b.text, a.text), "vector %u, way %d: the same, how %u", v, k, b.how);
		}
	}
	/* a packet with a bad checksum stays bad every way */
	{
		uint16_t w[16];
		uint8_t p[32];
		TxtPkt a;
		hexwords("7C10 40A9 5CCB 287E 8D87 0E07 381C E070 A7DD A653 A251 B259 F279 EFF9 2DC3 037E", w);
		TXT_Unwords(w, p);
		for (int k = 0; k < 4; k++) {
			uint8_t q[32];
			memcpy(q, p, 32);
			dm32_variant(q, k);
			CHECK(TXT_Parse(q, &a) == TXT_BAD, "8.5's changed byte, way %d: still dropped", k);
		}
	}
}

/* ------------------------------------------------------------------------------------------- rules and Morse */
static int units_of(const char *t)
{
	/* an independent count: a dot 1 unit, a dash 3, 1 between elements, 3 between letters, 7 between words */
	static const char *const AZ[26] = { ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-",
		".-..", "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--.." };
	static const char *const D[10] = { "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----." };
	int u = 0, letters = 0;
	for (; *t; t++) {
		if (*t == ' ') {
			u += 4;              /* 7 between words = 3 already counted + 4 */
			continue;
		}
		const char *c = *t >= 'A' && *t <= 'Z' ? AZ[*t - 'A'] : *t >= '0' && *t <= '9' ? D[*t - '0'] : "-..-.";
		if (letters++)
			u += 3;
		for (int i = 0; c[i]; i++)
			u += (c[i] == '-' ? 3 : 1) + (i ? 1 : 0);
	}
	return u;
}

static void rules(void)
{
	TxpIn in = { .f = 14652000u, .gate = 0, .call = "N0CALL", .armed = true };

	CHECK(TXP_Service(14652000u) == SVC_HAM && TXP_Service(44600000u) == SVC_HAM && TXP_Service(22350000u) == SVC_HAM,
	      "ham bands");
	CHECK(TXP_Service(46256250u) == SVC_GMRS && TXP_Service(46763750u) == SVC_GMRS && TXP_Service(46272500u) == SVC_GMRS
	      && TXP_Service(46755000u) == SVC_GMRS, "GMRS and FRS channels");
	CHECK(TXP_Service(15182000u) == SVC_OTHER && TXP_Service(16255000u) == SVC_OTHER, "MURS, NOAA: other");
	CHECK(TXP_Check(&in) == 0, "2 m with a call sign: may send");
	in.call = "";
	CHECK(TXP_Check(&in) && !strcmp(TXP_Check(&in), "Set your call sign"), "no call sign: refused");
	in.call = "N0CALL";
	in.f = 46256250u;
	in.now = 120000u;
	CHECK(TXP_Check(&in) && !strcmp(TXP_Check(&in), "GMRS send is off"), "GMRS with GMRS send off: refused");
	in.gate = "No TX here";
	CHECK(TXP_Check(&in) && !strcmp(TXP_Check(&in), "No TX here"), "the gate's refusal comes first");
	in.gate = 0;

	/* GMRS (0.1.1, only with GMRS send on: Off by default, below): a brief text on the 462 MHz channels, one packet, one
	 * transmission in 30 s */
	{
		static const uint32_t ok462[] = { 46255000u, 46256250u, 46265000u, 46271250u, 46272500u };
		static const uint32_t no467[] = { 46755000u, 46757500u, 46767500u, 46772500u };
		const char *r;

		in.gmrs_on = true;
		in.chars = 2;
		in.gmrs_end = 0;
		in.now = 120000u;
		for (unsigned i = 0; i < sizeof ok462 / sizeof ok462[0]; i++) {
			in.f = ok462[i];
			CHECK(TXP_Check(&in) == 0, "GMRS %lu, HI: may send (%s)", (unsigned long)ok462[i], TXP_Check(&in));
		}
		for (unsigned i = 0; i < sizeof no467 / sizeof no467[0]; i++) {
			in.f = no467[i];
			r = TXP_Check(&in);
			CHECK(r && !strcmp(r, "GMRS 467: no data"), "GMRS %lu (a 467 MHz main channel): no data (%s)",
			      (unsigned long)no467[i], r);
		}
		in.f = 46256250u;
		in.call = "";
		CHECK(TXP_Check(&in) == 0, "GMRS: no call sign asked for");
		in.call = "N0CALL";
		in.chars = 25;
		CHECK(TXP_Check(&in) == 0, "GMRS: 25 characters, one packet: may send");
		in.chars = 26;
		r = TXP_Check(&in);
		CHECK(r && !strcmp(r, "GMRS: 25 characters max"), "GMRS: 26 characters, a second packet: refused (%s)", r);
		in.chars = 2;
		/* (0.1.2e) no 30 s spacing: right after one, within the first 30 s of power-on, across the clock's wrap */
		in.gmrs_end = 120980u;
		in.now = 127980u;
		CHECK(TXP_Check(&in) == 0, "GMRS: 7 s after one: may send (no 30 s wait)");
		in.chars = 0;
		CHECK(TXP_Check(&in) == 0, "GMRS: a receipt or a retry right after: may send");
		in.chars = 2;
		in.gmrs_end = 0;
		in.now = 5000u;
		CHECK(TXP_Check(&in) == 0, "GMRS: 5 s after power-on: may send");
		in.gmrs_end = 0xFFFFF000u;
		in.now = 0x00001000u;
		CHECK(TXP_Check(&in) == 0, "GMRS: across the clock's wrap: may send");
		/* the ham bands keep their own rules, whatever GMRS did */
		in.f = 14652000u;
		CHECK(TXP_Check(&in) == 0, "2 m right after GMRS data: may send");
		in.f = 46256250u;
		in.gmrs_end = 0;
		in.now = 120000u;
	}
	in.f = 14652000u;
	in.gate = 0;
	in.armed = false;
	CHECK(TXP_Check(&in) != 0, "before the start-up arming: refused");
	in.armed = true;
	in.cable = true;
	CHECK(TXP_Check(&in) != 0, "cable busy: refused");
	in.cable = false;
	in.busy_tx = true;
	CHECK(TXP_Check(&in) != 0, "already sending: refused");
	in.busy_tx = false;
	in.flat = true;
	CHECK(TXP_Check(&in) != 0, "flat battery: refused");
	in.flat = false;
	in.f = 15182000u;
	CHECK(TXP_Check(&in) && !strcmp(TXP_Check(&in), "No data TX here"), "outside the ham bands and GMRS: refused");
	/* (0.1.1) TX range Full: TEXT follows the voice range; outside the ham bands and GMRS no call sign is asked for */
	in.any_band = true;
	in.call = "";
	CHECK(TXP_Check(&in) == 0, "Full: 151.820 (where the voice gate lets it): may send, no call sign asked for");
	in.f = 14652000u;
	CHECK(TXP_Check(&in) && !strcmp(TXP_Check(&in), "Set your call sign"), "Full: the ham bands still want a call sign");
	in.f = 15182000u;
	in.gate = "No TX here";
	CHECK(TXP_Check(&in) && !strcmp(TXP_Check(&in), "No TX here"), "Full: the gate's refusal still comes first");
	in.gate = 0;
	/* (0.1.1 review S6) near the GMRS / FRS channels data goes out only on the 462 MHz channels themselves (12.5 kHz
	 * raster), in every range and with GMRS send on or off: off the raster within a wide channel of the 462 MHz
	 * window, refused; anywhere near 467 MHz, refused; just outside, Full's "any band" as before */
	{
		static const struct { uint32_t f; const char *why; } near[] = {
			{ 46252500u, "GMRS: channels only" }, { 46253750u, "GMRS: channels only" },
			{ 46254000u, "GMRS: channels only" }, { 46255500u, "GMRS: channels only" },
			{ 46256000u, "GMRS: channels only" }, { 46257000u, "GMRS: channels only" },
			{ 46262500u + 625u, "GMRS: channels only" }, { 46272600u, "GMRS: channels only" },
			{ 46273750u, "GMRS: channels only" }, { 46275000u, "GMRS: channels only" },
			{ 46752500u, "GMRS 467: no data" }, { 46755000u, "GMRS 467: no data" },
			{ 46756250u, "GMRS 467: no data" }, { 46760000u, "GMRS 467: no data" },
			{ 46773750u, "GMRS 467: no data" }, { 46775000u, "GMRS 467: no data" },
		};
		const char *r;
		in.call = "";
		in.chars = 2;
		in.gmrs_end = 0;
		in.now = 120000u;
		for (unsigned a = 0; a < 2; a++)
			for (unsigned g = 0; g < 2; g++) {
				in.any_band = a;
				in.gmrs_on = g;
				for (unsigned i = 0; i < sizeof near / sizeof near[0]; i++) {
					in.f = near[i].f;
					r = TXP_Check(&in);
					CHECK(r && !strcmp(r, near[i].why), "near GMRS: %lu (%s, GMRS send %s): %s (%s)",
					      (unsigned long)near[i].f, a ? "Full" : "Ham + GMRS", g ? "on" : "off", near[i].why, r);
				}
				in.f = 46256250u;
				r = TXP_Check(&in);
				CHECK(g ? r == 0 : (r && !strcmp(r, "GMRS send is off")), "GMRS 1 (462.5625) itself, %s, GMRS send %s: %s",
				      a ? "Full" : "Ham + GMRS", g ? "on" : "off", r ? r : "may send");
			}
		in.any_band = true;
		in.f = 46252499u;
		CHECK(TXP_Check(&in) == 0, "Full: 462.52499 (more than a wide channel below the window): any band as before");
		in.f = 46275001u;
		CHECK(TXP_Check(&in) == 0, "Full: 462.75001 (more than a wide channel above it): any band as before");
		in.any_band = false;
		in.f = 46252499u;
		CHECK(TXP_Check(&in) && !strcmp(TXP_Check(&in), "No data TX here"), "Ham + GMRS: 462.52499: no data there");
		in.gmrs_on = true;
		in.f = 15182000u;
	}
	in.call = "N0CALL";
	in.any_band = false;

	CHECK(TXP_CallOk("N0CALL") && TXP_CallOk("W1AW") && TXP_CallOk("KE7ABC/P"), "good call signs");
	CHECK(!TXP_CallOk("NOCALL") && !TXP_CallOk("12345") && !TXP_CallOk("w1aw") && !TXP_CallOk("AB")
	      && !TXP_CallOk("ABCDEFGHIJ1") && !TXP_CallOk("W1 AW"), "bad call signs");

	CHECK(TXP_IdDue(5, 0, false), "never identified: due");
	CHECK(!TXP_IdDue(599999u, 0, true) && TXP_IdDue(600000u, 0, true), "10 minutes");
	CHECK(!TXP_IdDue(0x100u, 0xFFFFFF00u, true) && TXP_IdDue(0x0009A000u, 0xFFFFFF00u, true), "across the wrap");

	uint16_t ms[64];
	CHECK(MORSE_Plan("E", 20, ms, 64) == 1 && ms[0] == 60, "E at 20 wpm: one 60 ms tone");
	CHECK(MORSE_Plan("T", 20, ms, 64) == 1 && ms[0] == 180, "T: one 180 ms tone");
	CHECK(MORSE_Plan("EE", 20, ms, 64) == 3 && ms[1] == 180, "between letters: 3 dots");
	CHECK(MORSE_Plan("E E", 20, ms, 64) == 3 && ms[1] == 420, "between words: 7 dots");
	const char *ids[3] = { "DE N0CALL", "DE KE7ABC/P", "DE W1AW" };
	for (int i = 0; i < 3; i++)
		CHECK(MORSE_Ms(ids[i], 20) == (uint32_t)units_of(ids[i]) * 60u, "%s: %u ms (want %d)", ids[i],
		      (unsigned)MORSE_Ms(ids[i], 20), units_of(ids[i]) * 60);
	CHECK(MORSE_Ms("DE N0CALL", 20) < 6000u, "an ID is under 6 s");
	CHECK(MORSE_Plan("DE N0CALL", 20, ms, 8) == 0, "too long for the room: nothing");
}

/* the call-sign ID's plan (txp.h, 47 CFR 97.119(a)): a text's tries, receipts and repeats carry none; the chat ends with
 * one ID once it has been quiet; one owed 9 minutes goes at once, or with the next transmission */
static void ids(void)
{
	TxpId id;
	uint32_t t = 1000u;

	memset(&id, 0, sizeof id);
	CHECK(TXP_IdPlan(&id, TXP_TX_REPLY, t) == TXP_ID_NONE, "never identified: a receipt goes without, and owes it");
	CHECK(TXP_IdPlan(&id, TXP_TX_MSG, t) == TXP_ID_NONE, "a text's first try: no ID before it (it goes at once)");
	CHECK(!TXP_IdClose(&id, 0, 2, 3600000u), "nothing sent: no ID ever goes by itself");
	TXP_IdDone(&id, false, true, t + 1000u);
	CHECK(id.owed && id.since == t + 1000u && TXP_IdOwed(&id, t + 2000u), "after it: the ID is owed");
	TXP_IdDone(&id, false, true, t + 5000u);
	CHECK(id.since == t + 1000u, "owed since the first transmission without it");
	CHECK(TXP_IdPlan(&id, TXP_TX_REPLY, t + 6000u) == TXP_ID_NONE, "a receipt in the chat: none after it");
	/* quiet for 2 minutes (0: as built), 1, 9 */
	CHECK(!TXP_IdClose(&id, t + 5000u, 0, t + 5000u + 119999u) && TXP_IdClose(&id, t + 5000u, 0, t + 5000u + 120000u),
	      "the closing ID once the chat has been quiet 2 minutes (as built)");
	CHECK(!TXP_IdClose(&id, t + 5000u, 1, t + 5000u + 59999u) && TXP_IdClose(&id, t + 5000u, 1, t + 65000u), "1 minute");
	/* the chat goes on: held, but never past 9 minutes from the first transmission without it */
	CHECK(!TXP_IdClose(&id, t + 530000u, 2, t + 540999u) && TXP_IdClose(&id, t + 530000u, 2, t + 541000u),
	      "a chat that goes on: at 9 minutes all the same");
	CHECK(TXP_IdClose(&id, t + 5000u, 9, t + 541000u), "9 minutes of quiet asked for: 9 minutes from the first at most");
	CHECK(TXP_IdPlan(&id, TXP_TX_MSG, t + 540999u) == TXP_ID_NONE && TXP_IdPlan(&id, TXP_TX_MSG, t + 541000u) == TXP_ID_BEFORE
	      && TXP_IdPlan(&id, TXP_TX_REPLY, t + 541000u) == TXP_ID_AFTER,
	      "owed 9 minutes: before the next text's packets, after the next receipt");
	CHECK(TXP_IdPlan(&id, TXP_TX_ID, t + 9000u) == TXP_ID_ONLY, "the closing ID: the ID alone");
	TXP_IdDone(&id, false, false, t + 9500u);
	CHECK(id.owed, "an ID cut short (cable, time-out): still owed");
	CHECK(TXP_IdOwed(&id, t + 1000u + 1799999u) && !TXP_IdOwed(&id, t + 1000u + 1800000u), "given up after half an hour");
	TXP_IdDone(&id, true, false, t + 15000u);
	CHECK(!id.owed && id.ever && id.last == t + 15000u && !TXP_IdClose(&id, t, 1, t + 3000000u), "sent: nothing owed");
	/* across the clock's wrap */
	memset(&id, 0, sizeof id);
	TXP_IdDone(&id, false, true, 0xFFFFFF00u);
	CHECK(!TXP_IdClose(&id, 0xFFFFFF00u, 2, 100000u) && TXP_IdClose(&id, 0xFFFFFF00u, 2, 130000u), "across the wrap");

	/* a day of chats, the closing ID checked every 10 s as the radio does: transmissions 5 s to 6 min apart, some of
	 * them receipts. Never two IDs' worth of time over 10 minutes from the first transmission without one; each chat
	 * ends with an ID; and fewer IDs than texts by far */
	{
		uint32_t x = 12345u, now = 0, chat = 0, worst = 0, next = 0;
		int sent = 0, idn = 0;
		memset(&id, 0, sizeof id);
		for (now = 0; now < 86400000u; now += 10000u) {
			if (now >= next) {
				uint8_t what = (x >> 12) & 1u ? TXP_TX_MSG : TXP_TX_REPLY, plan = TXP_IdPlan(&id, what, now);
				TXP_IdDone(&id, plan != TXP_ID_NONE, true, now + 1000u);
				idn += plan != TXP_ID_NONE;
				chat = now + 1000u;
				sent++;
				x = x * 1103515245u + 12345u;
				next = now + ((x >> 24) < 230 ? 5000u + (x >> 8) % 60000u : 360000u);
			} else if (TXP_IdClose(&id, chat, 0, now)) {
				if (now - id.since > worst)
					worst = now - id.since;
				TXP_IdDone(&id, true, false, now + 5500u);
				idn++;
			}
			if (id.owed && now > id.since && now - id.since > worst)
				worst = now - id.since;
		}
		CHECK(worst < TXP_ID_MS - 6000u, "a day of chats: an ID at most %u s after the first transmission without one",
		      (unsigned)(worst / 1000u));
		CHECK(idn * 4 < sent, "%d transmissions, %d IDs", sent, idn);
		printf("     a day of chats: %d transmissions, %d Morse IDs, the longest without one %u s\n", sent, idn,
		       (unsigned)(worst / 1000u));
	}
}

/* (0.2.0, docs/AIR-020.md) three tries or eight; what a receipt says; the relay mark; the name tag */
static void air020(void)
{
	Radio r[2];
	TxtLink a, b;
	TxtMsg m;
	TxtPkt k;
	uint8_t pk[2][32], p[32], raw[32], n;
	const char *full = "ABCDEFGHIJKLMNOPQRSTUVWXY", *t21 = "ABCDEFGHIJKLMNOPQRSTU";

	/* tries: 3 until a receipt was heard there (anyone's), 8 for half an hour after; another frequency: 3 */
	TXT_Init(&a, 0x2B, 5, 0);
	a.f = 14652000u;
	CHECK(TXT_Tries(&a, 1000u) == 3, "nobody's receipt heard yet: three tries");
	TXT_BuildReply(p, 0x77, 0x11, 0x22);
	CHECK(TXT_Heard(&a, p, -90, 2000u, &m) == TXH_OTHER && TXT_Tries(&a, 3000u) == 8, "a receipt for somebody else: eight");
	CHECK(TXT_Tries(&a, 2000u + TXT_RCPT_MS - 1u) == 8 && TXT_Tries(&a, 2000u + TXT_RCPT_MS) == 3, "for half an hour");
	a.f = 44600000u;
	CHECK(TXT_Tries(&a, 3000u) == 3, "another frequency: three");
	pair(r, false);
	TXT_Send(&r[0].l, "RECEIPTS OFF THERE", 1000u, TXT_Tries(&r[0].l, 1000u));
	{
		uint32_t done = run_until_result(r, 1000u, 60000u);
		CHECK(TXT_OutState(&r[0].l) == TXS_NOREPLY && TXT_OutTry(&r[0].l) == 3 && r[1].heard_msgs == 1 && done - 1000u < 11000u,
		      "its receipts off: over after three tries, %u ms; the text is there", (unsigned)(done - 1000u));
	}

	/* the report: level, try, who; through the link both ways */
	pair(r, true);
	r[1].l.call = "N0CALL";
	g_drop_from = 1;                     /* B's first receipt lost: the second says "try 2" */
	g_drop_count = 1;
	TXT_Send(&r[0].l, "HOW DO YOU HEAR ME", 1000u, TXT_TRIES);
	run(r, 1000u, 9000u);
	CHECK(TXT_OutState(&r[0].l) == TXS_DELIVERED && r[0].l.out_said && r[0].l.out_rpt.dbm == -90 && r[0].l.out_rpt.seen == 2
	      && r[0].l.out_rpt.hops == 0 && !strcmp(r[0].l.out_rpt.call, "N0CALL"),
	      "Delivered: heard at %d dBm on try %u by %s", r[0].l.out_rpt.dbm, r[0].l.out_rpt.seen, r[0].l.out_rpt.call);
	for (int v = -140; v <= -20; v += 7) {
		TxtRpt q = { (int16_t)v, 1, 0, "KE7ABC/P99" };
		TXT_BuildReport(p, 0x4D, 0x2B, 0x07, &q);
		CHECK(TXT_Parse(p, &k) == TXT_REPLY && k.said && k.rpt.dbm == v && !strcmp(k.rpt.call, "KE7ABC/P99"), "%d dBm", v);
		TXT_Whiten(p);
		CHECK(p[30] == 0x55 && p[31] == 0x55 && p[2] == 0 && p[3] == 0 && p[4] == 0x2B && p[5] == 7,
		      "bytes 0-5 and the filler as the plain receipt has them");
	}
	/* an old receipt (zeros), and Open's with the number in byte 2: delivered, nothing said */
	for (int o = 0; o < 2; o++) {
		TXT_Init(&a, 0x2B, 5, 0);
		TXT_Send(&a, "HI", 0, 3);
		TXT_BuildReply(p, 0x4D, 0x2B, a.out_num);
		if (o) {
			TXT_Whiten(p);
			p[2] = a.out_num;
			p[29] = TXT_Sum(p);
			TXT_Whiten(p);
		}
		CHECK(TXT_Heard(&a, p, -70, 10, &m) == TXH_DELIVERED && !a.out_said, "an old radio's receipt: Delivered, no report");
	}

	/* the mark: by the text's length; what an old receiver reads of the packet stays the same */
	for (int len = 1; len <= 50; len++)
		for (int hop = 0; hop <= 2; hop++) {
			char t[51];
			uint8_t plain[2][32];
			unsigned last;
			for (int i = 0; i < len; i++)
				t[i] = (char)('A' + i % 26);
			t[len] = 0;
			n = TXT_BuildMsg(pk, 0x2B, 0x33, t);
			TXT_BuildMsg(plain, 0x2B, 0x33, t);
			last = n - 1u;
			TXT_Mark(pk[last], (uint8_t)hop);
			CHECK(TXT_Parse(plain[last], &k) == TXT_MSG && k.hop == TXT_NO_MARK, "%d characters, plain: no mark", len);
			CHECK(TXT_Parse(pk[last], &k) == TXT_MSG && k.hop == hop, "%d characters, mark %d read (%u)", len, hop, k.hop);
			TXT_Whiten(pk[last]);
			TXT_Whiten(plain[last]);
			CHECK(!memcmp(pk[last], plain[last], 26) && pk[last][29] == TXT_Sum(pk[last]), "bytes 0-25 as they were");
			if (len - 25 * (int)last <= 21)
				CHECK(pk[last][30] == 0x55 && pk[last][31] == 0x55, "short: the filler as it was");
			else {
				CHECK(!memcmp(pk[last], plain[last], 30), "full: only the filler differs");
				/* two bits wrong in it: still read, never as another one */
				pk[last][30] ^= 0x10u;
				pk[last][31] ^= 0x01u;
				TXT_Whiten(pk[last]);
				CHECK(TXT_Parse(pk[last], &k) == TXT_MSG && k.hop == hop, "two wrong bits: mark %d (%u)", hop, k.hop);
			}
		}
	TXT_BuildMsg(pk, 0x2B, 1, full);
	CHECK(TXT_Parse(pk[0], &k) == TXT_MSG && k.hop == TXT_NO_MARK && !strcmp(k.text, full), "25 characters: whole");
	TXT_BuildMsg(pk, 0x2B, 1, t21);
	TXT_Mark(pk[0], 0);
	CHECK(TXT_Parse(pk[0], &k) == TXT_MSG && !strcmp(k.text, t21), "21 characters with the mark: only the text shown");

	/* our texts carry it only when told to (the ham bands) */
	for (int on = 0; on < 2; on++) {
		TXT_Init(&a, 0x2B, 9, 0);
		a.mark = on;
		TXT_Send(&a, "MARK", 0, 3);
		TXT_Next(&a, 0, pk, &n);
		TXT_Parse(pk[0], &k);
		CHECK(k.hop == (on ? 0 : TXT_NO_MARK), "a text %s the mark", on ? "with" : "without");
	}
	/* our text heard from a relay: not shown, not answered; the next try waits */
	TXT_Init(&a, 0x2B, 9, 0);
	a.mark = a.replies = true;
	TXT_Send(&a, "OVER THE HILL", 0, 3);
	TXT_Next(&a, 0, pk, &n);
	TXT_Sent(&a, TXO_MSG, 1100u);
	TXT_Mark(pk[0], 1);
	CHECK(TXT_Heard(&a, pk[0], -80, 2900u, &m) == TXH_OTHER && !a.rep && a.out_via == 1 && a.out_due >= 2900u + TXT_VIA_MS,
	      "our own text back from a relay: the next try waits for the receipt (%u)", (unsigned)a.out_due);
	/* a text through a relay: said so, and its level isn't the sender's */
	TXT_Init(&b, 0x4D, 9, 0);
	b.replies = true;
	CHECK(TXT_Heard(&b, pk[0], -55, 2900u, &m) == TXH_MSG && m.hops == 1 && !strcmp(m.text, "OVER THE HILL"), "heard through a relay");
	TXT_Channel(&b, false, false, 3500u);
	TXT_Reset(&b, 2900u);
	CHECK(TXT_Next(&b, 3500u, pk, &n) == TXO_REPLY && TXT_Parse(pk[0], &k) == TXT_REPLY && k.said && !k.rpt.dbm && k.rpt.hops == 1,
	      "its receipt: no level, through 1 relay");

	/* the name tag */
	TXT_BuildTag(p, 0x57, "ALEXANDERX", "KE7ABC/P99");
	CHECK(TXT_Parse(p, &k) == TXT_TAG && k.id == 0x57 && !strcmp(k.text, "ALEXANDERX") && !strcmp(k.rpt.call, "KE7ABC/P99"),
	      "a name tag, both fields full: %s %s", k.text, k.rpt.call);
	memcpy(raw, p, 32);
	TXT_Whiten(raw);
	CHECK((raw[3] & 15) > 2 && raw[30] == 0x55, "no packet of a text to anybody");
	TXT_Init(&a, 0x2B, 9, 0);
	a.replies = true;
	CHECK(TXT_Heard(&a, p, -80, 0, &m) == TXH_TAG && !a.rep && !a.bad, "a tag is never confirmed, nor a bad packet");
	TXT_BuildTag(p, 0x57, "", "N0CALL");
	CHECK(TXT_Parse(p, &k) == TXT_TAG && !k.text[0] && !strcmp(k.rpt.call, "N0CALL"), "no name: the call sign alone");
}

int main(void)
{
	vectors();
	variants();
	theirs();
	links();
	rules();
	ids();
	air020();
	printf("TEXT and data rules: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
